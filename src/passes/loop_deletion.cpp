// 循环删除（Loop Deletion）：删除"无副作用、结果不被使用、一定会终止"的循环。
//
// 这种循环常常是其它优化的产物：出口值替换（第 17 步）把循环结果改成闭式计算后，
// 循环本身就只剩下空转。
#include "induction.h"
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

// 循环一定终止：自身及所有子循环的循环次数都可计算。
// （C/C++ 规定无副作用的循环可以假设终止，LLVM 用 mustprogress 属性表达；
//  我们的 IR 没有这样的语义，必须证明有限。）
bool provablyFinite(const Loop& l) {
  if (!InductionInfo(l).tripCount()) return false;
  for (Loop* c : l.children)
    if (!provablyFinite(*c)) return false;
  return true;
}

class LoopDeletion : public FunctionPass {
 public:
  const char* name() const override { return "loop-deletion"; }

  bool run(Function& f) override {
    bool changed = simplifyLoops(f);
    for (bool again = true; again;) {
      again = false;
      DominatorTree dt(f);
      LoopInfo li(f, dt);
      // 由外向内：外层循环能删就不必逐个删内层
      auto loops = li.loops();
      for (auto it = loops.rbegin(); it != loops.rend(); ++it)
        if (tryDelete(f, **it)) {
          changed = again = true;
          break;
        }
    }
    return changed;
  }

 private:
  static bool tryDelete(Function& f, Loop& loop) {
    if (!isSimplifiedLoop(loop)) return false;
    auto exits = exitBlocks(loop);
    if (exits.size() != 1) return false;
    BasicBlock* exit = exits[0];
    BasicBlock* pre = loop.preheader();
    // 1. 无副作用
    for (BasicBlock* b : loop.blocks)
      for (auto& i : b->insts())
        if (i->op() == Op::Store || i->op() == Op::Call || i->op() == Op::Alloca || i->op() == Op::Ret)
          return false;
    // 2. 结果不被使用：出口 phi 的入值都是同一个循环不变量
    std::vector<std::pair<Instruction*, Value*>> phiVals;
    for (Instruction* phi : exit->phis()) {
      Value* v = nullptr;
      for (size_t k = 0; k < phi->numOperands(); ++k) {
        if (!loop.contains(phi->blocks[k])) continue;
        Value* x = phi->operand(k);
        if (!isLoopInvariant(x, loop) || (v && v != x)) return false;
        v = x;
      }
      phiVals.push_back({phi, v});
    }
    // 3. 一定终止
    if (!provablyFinite(loop)) return false;

    // preheader 直接跳到出口
    for (auto& [phi, v] : phiVals) phi->addIncoming(v, pre);
    pre->replaceSuccessor(loop.header, exit);
    f.eraseBlocks(orderedBlocks(f, loop));  // 同时删除出口 phi 中来自循环的入边
    return true;
  }
};

}  // namespace

std::unique_ptr<FunctionPass> createLoopDeletionPass() { return std::make_unique<LoopDeletion>(); }

}  // namespace moc
