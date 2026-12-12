// mini-optcompiler 的中间表示（IR）。
//
// 设计参考 LLVM IR，但做了大幅简化：
//   * 只有一种类型 i64；指针同样用 i64 表示（由 alloca 产生）。
//   * Value 是一切"值"的基类：常量、undef、函数参数、指令。
//   * 每个 Value 维护自己的 users 列表（use-def / def-use 链），
//     使得 replaceAllUsesWith（RAUW）等变换操作可以高效完成。
//   * Instruction 归属于 BasicBlock，BasicBlock 归属于 Function，
//     Function 归属于 Module。所有权通过 unique_ptr 表达。
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace moc {

// 指令操作码。
enum class Op {
  // 二元算术/位运算
  Add, Sub, Mul, Div, Rem, And, Or, Xor, Shl, Shr,
  // 比较，结果为 0 或 1
  Eq, Ne, Lt, Le, Gt, Ge,
  // 内存
  Alloca, Load, Store,
  // 其它
  Phi, Call,
  // 终结指令
  Br, CondBr, Ret,
};

const char* opName(Op op);
std::optional<Op> opFromName(const std::string& name);
bool isBinaryOp(Op op);    // Add..Shr
bool isCompareOp(Op op);   // Eq..Ge
bool isTerminator(Op op);  // Br/CondBr/Ret
bool isCommutative(Op op);
// 有副作用（不能因为结果没人用就删除）的指令。
bool hasSideEffects(Op op);
// 是否产生一个值（可以被其它指令引用）。
bool producesValue(Op op);
// 纯运算：结果只取决于操作数，无内存访问、无副作用（二元运算与比较）。
bool isPureOp(Op op);
// 对两个常量求值。除零返回 nullopt。所有算术按 64 位补码回绕。
std::optional<int64_t> evalBinary(Op op, int64_t a, int64_t b);

class Instruction;
class BasicBlock;
class Function;
class Module;

class Value {
 public:
  enum class Kind { Constant, Undef, Argument, Instruction };

  explicit Value(Kind k) : kind_(k) {}
  virtual ~Value() = default;
  Value(const Value&) = delete;
  Value& operator=(const Value&) = delete;

  Kind kind() const { return kind_; }
  bool isConstant() const { return kind_ == Kind::Constant; }
  bool isUndef() const { return kind_ == Kind::Undef; }
  bool isArgument() const { return kind_ == Kind::Argument; }
  bool isInstruction() const { return kind_ == Kind::Instruction; }

  // 使用了本值的指令（多重集合：一条指令用两次就出现两次）。
  const std::vector<Instruction*>& users() const { return users_; }
  bool hasUsers() const { return !users_.empty(); }

  // 把所有对本值的使用替换为 v。这是几乎所有优化的基础操作。
  void replaceAllUsesWith(Value* v);

  // 名字仅用于打印/调试，可以为空（打印时自动编号）。
  std::string name;

 private:
  friend class Instruction;
  Kind kind_;
  std::vector<Instruction*> users_;
};

class Constant : public Value {
 public:
  explicit Constant(int64_t v) : Value(Kind::Constant), value(v) {}
  const int64_t value;
};

// 未定义值：例如读取一个从未写入的局部变量。解释器中视为 0。
class Undef : public Value {
 public:
  Undef() : Value(Kind::Undef) {}
};

class Argument : public Value {
 public:
  Argument(std::string n, unsigned idx, Function* f) : Value(Kind::Argument), index(idx), parent(f) {
    name = std::move(n);
  }
  unsigned index;
  Function* parent;
};

class Instruction : public Value {
 public:
  explicit Instruction(Op op, std::string n = "") : Value(Kind::Instruction), op_(op) { name = std::move(n); }
  ~Instruction() override { dropAllOperands(); }

  Op op() const { return op_; }
  BasicBlock* parent() const { return parent_; }
  bool isTerminator() const { return moc::isTerminator(op_); }

  size_t numOperands() const { return ops_.size(); }
  Value* operand(size_t i) const { return ops_[i]; }
  const std::vector<Value*>& operands() const { return ops_; }
  void setOperand(size_t i, Value* v);
  void addOperand(Value* v);
  void removeOperand(size_t i);
  void dropAllOperands();
  // 交换前两个操作数（用于规范化交换律运算）。
  void swapOperands();

  // 块引用：
  //   Br     : blocks = {目标}
  //   CondBr : blocks = {真分支, 假分支}
  //   Phi    : blocks[i] 是 operand(i) 的来源前驱块
  std::vector<BasicBlock*> blocks;
  // Call 的被调函数。
  Function* callee = nullptr;

  // ---- Phi 相关辅助 ----
  void addIncoming(Value* v, BasicBlock* bb);
  int incomingIndex(const BasicBlock* bb) const;  // 不存在返回 -1
  Value* incomingValueFor(const BasicBlock* bb) const;
  void removeIncoming(const BasicBlock* bb);

 private:
  friend class BasicBlock;
  Op op_;
  BasicBlock* parent_ = nullptr;
  std::vector<Value*> ops_;
};

class BasicBlock {
 public:
  BasicBlock(std::string n, Function* f) : name(std::move(n)), parent_(f) {}

  std::string name;
  Function* parent() const { return parent_; }

  const std::vector<std::unique_ptr<Instruction>>& insts() const { return insts_; }
  // 指令指针快照：遍历时修改块内容是安全的。
  std::vector<Instruction*> instList() const;
  size_t size() const { return insts_.size(); }
  bool empty() const { return insts_.empty(); }

  Instruction* terminator() const;
  // 后继（去重，保持顺序）。
  std::vector<BasicBlock*> succs() const;
  // 前驱（去重，按函数中块的顺序）。通过扫描整个函数计算，O(N)。
  std::vector<BasicBlock*> preds() const;
  std::vector<Instruction*> phis() const;

  Instruction* append(std::unique_ptr<Instruction> inst);
  // pos 为空时等价于 append。
  Instruction* insertBefore(Instruction* pos, std::unique_ptr<Instruction> inst);
  Instruction* insertBeforeTerminator(std::unique_ptr<Instruction> inst);
  Instruction* insertAfterPhis(std::unique_ptr<Instruction> inst);
  // 从块中摘下指令（保留其操作数），所有权交还调用者。
  std::unique_ptr<Instruction> remove(Instruction* inst);
  // 删除指令。要求该指令已无 users，否则抛出 std::logic_error。
  void erase(Instruction* inst);
  size_t indexOf(const Instruction* inst) const;

  // 把终结指令中对 from 的跳转改为 to。
  void replaceSuccessor(BasicBlock* from, BasicBlock* to);
  // 本块 phi 中来源块 from 改名为 to。
  void replacePhiIncomingBlock(BasicBlock* from, BasicBlock* to);
  // 删除本块 phi 中来自 pred 的入边。
  void removePhiIncoming(BasicBlock* pred);

 private:
  friend class Function;
  Function* parent_;
  std::vector<std::unique_ptr<Instruction>> insts_;
};

class Function {
 public:
  Function(std::string n, Module* m) : name(std::move(n)), parent_(m) {}
  ~Function();

  std::string name;
  Module* parent() const { return parent_; }

  Argument* addArg(const std::string& n);
  const std::vector<std::unique_ptr<Argument>>& args() const { return args_; }
  Argument* arg(size_t i) const { return args_[i].get(); }

  BasicBlock* addBlock(const std::string& n);
  BasicBlock* insertBlockAfter(BasicBlock* after, const std::string& n);
  BasicBlock* insertBlockBefore(BasicBlock* before, const std::string& n);
  const std::vector<std::unique_ptr<BasicBlock>>& blocks() const { return blocks_; }
  std::vector<BasicBlock*> blockList() const;
  BasicBlock* entry() const { return blocks_.empty() ? nullptr : blocks_.front().get(); }
  BasicBlock* findBlock(const std::string& n) const;

  // 删除一组块：块内值的剩余使用被替换为 undef，后继中的 phi 入边被移除。
  // 调用者需保证没有块外的跳转指向被删块。
  void eraseBlocks(const std::vector<BasicBlock*>& bbs);
  void eraseBlock(BasicBlock* bb) { eraseBlocks({bb}); }

  size_t instructionCount() const;
  Constant* getConst(int64_t v) const;
  Undef* getUndef() const;

 private:
  Module* parent_;
  std::vector<std::unique_ptr<Argument>> args_;
  std::vector<std::unique_ptr<BasicBlock>> blocks_;
};

class Module {
 public:
  Module() = default;
  ~Module();
  Module(const Module&) = delete;
  Module& operator=(const Module&) = delete;

  Function* addFunction(const std::string& n);
  Function* getFunction(const std::string& n) const;
  const std::vector<std::unique_ptr<Function>>& functions() const { return functions_; }

  // 常量在模块内唯一化：同一个整数只有一个 Constant 对象，可直接比较指针。
  Constant* getConst(int64_t v);
  Undef* getUndef() { return &undef_; }

 private:
  // 注意声明顺序：常量必须比函数活得更久（函数析构时会从常量的 users 中移除自己）。
  std::map<int64_t, std::unique_ptr<Constant>> consts_;
  Undef undef_;
  std::vector<std::unique_ptr<Function>> functions_;
};

// 便捷构造 IR 的工具类，插入点为某个块的末尾或某条指令之前。
class IRBuilder {
 public:
  explicit IRBuilder(Function* f) : f_(f) {}
  void setInsertPoint(BasicBlock* bb) { bb_ = bb; before_ = nullptr; }
  void setInsertPointBefore(Instruction* inst) { bb_ = inst->parent(); before_ = inst; }
  BasicBlock* block() const { return bb_; }

  Constant* c(int64_t v) { return f_->getConst(v); }
  Instruction* binary(Op op, Value* a, Value* b, const std::string& n = "");
  Instruction* add(Value* a, Value* b, const std::string& n = "") { return binary(Op::Add, a, b, n); }
  Instruction* sub(Value* a, Value* b, const std::string& n = "") { return binary(Op::Sub, a, b, n); }
  Instruction* mul(Value* a, Value* b, const std::string& n = "") { return binary(Op::Mul, a, b, n); }
  Instruction* cmp(Op op, Value* a, Value* b, const std::string& n = "") { return binary(op, a, b, n); }
  Instruction* alloc(const std::string& n = "");
  Instruction* load(Value* ptr, const std::string& n = "");
  Instruction* store(Value* ptr, Value* v);
  Instruction* phi(const std::string& n = "");
  Instruction* call(Function* callee, const std::vector<Value*>& args, const std::string& n = "");
  Instruction* br(BasicBlock* target);
  Instruction* condBr(Value* cond, BasicBlock* t, BasicBlock* f);
  Instruction* ret(Value* v);

 private:
  Instruction* insert(std::unique_ptr<Instruction> inst);
  Function* f_;
  BasicBlock* bb_ = nullptr;
  Instruction* before_ = nullptr;
};

// ---- 打印 ----
void printFunction(std::ostream& os, const Function& f);
void printModule(std::ostream& os, const Module& m);
std::string toString(const Function& f);
std::string toString(const Module& m);

// ---- 结构校验 ----
// 返回错误信息列表，为空表示合法。（SSA 支配性质的检查见 dominators.h 的 verifySSA）
std::vector<std::string> verifyFunction(const Function& f);
std::vector<std::string> verifyModule(const Module& m);

}  // namespace moc
