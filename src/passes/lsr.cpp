// 循环强度削减（Loop Strength Reduction）：把循环中关于归纳变量的乘法换成累加。
//
//   for (i = 0; i < n; ++i) a = i * 12 + b;
// ==>
//   x = b;  for (i = 0; i < n; ++i) { a = x; x += 12; }
//
// 第 11 步 InstCombine 的"强度削减"只能把乘 2^k 换成移位；这里利用归纳变量分析，
// 任意 "仿射值 * 常数" 都能变成一个新的归纳变量，每次迭代只做一次加法。
#include "induction.h"
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

class LoopStrengthReduce : public FunctionPass {
 public:
  const char* name() const override { return "lsr"; }

  bool run(Function& f) override {
    bool changed = simplifyLoops(f);
    DominatorTree dt(f);
    LoopInfo li(f, dt);
    for (Loop* l : li.loops()) changed |= reduce(f, *l);
    return changed;
  }

 private:
  static bool reduce(Function& f, Loop& loop) {
    BasicBlock* pre = loop.preheader();
    BasicBlock* latch = singleLatch(loop);
    if (!pre || !latch) return false;
    InductionInfo ind(loop);
    bool changed = false;
    IRBuilder b(&f);
    for (BasicBlock* bb : orderedBlocks(f, loop))
      for (Instruction* i : bb->instList()) {
        if (i->op() != Op::Mul && i->op() != Op::Shl) continue;
        auto a = ind.get(i);
        if (!a || a->step == 0) continue;
        // 初值在 preheader 计算
        b.setInsertPointBefore(pre->terminator());
        Value* start = materializeAffine(b, *a, 0);
        auto phi = std::make_unique<Instruction>(Op::Phi, i->name.empty() ? "lsr" : i->name + ".lsr");
        Instruction* p = loop.header->insertAfterPhis(std::move(phi));
        // 每次迭代末尾 +step
        b.setInsertPointBefore(latch->terminator());
        Instruction* next = b.add(p, b.c(a->step), p->name + ".next");
        p->addIncoming(start, pre);
        p->addIncoming(next, latch);
        i->replaceAllUsesWith(p);
        bb->erase(i);
        changed = true;
      }
    return changed;
  }
};

}  // namespace

std::unique_ptr<FunctionPass> createLoopStrengthReducePass() { return std::make_unique<LoopStrengthReduce>(); }

}  // namespace moc
