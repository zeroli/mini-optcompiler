// InstCombine：基于模式匹配的窥孔优化（代数化简、规范化、强度削减、重结合）。
// 工作表驱动：一条指令被改写后，它的 users 重新入队。
#include <set>

#include "passes.h"

namespace moc {

namespace {

bool isConst(const Value* v, int64_t c) {
  return v->isConstant() && static_cast<const Constant*>(v)->value == c;
}
const Constant* asConst(const Value* v) { return v->isConstant() ? static_cast<const Constant*>(v) : nullptr; }

int log2Exact(int64_t c) {
  if (c <= 0 || (c & (c - 1)) != 0) return -1;
  int k = 0;
  while ((int64_t(1) << k) != c) ++k;
  return k;
}

class InstCombine : public FunctionPass {
 public:
  const char* name() const override { return "instcombine"; }

  bool run(Function& f) override {
    f_ = &f;
    work_.clear();
    for (BasicBlock* b : f.blockList())
      for (Instruction* i : b->instList()) work_.push_back(i);
    // 删除的指令暂存到 graveyard，直到 pass 结束才释放：
    // 否则新创建的指令可能复用同一地址，被误判为"已删除"。
    std::vector<std::unique_ptr<Instruction>> graveyard;
    std::set<Instruction*> erased;
    bool changed = false;
    while (!work_.empty()) {
      Instruction* i = work_.back();
      work_.pop_back();
      if (erased.count(i) || !isPureOp(i->op())) continue;
      bool modified = false;
      Value* r = combine(i, modified);
      if (r) {
        for (Instruction* u : i->users()) work_.push_back(u);
        i->replaceAllUsesWith(r);
        graveyard.push_back(i->parent()->remove(i));
        graveyard.back()->dropAllOperands();
        erased.insert(i);
        changed = true;
      } else if (modified) {
        work_.push_back(i);  // 原地改写后再试一次
        for (Instruction* u : i->users()) work_.push_back(u);
        changed = true;
      }
    }
    return changed;
  }

 private:
  // 在 before 之前插入新指令并加入工作表
  Instruction* emit(Instruction* before, Op op, Value* a, Value* b, const std::string& n) {
    auto ni = std::make_unique<Instruction>(op, n);
    ni->addOperand(a);
    ni->addOperand(b);
    Instruction* r = before->parent()->insertBefore(before, std::move(ni));
    work_.push_back(r);
    return r;
  }

  // 返回替换值；若只是原地修改（如交换操作数）则设置 modified。
  Value* combine(Instruction* i, bool& modified) {
    Op op = i->op();
    Value* a = i->operand(0);
    Value* b = i->operand(1);

    // 常量折叠
    if (asConst(a) && asConst(b)) {
      auto r = evalBinary(op, asConst(a)->value, asConst(b)->value);
      return r ? f_->getConst(*r) : nullptr;
    }
    // 规范化：交换律运算把常量放到右边
    if (isCommutative(op) && asConst(a)) {
      i->swapOperands();
      modified = true;
      return nullptr;
    }
    // 规范化：sub x, c  =>  add x, -c（让重结合规则只需处理 add）
    if (op == Op::Sub && asConst(b) && !isConst(b, 0)) {
      return emit(i, Op::Add, a, f_->getConst(static_cast<int64_t>(0ULL - static_cast<uint64_t>(asConst(b)->value))),
                  i->name);
    }

    // 恒等元 / 零元
    switch (op) {
      case Op::Add: case Op::Sub: case Op::Or: case Op::Xor: case Op::Shl: case Op::Shr:
        if (isConst(b, 0)) return a;
        break;
      case Op::Mul: case Op::Div:
        if (isConst(b, 1)) return a;
        break;
      default: break;
    }
    if ((op == Op::Mul || op == Op::And) && isConst(b, 0)) return f_->getConst(0);
    if (op == Op::Rem && (isConst(b, 1) || isConst(b, -1))) return f_->getConst(0);
    if (op == Op::And && isConst(b, -1)) return a;
    if (op == Op::Mul && isConst(b, -1)) return emit(i, Op::Sub, f_->getConst(0), a, i->name);

    // 两个操作数相同
    if (a == b) {
      switch (op) {
        case Op::Sub: case Op::Xor: case Op::Ne: case Op::Lt: case Op::Gt:
          return f_->getConst(0);
        case Op::Eq: case Op::Le: case Op::Ge:
          return f_->getConst(1);
        case Op::And: case Op::Or:
          return a;
        case Op::Add:  // x + x => x << 1
          return emit(i, Op::Shl, a, f_->getConst(1), i->name);
        default: break;
      }
    }

    // 强度削减：x * 2^k  =>  x << k
    if (op == Op::Mul && asConst(b)) {
      int k = log2Exact(asConst(b)->value);
      if (k > 0) return emit(i, Op::Shl, a, f_->getConst(k), i->name);
    }

    // 重结合：(x op c1) op c2  =>  x op (c1 op c2)，op ∈ {add, mul, and, or, xor}
    if ((op == Op::Add || op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor) && asConst(b) &&
        a->isInstruction()) {
      auto* inner = static_cast<Instruction*>(a);
      if (inner->op() == op && asConst(inner->operand(1))) {
        int64_t c = *evalBinary(op, asConst(inner->operand(1))->value, asConst(b)->value);
        return emit(i, op, inner->operand(0), f_->getConst(c), i->name);
      }
    }

    // (x + y) - y => x，(x + y) - x => y
    if (op == Op::Sub && a->isInstruction()) {
      auto* inner = static_cast<Instruction*>(a);
      if (inner->op() == Op::Add) {
        if (inner->operand(1) == b) return inner->operand(0);
        if (inner->operand(0) == b) return inner->operand(1);
      }
    }

    // 比较与常量 0/1 的布尔化简：(cmp) ne 0 => cmp，(cmp) eq 0 => 反向 cmp
    if ((op == Op::Ne || op == Op::Eq) && isConst(b, 0) && a->isInstruction() &&
        isCompareOp(static_cast<Instruction*>(a)->op())) {
      auto* c = static_cast<Instruction*>(a);
      if (op == Op::Ne) return c;
      return emit(i, inverse(c->op()), c->operand(0), c->operand(1), i->name);
    }
    return nullptr;
  }

  static Op inverse(Op op) {
    switch (op) {
      case Op::Eq: return Op::Ne;
      case Op::Ne: return Op::Eq;
      case Op::Lt: return Op::Ge;
      case Op::Ge: return Op::Lt;
      case Op::Gt: return Op::Le;
      default: return Op::Gt;  // Le
    }
  }

  Function* f_ = nullptr;
  std::vector<Instruction*> work_;
};

}  // namespace

std::unique_ptr<FunctionPass> createInstCombinePass() { return std::make_unique<InstCombine>(); }

}  // namespace moc
