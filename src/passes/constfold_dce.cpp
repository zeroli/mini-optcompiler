// ConstFold：局部常量折叠 + 平凡 phi 消除，工作表驱动直到不动点。
#include <set>

#include "passes.h"

namespace moc {

// 若 phi 的所有入值都相同（忽略对自身的引用），返回该值；否则返回 nullptr。
Value* trivialPhiValue(const Instruction* phi) {
  Value* same = nullptr;
  for (Value* v : phi->operands()) {
    if (v == phi || v == same) continue;
    if (same) return nullptr;
    same = v;
  }
  return same;
}

namespace {

class ConstFold : public FunctionPass {
 public:
  const char* name() const override { return "constfold"; }

  bool run(Function& f) override {
    std::vector<Instruction*> work;
    for (BasicBlock* b : f.blockList())
      for (Instruction* i : b->instList()) work.push_back(i);
    std::set<Instruction*> erased;
    bool changed = false;
    while (!work.empty()) {
      Instruction* i = work.back();
      work.pop_back();
      if (erased.count(i)) continue;
      Value* repl = fold(f, i);
      if (!repl) continue;
      // 用户可能因此变得可折叠，放回工作表
      for (Instruction* u : i->users()) work.push_back(u);
      i->replaceAllUsesWith(repl);
      i->parent()->erase(i);
      erased.insert(i);
      changed = true;
    }
    return changed;
  }

 private:
  Value* fold(Function& f, Instruction* i) {
    if (isPureOp(i->op()) && i->operand(0)->isConstant() && i->operand(1)->isConstant()) {
      auto r = evalBinary(i->op(), static_cast<Constant*>(i->operand(0))->value,
                          static_cast<Constant*>(i->operand(1))->value);
      return r ? f.getConst(*r) : nullptr;  // 除零保持原样，留给运行时
    }
    if (i->op() == Op::Phi && i->numOperands() > 0) {
      Value* v = trivialPhiValue(i);
      return v == i ? nullptr : v;
    }
    return nullptr;
  }
};

class DCE : public FunctionPass {
 public:
  const char* name() const override { return "dce"; }

  // 标记-清除：从有副作用的指令出发，沿操作数标记活指令，其余全部删除。
  // 与"删除无 users 的指令"相比，它能删除互相引用的死环（例如死循环变量的 phi 环）。
  bool run(Function& f) override {
    std::set<Instruction*> live;
    std::vector<Instruction*> work;
    for (BasicBlock* b : f.blockList())
      for (Instruction* i : b->instList())
        if (hasSideEffects(i->op()) && live.insert(i).second) work.push_back(i);
    while (!work.empty()) {
      Instruction* i = work.back();
      work.pop_back();
      for (Value* v : i->operands())
        if (v->isInstruction()) {
          auto* d = static_cast<Instruction*>(v);
          if (live.insert(d).second) work.push_back(d);
        }
    }
    std::vector<Instruction*> dead;
    for (BasicBlock* b : f.blockList())
      for (Instruction* i : b->instList())
        if (!live.count(i)) dead.push_back(i);
    // 先断开死指令之间的引用，再逐个删除
    for (Instruction* i : dead) i->dropAllOperands();
    for (Instruction* i : dead) i->parent()->erase(i);
    return !dead.empty();
  }
};

}  // namespace

std::unique_ptr<FunctionPass> createConstFoldPass() { return std::make_unique<ConstFold>(); }
std::unique_ptr<FunctionPass> createDCEPass() { return std::make_unique<DCE>(); }

}  // namespace moc
