#include "ir.h"

#include <algorithm>
#include <climits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace moc {

// ======================= 操作码 =======================

namespace {
struct OpInfo {
  Op op;
  const char* name;
};
const OpInfo kOps[] = {
    {Op::Add, "add"},       {Op::Sub, "sub"},     {Op::Mul, "mul"},       {Op::Div, "div"},
    {Op::Rem, "rem"},       {Op::And, "and"},     {Op::Or, "or"},         {Op::Xor, "xor"},
    {Op::Shl, "shl"},       {Op::Shr, "shr"},     {Op::Eq, "eq"},         {Op::Ne, "ne"},
    {Op::Lt, "lt"},         {Op::Le, "le"},       {Op::Gt, "gt"},         {Op::Ge, "ge"},
    {Op::Alloca, "alloca"}, {Op::Load, "load"},   {Op::Store, "store"},   {Op::Phi, "phi"},
    {Op::Call, "call"},     {Op::Br, "br"},       {Op::CondBr, "condbr"}, {Op::Ret, "ret"},
};
}  // namespace

const char* opName(Op op) {
  for (const auto& e : kOps)
    if (e.op == op) return e.name;
  return "?";
}

std::optional<Op> opFromName(const std::string& name) {
  for (const auto& e : kOps)
    if (name == e.name) return e.op;
  return std::nullopt;
}

bool isBinaryOp(Op op) { return op >= Op::Add && op <= Op::Shr; }
bool isCompareOp(Op op) { return op >= Op::Eq && op <= Op::Ge; }
bool isTerminator(Op op) { return op == Op::Br || op == Op::CondBr || op == Op::Ret; }
bool isCommutative(Op op) {
  switch (op) {
    case Op::Add: case Op::Mul: case Op::And: case Op::Or: case Op::Xor: case Op::Eq: case Op::Ne:
      return true;
    default:
      return false;
  }
}
bool hasSideEffects(Op op) { return op == Op::Store || op == Op::Call || isTerminator(op); }
bool producesValue(Op op) { return !(op == Op::Store || isTerminator(op)); }
bool isPureOp(Op op) { return isBinaryOp(op) || isCompareOp(op); }

std::optional<int64_t> evalBinary(Op op, int64_t a, int64_t b) {
  // 用无符号运算实现回绕，避免有符号溢出的未定义行为。
  uint64_t ua = static_cast<uint64_t>(a), ub = static_cast<uint64_t>(b);
  switch (op) {
    case Op::Add: return static_cast<int64_t>(ua + ub);
    case Op::Sub: return static_cast<int64_t>(ua - ub);
    case Op::Mul: return static_cast<int64_t>(ua * ub);
    case Op::Div:
      if (b == 0) return std::nullopt;
      if (a == INT64_MIN && b == -1) return INT64_MIN;
      return a / b;
    case Op::Rem:
      if (b == 0) return std::nullopt;
      if (a == INT64_MIN && b == -1) return 0;
      return a % b;
    case Op::And: return a & b;
    case Op::Or: return a | b;
    case Op::Xor: return a ^ b;
    case Op::Shl: return static_cast<int64_t>(ua << (ub & 63));
    case Op::Shr: return a >> (ub & 63);  // 算术右移
    case Op::Eq: return a == b;
    case Op::Ne: return a != b;
    case Op::Lt: return a < b;
    case Op::Le: return a <= b;
    case Op::Gt: return a > b;
    case Op::Ge: return a >= b;
    default: return std::nullopt;
  }
}

// ======================= Value / Instruction =======================

static void removeOneUser(std::vector<Instruction*>& users, Instruction* u) {
  auto it = std::find(users.begin(), users.end(), u);
  if (it != users.end()) users.erase(it);
}

void Value::replaceAllUsesWith(Value* v) {
  if (v == this) return;
  std::vector<Instruction*> us = users_;
  for (Instruction* u : us)
    for (size_t i = 0; i < u->numOperands(); ++i)
      if (u->operand(i) == this) u->setOperand(i, v);
}

void Instruction::setOperand(size_t i, Value* v) {
  if (ops_[i]) removeOneUser(ops_[i]->users_, this);
  ops_[i] = v;
  if (v) v->users_.push_back(this);
}

void Instruction::addOperand(Value* v) {
  ops_.push_back(v);
  if (v) v->users_.push_back(this);
}

void Instruction::removeOperand(size_t i) {
  if (ops_[i]) removeOneUser(ops_[i]->users_, this);
  ops_.erase(ops_.begin() + static_cast<long>(i));
}

void Instruction::dropAllOperands() {
  for (Value* v : ops_)
    if (v) removeOneUser(v->users_, this);
  ops_.clear();
}

void Instruction::swapOperands() { std::swap(ops_[0], ops_[1]); }

void Instruction::addIncoming(Value* v, BasicBlock* bb) {
  addOperand(v);
  blocks.push_back(bb);
}

int Instruction::incomingIndex(const BasicBlock* bb) const {
  for (size_t i = 0; i < blocks.size(); ++i)
    if (blocks[i] == bb) return static_cast<int>(i);
  return -1;
}

Value* Instruction::incomingValueFor(const BasicBlock* bb) const {
  int i = incomingIndex(bb);
  return i < 0 ? nullptr : ops_[static_cast<size_t>(i)];
}

void Instruction::removeIncoming(const BasicBlock* bb) {
  for (size_t i = blocks.size(); i-- > 0;) {
    if (blocks[i] == bb) {
      removeOperand(i);
      blocks.erase(blocks.begin() + static_cast<long>(i));
    }
  }
}

// ======================= BasicBlock =======================

std::vector<Instruction*> BasicBlock::instList() const {
  std::vector<Instruction*> r;
  r.reserve(insts_.size());
  for (const auto& i : insts_) r.push_back(i.get());
  return r;
}

Instruction* BasicBlock::terminator() const {
  if (insts_.empty() || !insts_.back()->isTerminator()) return nullptr;
  return insts_.back().get();
}

std::vector<BasicBlock*> BasicBlock::succs() const {
  std::vector<BasicBlock*> r;
  Instruction* t = terminator();
  if (!t || t->op() == Op::Ret) return r;
  for (BasicBlock* b : t->blocks)
    if (std::find(r.begin(), r.end(), b) == r.end()) r.push_back(b);
  return r;
}

std::vector<BasicBlock*> BasicBlock::preds() const {
  std::vector<BasicBlock*> r;
  for (const auto& b : parent_->blocks()) {
    auto s = b->succs();
    if (std::find(s.begin(), s.end(), this) != s.end()) r.push_back(b.get());
  }
  return r;
}

std::vector<Instruction*> BasicBlock::phis() const {
  std::vector<Instruction*> r;
  for (const auto& i : insts_) {
    if (i->op() != Op::Phi) break;
    r.push_back(i.get());
  }
  return r;
}

Instruction* BasicBlock::append(std::unique_ptr<Instruction> inst) {
  inst->parent_ = this;
  insts_.push_back(std::move(inst));
  return insts_.back().get();
}

Instruction* BasicBlock::insertBefore(Instruction* pos, std::unique_ptr<Instruction> inst) {
  if (!pos) return append(std::move(inst));
  size_t idx = indexOf(pos);
  inst->parent_ = this;
  Instruction* raw = inst.get();
  insts_.insert(insts_.begin() + static_cast<long>(idx), std::move(inst));
  return raw;
}

Instruction* BasicBlock::insertBeforeTerminator(std::unique_ptr<Instruction> inst) {
  return insertBefore(terminator(), std::move(inst));
}

Instruction* BasicBlock::insertAfterPhis(std::unique_ptr<Instruction> inst) {
  size_t i = 0;
  while (i < insts_.size() && insts_[i]->op() == Op::Phi) ++i;
  return insertBefore(i < insts_.size() ? insts_[i].get() : nullptr, std::move(inst));
}

size_t BasicBlock::indexOf(const Instruction* inst) const {
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].get() == inst) return i;
  throw std::logic_error("instruction not in block " + name);
}

std::unique_ptr<Instruction> BasicBlock::remove(Instruction* inst) {
  size_t idx = indexOf(inst);
  std::unique_ptr<Instruction> p = std::move(insts_[idx]);
  insts_.erase(insts_.begin() + static_cast<long>(idx));
  p->parent_ = nullptr;
  return p;
}

void BasicBlock::erase(Instruction* inst) {
  if (inst->hasUsers())
    throw std::logic_error("erasing instruction that still has users (block " + name + ")");
  remove(inst);  // unique_ptr 析构时自动 dropAllOperands
}

void BasicBlock::replaceSuccessor(BasicBlock* from, BasicBlock* to) {
  if (Instruction* t = terminator())
    for (auto& b : t->blocks)
      if (b == from) b = to;
}

void BasicBlock::replacePhiIncomingBlock(BasicBlock* from, BasicBlock* to) {
  for (Instruction* p : phis())
    for (auto& b : p->blocks)
      if (b == from) b = to;
}

void BasicBlock::removePhiIncoming(BasicBlock* pred) {
  for (Instruction* p : phis()) p->removeIncoming(pred);
}

// ======================= Function / Module =======================

Function::~Function() {
  // 先断开所有 use-def 关系，再销毁，避免析构顺序导致悬空指针。
  for (auto& b : blocks_)
    for (auto& i : b->insts_) i->dropAllOperands();
}

Argument* Function::addArg(const std::string& n) {
  args_.push_back(std::make_unique<Argument>(n, static_cast<unsigned>(args_.size()), this));
  return args_.back().get();
}

BasicBlock* Function::addBlock(const std::string& n) {
  blocks_.push_back(std::make_unique<BasicBlock>(n, this));
  return blocks_.back().get();
}

BasicBlock* Function::insertBlockAfter(BasicBlock* after, const std::string& n) {
  for (size_t i = 0; i < blocks_.size(); ++i) {
    if (blocks_[i].get() == after) {
      auto it = blocks_.insert(blocks_.begin() + static_cast<long>(i) + 1, std::make_unique<BasicBlock>(n, this));
      return it->get();
    }
  }
  return addBlock(n);
}

BasicBlock* Function::insertBlockBefore(BasicBlock* before, const std::string& n) {
  for (size_t i = 0; i < blocks_.size(); ++i) {
    if (blocks_[i].get() == before) {
      auto it = blocks_.insert(blocks_.begin() + static_cast<long>(i), std::make_unique<BasicBlock>(n, this));
      return it->get();
    }
  }
  return addBlock(n);
}

std::vector<BasicBlock*> Function::blockList() const {
  std::vector<BasicBlock*> r;
  for (const auto& b : blocks_) r.push_back(b.get());
  return r;
}

BasicBlock* Function::findBlock(const std::string& n) const {
  for (const auto& b : blocks_)
    if (b->name == n) return b.get();
  return nullptr;
}

void Function::eraseBlocks(const std::vector<BasicBlock*>& bbs) {
  std::set<BasicBlock*> dead(bbs.begin(), bbs.end());
  for (BasicBlock* bb : bbs)
    for (BasicBlock* s : bb->succs())
      if (!dead.count(s)) s->removePhiIncoming(bb);
  for (BasicBlock* bb : bbs)
    for (auto& i : bb->insts_) {
      i->replaceAllUsesWith(getUndef());
      i->dropAllOperands();
    }
  blocks_.erase(std::remove_if(blocks_.begin(), blocks_.end(),
                               [&](const std::unique_ptr<BasicBlock>& b) { return dead.count(b.get()) > 0; }),
                blocks_.end());
}

size_t Function::instructionCount() const {
  size_t n = 0;
  for (const auto& b : blocks_) n += b->size();
  return n;
}

Constant* Function::getConst(int64_t v) const { return parent_->getConst(v); }
Undef* Function::getUndef() const { return parent_->getUndef(); }

Module::~Module() { functions_.clear(); }

Function* Module::addFunction(const std::string& n) {
  functions_.push_back(std::make_unique<Function>(n, this));
  return functions_.back().get();
}

Function* Module::getFunction(const std::string& n) const {
  for (const auto& f : functions_)
    if (f->name == n) return f.get();
  return nullptr;
}

Constant* Module::getConst(int64_t v) {
  auto& slot = consts_[v];
  if (!slot) slot = std::make_unique<Constant>(v);
  return slot.get();
}

// ======================= IRBuilder =======================

Instruction* IRBuilder::insert(std::unique_ptr<Instruction> inst) {
  if (!bb_) throw std::logic_error("IRBuilder: no insertion point");
  return bb_->insertBefore(before_, std::move(inst));
}

Instruction* IRBuilder::binary(Op op, Value* a, Value* b, const std::string& n) {
  auto i = std::make_unique<Instruction>(op, n);
  i->addOperand(a);
  i->addOperand(b);
  return insert(std::move(i));
}

Instruction* IRBuilder::alloc(const std::string& n) { return insert(std::make_unique<Instruction>(Op::Alloca, n)); }

Instruction* IRBuilder::load(Value* ptr, const std::string& n) {
  auto i = std::make_unique<Instruction>(Op::Load, n);
  i->addOperand(ptr);
  return insert(std::move(i));
}

Instruction* IRBuilder::store(Value* ptr, Value* v) {
  auto i = std::make_unique<Instruction>(Op::Store);
  i->addOperand(ptr);
  i->addOperand(v);
  return insert(std::move(i));
}

Instruction* IRBuilder::phi(const std::string& n) {
  auto i = std::make_unique<Instruction>(Op::Phi, n);
  if (!bb_) throw std::logic_error("IRBuilder: no insertion point");
  return bb_->insertAfterPhis(std::move(i));
}

Instruction* IRBuilder::call(Function* callee, const std::vector<Value*>& args, const std::string& n) {
  auto i = std::make_unique<Instruction>(Op::Call, n);
  i->callee = callee;
  for (Value* a : args) i->addOperand(a);
  return insert(std::move(i));
}

Instruction* IRBuilder::br(BasicBlock* target) {
  auto i = std::make_unique<Instruction>(Op::Br);
  i->blocks = {target};
  return insert(std::move(i));
}

Instruction* IRBuilder::condBr(Value* cond, BasicBlock* t, BasicBlock* f) {
  auto i = std::make_unique<Instruction>(Op::CondBr);
  i->addOperand(cond);
  i->blocks = {t, f};
  return insert(std::move(i));
}

Instruction* IRBuilder::ret(Value* v) {
  auto i = std::make_unique<Instruction>(Op::Ret);
  i->addOperand(v);
  return insert(std::move(i));
}

// ======================= 打印 =======================

namespace {
// 为值和块分配唯一的打印名：有名字的沿用（冲突时加 .N 后缀），无名字的用 tN。
class Namer {
 public:
  explicit Namer(const Function& f) {
    for (const auto& a : f.args()) assign(a.get(), a->name);
    for (const auto& b : f.blocks()) {
      std::string base = b->name.empty() ? "bb" : b->name;
      std::string s = base;
      for (int k = 1; usedBlocks_.count(s); ++k) s = base + "." + std::to_string(k);
      usedBlocks_.insert(s);
      blockNames_[b.get()] = s;
      for (const auto& i : b->insts())
        if (producesValue(i->op())) assign(i.get(), i->name);
    }
  }

  std::string ref(const Value* v) const {
    if (!v) return "<null>";
    if (v->isConstant()) return std::to_string(static_cast<const Constant*>(v)->value);
    if (v->isUndef()) return "undef";
    auto it = names_.find(v);
    return it == names_.end() ? "%<badref:" + v->name + ">" : "%" + it->second;
  }

  std::string block(const BasicBlock* b) const {
    auto it = blockNames_.find(b);
    return it == blockNames_.end() ? "<badblock>" : it->second;
  }

 private:
  void assign(const Value* v, const std::string& n) {
    std::string base = n.empty() ? "t" + std::to_string(tmp_++) : n;
    std::string s = base;
    for (int k = 1; used_.count(s); ++k) s = base + "." + std::to_string(k);
    used_.insert(s);
    names_[v] = s;
  }
  int tmp_ = 0;
  std::set<std::string> used_, usedBlocks_;
  std::unordered_map<const Value*, std::string> names_;
  std::unordered_map<const BasicBlock*, std::string> blockNames_;
};

void printInst(std::ostream& os, const Instruction& i, const Namer& nm) {
  os << "  ";
  if (producesValue(i.op())) os << nm.ref(&i) << " = ";
  os << opName(i.op());
  switch (i.op()) {
    case Op::Phi:
      for (size_t k = 0; k < i.numOperands(); ++k)
        os << (k ? ", [" : " [") << nm.ref(i.operand(k)) << ", "
           << (k < i.blocks.size() ? nm.block(i.blocks[k]) : "<?>") << "]";
      break;
    case Op::Call:
      os << " @" << (i.callee ? i.callee->name : "<null>") << "(";
      for (size_t k = 0; k < i.numOperands(); ++k) os << (k ? ", " : "") << nm.ref(i.operand(k));
      os << ")";
      break;
    default: {
      bool first = true;
      for (const Value* v : i.operands()) {
        os << (first ? " " : ", ") << nm.ref(v);
        first = false;
      }
      for (const BasicBlock* b : i.blocks) {
        os << (first ? " " : ", ") << nm.block(b);
        first = false;
      }
    }
  }
  os << "\n";
}
}  // namespace

void printFunction(std::ostream& os, const Function& f) {
  Namer nm(f);
  os << "func @" << f.name << "(";
  for (size_t k = 0; k < f.args().size(); ++k) os << (k ? ", " : "") << nm.ref(f.arg(k));
  os << ") {\n";
  for (const auto& b : f.blocks()) {
    os << nm.block(b.get()) << ":\n";
    for (const auto& i : b->insts()) printInst(os, *i, nm);
  }
  os << "}\n";
}

void printModule(std::ostream& os, const Module& m) {
  bool first = true;
  for (const auto& f : m.functions()) {
    if (!first) os << "\n";
    printFunction(os, *f);
    first = false;
  }
}

std::string toString(const Function& f) {
  std::ostringstream os;
  printFunction(os, f);
  return os.str();
}

std::string toString(const Module& m) {
  std::ostringstream os;
  printModule(os, m);
  return os.str();
}

// ======================= 校验 =======================

std::vector<std::string> verifyFunction(const Function& f) {
  std::vector<std::string> errs;
  auto err = [&](const BasicBlock* b, const std::string& msg) {
    errs.push_back("@" + f.name + " block " + (b ? b->name : "?") + ": " + msg);
  };
  if (f.blocks().empty()) {
    errs.push_back("@" + f.name + ": function has no blocks");
    return errs;
  }
  std::set<const BasicBlock*> ownBlocks;
  for (const auto& b : f.blocks()) ownBlocks.insert(b.get());

  for (const auto& bp : f.blocks()) {
    const BasicBlock* b = bp.get();
    if (b->empty()) {
      err(b, "empty block");
      continue;
    }
    if (!b->terminator()) err(b, "block does not end with a terminator");
    bool seenNonPhi = false;
    auto preds = b->preds();
    for (size_t idx = 0; idx < b->size(); ++idx) {
      const Instruction* i = b->insts()[idx].get();
      std::string iname = std::string(opName(i->op()));
      if (i->parent() != b) err(b, iname + ": wrong parent pointer");
      if (i->isTerminator() && idx + 1 != b->size()) err(b, iname + ": terminator in the middle of block");
      if (i->op() == Op::Phi) {
        if (seenNonPhi) err(b, "phi not at the beginning of block");
      } else {
        seenNonPhi = true;
      }
      // 操作数个数
      size_t want = 0;
      bool checkCount = true;
      if (isBinaryOp(i->op()) || isCompareOp(i->op()) || i->op() == Op::Store) want = 2;
      else if (i->op() == Op::Load || i->op() == Op::CondBr || i->op() == Op::Ret) want = 1;
      else if (i->op() == Op::Phi) want = i->blocks.size();
      else if (i->op() == Op::Call) {
        if (!i->callee) {
          err(b, "call without callee");
          checkCount = false;
        } else {
          want = i->callee->args().size();
        }
      }
      if (checkCount && i->numOperands() != want)
        err(b, iname + ": expected " + std::to_string(want) + " operands, got " + std::to_string(i->numOperands()));
      // 块引用
      size_t wantBlocks = i->op() == Op::Br ? 1 : i->op() == Op::CondBr ? 2 : 0;
      if (i->op() != Op::Phi && i->blocks.size() != wantBlocks) err(b, iname + ": wrong number of block targets");
      for (const BasicBlock* t : i->blocks)
        if (!ownBlocks.count(t)) err(b, iname + ": references a block outside the function");
      // 操作数合法性 & use 链一致性
      for (const Value* v : i->operands()) {
        if (!v) {
          err(b, iname + ": null operand");
          continue;
        }
        if (v->isInstruction()) {
          auto* d = static_cast<const Instruction*>(v);
          if (!d->parent() || !ownBlocks.count(d->parent())) err(b, iname + ": operand defined outside function");
          if (!producesValue(d->op())) err(b, iname + ": operand does not produce a value");
        } else if (v->isArgument()) {
          if (static_cast<const Argument*>(v)->parent != &f) err(b, iname + ": argument of another function");
        }
        if (std::find(v->users().begin(), v->users().end(), i) == v->users().end())
          err(b, iname + ": missing entry in operand's user list");
      }
      // phi 的入边必须与前驱一一对应
      if (i->op() == Op::Phi) {
        std::set<const BasicBlock*> seen;
        for (const BasicBlock* in : i->blocks) {
          if (!seen.insert(in).second) err(b, "phi has duplicate incoming block " + (in ? in->name : "?"));
          if (std::find(preds.begin(), preds.end(), in) == preds.end())
            err(b, "phi incoming block " + (in ? in->name : "?") + " is not a predecessor");
        }
        for (const BasicBlock* p : preds)
          if (!seen.count(p)) err(b, "phi missing incoming value for predecessor " + p->name);
      }
    }
  }
  return errs;
}

std::vector<std::string> verifyModule(const Module& m) {
  std::vector<std::string> all;
  for (const auto& f : m.functions()) {
    auto e = verifyFunction(*f);
    all.insert(all.end(), e.begin(), e.end());
  }
  return all;
}

}  // namespace moc
