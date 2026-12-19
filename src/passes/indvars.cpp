// 归纳变量化简（IndVarSimplify）之出口值替换（exit value replacement）。
//
// 若循环次数 T 已知，且某个出口值 v 是仿射的 v(t) = scale*base + offset + step*t，
// 那么离开循环时 v 的值就是 v(T-1)，可以直接在出口块用闭式计算，不再依赖循环。
// 例如：for (i = 0; i < 100; ++i) s += 3;  return s;   →   return 300;
// 循环的结果不再被使用后，往往整个循环都能被删除（第 19 步）。
#include "induction.h"
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

class IndVarSimplify : public FunctionPass {
 public:
  const char* name() const override { return "indvars"; }

  bool run(Function& f) override {
    bool changed = simplifyLoops(f);
    DominatorTree dt(f);
    LoopInfo li(f, dt);
    for (Loop* l : li.loops()) changed |= replaceExitValues(f, *l);
    return changed;
  }

 private:
  static bool replaceExitValues(Function& f, Loop& loop) {
    if (!isSimplifiedLoop(loop)) return false;
    InductionInfo ind(loop);
    auto tc = ind.tripCount();  // 隐含：latch 是唯一出口块
    if (!tc) return false;
    BasicBlock* latch = singleLatch(loop);
    BasicBlock* exit = exitBlocks(loop)[0];  // 专用出口 => 唯一前驱就是 latch
    bool changed = false;
    IRBuilder b(&f);
    for (Instruction* phi : exit->phis()) {
      Value* v = phi->incomingValueFor(latch);
      if (!v || !v->isInstruction() || !loop.contains(static_cast<Instruction*>(v)->parent())) continue;
      auto a = ind.get(v);
      if (!a) continue;
      // 插在出口块 phi 之后的第一条非 phi 指令前
      Instruction* pos = nullptr;
      for (auto& i : exit->insts())
        if (i->op() != Op::Phi) {
          pos = i.get();
          break;
        }
      b.setInsertPointBefore(pos);
      Value* nv = materializeAffine(b, *a, *tc - 1);
      phi->replaceAllUsesWith(nv);
      exit->erase(phi);
      changed = true;
    }
    return changed;
  }
};

}  // namespace

std::unique_ptr<FunctionPass> createIndVarSimplifyPass() { return std::make_unique<IndVarSimplify>(); }

}  // namespace moc
