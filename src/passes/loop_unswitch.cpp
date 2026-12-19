// 循环外提判断（Loop Unswitching）：把循环内"条件循环不变"的分支提到循环外，
// 复制出两个版本的循环，各自内部不再有这个分支。
//
//   for (...) { if (flag) A; else B; }
// ==>
//   if (flag) for (...) A;  else for (...) B;
//
// 代价是代码膨胀（循环被复制一份），收益是每次迭代少一次判断，
// 而且每个版本的循环体更简单（为向量化、展开等创造条件）。
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

class LoopUnswitch : public FunctionPass {
 public:
  LoopUnswitch(size_t maxLoopSize, int maxUnswitches) : maxSize_(maxLoopSize), budget_(maxUnswitches) {}
  const char* name() const override { return "loop-unswitch"; }

  bool run(Function& f) override {
    bool changed = simplifyLoops(f);
    int budget = budget_;  // 每次外提都使代码翻倍，限制每个函数的次数
    for (bool again = true; again && budget > 0;) {
      again = false;
      DominatorTree dt(f);
      LoopInfo li(f, dt);
      for (Loop* l : li.loops())
        if (unswitch(f, *l)) {
          removeUnreachableBlocks(f);  // 每个版本中未选中的分支已不可达
          simplifyLoops(f);
          --budget;
          changed = again = true;
          break;
        }
    }
    return changed;
  }

 private:
  bool unswitch(Function& f, Loop& loop) {
    if (!isSimplifiedLoop(loop)) return false;
    auto blocks = orderedBlocks(f, loop);
    size_t size = 0;
    for (BasicBlock* b : blocks) size += b->size();
    if (size > maxSize_) return false;
    // 找一个条件循环不变（且不是常数——常数分支交给 SimplifyCFG）的 condbr
    Instruction* br = nullptr;
    for (BasicBlock* b : blocks) {
      Instruction* t = b->terminator();
      if (t->op() == Op::CondBr && !t->operand(0)->isConstant() && isLoopInvariant(t->operand(0), loop) &&
          t->blocks[0] != t->blocks[1]) {
        br = t;
        break;
      }
    }
    if (!br) return false;
    Value* cond = br->operand(0);
    BasicBlock* pre = loop.preheader();
    BasicBlock* bb = br->parent();
    BasicBlock* tTrue = br->blocks[0];
    BasicBlock* tFalse = br->blocks[1];
    auto exits = exitBlocks(loop);

    // 1. 复制整个循环；出口 phi 补上来自副本的入边
    ValueMap vm;
    BlockMap bm;
    cloneBlocks(f, blocks, ".us", vm, bm);
    addExitIncomingsForClone(exits, vm, bm);

    // 2. 原循环只保留真分支，副本只保留假分支
    auto map = [&](BasicBlock* b) { return bm.count(b) ? bm[b] : b; };
    setUnconditionalBr(bb, tTrue);
    setUnconditionalBr(bm[bb], map(tFalse));

    // 3. preheader 根据条件选择进入哪个版本（副本 header 的 phi 入边仍来自 preheader）
    pre->erase(pre->terminator());
    IRBuilder b(&f);
    b.setInsertPoint(pre);
    b.condBr(cond, loop.header, bm[loop.header]);
    return true;
  }

  size_t maxSize_;
  int budget_;
};

}  // namespace

std::unique_ptr<FunctionPass> createLoopUnswitchPass(size_t maxLoopSize, int maxUnswitches) {
  return std::make_unique<LoopUnswitch>(maxLoopSize, maxUnswitches);
}

}  // namespace moc
