#include "induction.h"

#include "loop_utils.h"

namespace moc {

namespace {

int64_t wadd(int64_t a, int64_t b) { return static_cast<int64_t>(static_cast<uint64_t>(a) + static_cast<uint64_t>(b)); }
int64_t wmul(int64_t a, int64_t b) { return static_cast<int64_t>(static_cast<uint64_t>(a) * static_cast<uint64_t>(b)); }

Affine invariantAffine(const Value* v) {
  Affine a;
  if (v->isConstant()) {
    a.offset = static_cast<const Constant*>(v)->value;
  } else {
    a.base = const_cast<Value*>(v);
    a.scale = 1;
  }
  return a;
}

// 若 v == phi + d（只经过加减常数），返回 d。
std::optional<int64_t> offsetFrom(const Value* v, const Instruction* phi, int depth = 0) {
  if (v == phi) return 0;
  if (depth > 32 || !v->isInstruction()) return std::nullopt;
  auto* i = static_cast<const Instruction*>(v);
  if (i->op() != Op::Add && i->op() != Op::Sub) return std::nullopt;
  Value *x = i->operand(0), *y = i->operand(1);
  if (i->op() == Op::Add && x->isConstant()) std::swap(x, y);
  if (!y->isConstant()) return std::nullopt;
  int64_t c = static_cast<Constant*>(y)->value;
  auto d = offsetFrom(x, phi, depth + 1);
  if (!d) return std::nullopt;
  return i->op() == Op::Add ? wadd(*d, c) : wadd(*d, wmul(c, -1));
}

// a + k*b（k = ±1），要求两边的 base 相同或至多一边有 base。
std::optional<Affine> addAffine(const Affine& a, const Affine& b, int64_t k) {
  Affine r;
  if (a.base && b.base && a.base != b.base) return std::nullopt;
  r.base = a.base ? a.base : b.base;
  r.scale = wadd(a.base ? a.scale : 0, b.base ? wmul(k, b.scale) : 0);
  if (r.scale == 0) r.base = nullptr;
  r.offset = wadd(a.offset, wmul(k, b.offset));
  r.step = wadd(a.step, wmul(k, b.step));
  return r;
}

Affine mulAffine(Affine a, int64_t c) {
  a.scale = wmul(a.scale, c);
  a.offset = wmul(a.offset, c);
  a.step = wmul(a.step, c);
  if (a.scale == 0) a.base = nullptr;
  return a;
}

Op negate(Op p) {
  switch (p) {
    case Op::Lt: return Op::Ge;
    case Op::Le: return Op::Gt;
    case Op::Gt: return Op::Le;
    case Op::Ge: return Op::Lt;
    case Op::Eq: return Op::Ne;
    default: return Op::Eq;
  }
}

Op swapped(Op p) {
  switch (p) {
    case Op::Lt: return Op::Gt;
    case Op::Le: return Op::Ge;
    case Op::Gt: return Op::Lt;
    case Op::Ge: return Op::Le;
    default: return p;
  }
}

}  // namespace

int64_t Affine::constAt(int64_t t) const { return wadd(offset, wmul(step, t)); }

InductionInfo::InductionInfo(const Loop& loop) : loop_(loop) { analyze(); }

void InductionInfo::analyze() {
  BasicBlock* pre = loop_.preheader();
  BasicBlock* latch = singleLatch(loop_);
  if (!pre || !latch) return;
  // 1. 基本归纳变量：header phi = [s, preheader], [phi + d, latch]
  for (Instruction* phi : loop_.header->phis()) {
    if (phi->numOperands() != 2) continue;
    Value* s = phi->incomingValueFor(pre);
    Value* l = phi->incomingValueFor(latch);
    if (!s || !l || !isLoopInvariant(s, loop_)) continue;
    auto d = offsetFrom(l, phi);
    if (!d) continue;
    Affine a = invariantAffine(s);
    a.step = *d;
    map_[phi] = a;
  }
  // 2. 派生归纳变量：迭代到不动点（块顺序不一定是定义先于使用）
  for (bool progress = true; progress;) {
    progress = false;
    for (BasicBlock* b : loop_.blocks)
      for (auto& i : b->insts()) {
        if (map_.count(i.get())) continue;
        if (auto a = compute(i.get())) {
          map_[i.get()] = *a;
          progress = true;
        }
      }
  }
}

std::optional<Affine> InductionInfo::compute(const Instruction* i) const {
  if (i->op() != Op::Add && i->op() != Op::Sub && i->op() != Op::Mul && i->op() != Op::Shl) return std::nullopt;
  auto a = get(i->operand(0)), b = get(i->operand(1));
  if (!a || !b) return std::nullopt;
  switch (i->op()) {
    case Op::Add: return addAffine(*a, *b, 1);
    case Op::Sub: return addAffine(*a, *b, -1);
    case Op::Mul:
      if (b->isConstant()) return mulAffine(*a, b->offset);
      if (a->isConstant()) return mulAffine(*b, a->offset);
      return std::nullopt;
    case Op::Shl:
      if (b->isConstant() && b->offset >= 0 && b->offset < 63) return mulAffine(*a, int64_t(1) << b->offset);
      return std::nullopt;
    default: return std::nullopt;
  }
}

std::optional<Affine> InductionInfo::get(const Value* v) const {
  auto it = map_.find(v);
  if (it != map_.end()) return it->second;
  if (isLoopInvariant(v, loop_)) return invariantAffine(v);
  return std::nullopt;
}

std::vector<Instruction*> InductionInfo::basicIVs() const {
  std::vector<Instruction*> r;
  for (Instruction* phi : loop_.header->phis()) {
    auto it = map_.find(phi);
    if (it != map_.end() && it->second.step != 0) r.push_back(phi);
  }
  return r;
}

std::optional<int64_t> InductionInfo::tripCount() const {
  BasicBlock* latch = singleLatch(loop_);
  if (!latch) return std::nullopt;
  auto exiting = exitingBlocks(loop_);
  if (exiting.size() != 1 || exiting[0] != latch) return std::nullopt;
  Instruction* term = latch->terminator();
  if (term->op() != Op::CondBr || !term->operand(0)->isInstruction()) return std::nullopt;
  auto* cmp = static_cast<Instruction*>(term->operand(0));
  if (!isCompareOp(cmp->op())) return std::nullopt;
  auto a = get(cmp->operand(0)), b = get(cmp->operand(1));
  if (!a || !b || a->base || b->base) return std::nullopt;
  Op pred = cmp->op();
  if (a->step == 0 && b->step != 0) {
    std::swap(a, b);
    pred = swapped(pred);
  }
  if (a->step == 0 || b->step != 0) return std::nullopt;
  if (term->blocks[0] != loop_.header) pred = negate(pred);  // 统一成"条件为真时继续"
  return solveTripCount(pred, a->offset, a->step, b->offset);
}

std::optional<int64_t> solveTripCount(Op pred, int64_t x0, int64_t s, int64_t n) {
  using i128 = __int128;
  i128 X = x0, S = s, N = n, t;
  auto ceilDiv = [](i128 a, i128 b) { return (a + b - 1) / b; };  // a >= 0, b > 0
  switch (pred) {
    case Op::Lt:  // 在 x >= n 时停止
      if (X >= N) return 1;
      if (S <= 0) return std::nullopt;
      t = ceilDiv(N - X, S);
      break;
    case Op::Le:
      if (X > N) return 1;
      if (S <= 0) return std::nullopt;
      t = (N - X) / S + 1;
      break;
    case Op::Gt:
      if (X <= N) return 1;
      if (S >= 0) return std::nullopt;
      t = ceilDiv(X - N, -S);
      break;
    case Op::Ge:
      if (X < N) return 1;
      if (S >= 0) return std::nullopt;
      t = (X - N) / (-S) + 1;
      break;
    case Op::Ne: {
      i128 d = N - X;
      if (S == 0 || d % S != 0 || d / S < 0) return std::nullopt;
      t = d / S;
      break;
    }
    case Op::Eq:
      return X == N ? 2 : 1;
    default:
      return std::nullopt;
  }
  // 要求在停止前 x 不发生回绕，否则公式不成立
  i128 last = X + S * t;
  if (last > INT64_MAX || last < INT64_MIN || t + 1 > INT64_MAX) return std::nullopt;
  return static_cast<int64_t>(t + 1);
}

Value* materializeAffine(IRBuilder& b, const Affine& a, int64_t t) {
  int64_t c = a.constAt(t);
  if (!a.base) return b.c(c);
  Value* v = a.base;
  if (a.scale != 1) v = b.mul(v, b.c(a.scale));
  if (c != 0) v = b.add(v, b.c(c));
  return v;
}

}  // namespace moc
