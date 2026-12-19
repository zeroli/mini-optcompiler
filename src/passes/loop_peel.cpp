// 循环剥离（Loop Peeling）：把循环的第一次迭代单独复制到循环前面。
//
// 典型动机：某个 header phi 只有第一次迭代取"初值"，之后都取同一个循环不变量：
//
//   x = init;  for (...) { use(x); x = c; }
//
// 剥离第一次迭代后，剩下的循环里 x 恒等于 c，phi 变成平凡的，后续可常量传播/化简。
// 剥离也是向量化前对齐、消除"首次迭代特判"的常用手段。
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

// 值在第一次迭代与之后不同：latch 入值循环不变、且与初值不同。
bool worthPeeling(const Loop& loop) {
  BasicBlock* pre = loop.preheader();
  BasicBlock* latch = singleLatch(loop);
  for (Instruction* p : loop.header->phis()) {
    Value* init = p->incomingValueFor(pre);
    Value* next = p->incomingValueFor(latch);
    if (next != init && isLoopInvariant(next, loop)) return true;
  }
  return false;
}

class LoopPeel : public FunctionPass {
 public:
  explicit LoopPeel(size_t maxSize) : maxSize_(maxSize) {}
  const char* name() const override { return "loop-peel"; }

  bool run(Function& f) override {
    bool changed = simplifyLoops(f);
    std::set<BasicBlock*> done;
    for (bool again = true; again;) {
      again = false;
      DominatorTree dt(f);
      LoopInfo li(f, dt);
      for (Loop* l : li.loops()) {
        if (done.count(l->header) || !peel(f, *l)) continue;
        done.insert(l->header);
        simplifyLoops(f);
        changed = again = true;
        break;
      }
    }
    return changed;
  }

 private:
  bool peel(Function& f, Loop& loop) {
    if (!isSimplifiedLoop(loop) || !worthPeeling(loop)) return false;
    auto blocks = orderedBlocks(f, loop);
    size_t size = 0;
    for (BasicBlock* b : blocks) size += b->size();
    if (size > maxSize_) return false;

    BasicBlock* pre = loop.preheader();
    BasicBlock* h = loop.header;
    BasicBlock* latch = singleLatch(loop);
    auto exits = exitBlocks(loop);
    auto phis = h->phis();

    // 1. 复制一份循环体作为第一次迭代：header phi 直接取初值
    ValueMap vm;
    for (Instruction* p : phis) vm[p] = p->incomingValueFor(pre);
    BlockMap bm;
    cloneBlocks(f, blocks, ".peel", vm, bm);
    // 2. 剥出的迭代若"继续循环"，就进入原循环；出口 phi 补上来自剥出部分的入边
    BasicBlock* platch = bm[latch];
    platch->replaceSuccessor(bm[h], h);
    addExitIncomingsForClone(exits, vm, bm);
    // 3. 原循环的初值改为剥出迭代算出的迭代值
    for (Instruction* p : phis) {
      Value* next = mapValue(vm, p->incomingValueFor(latch));
      p->removeIncoming(pre);
      p->addIncoming(next, platch);
    }
    // 4. preheader 先进入剥出的迭代
    pre->replaceSuccessor(h, bm[h]);
    return true;
  }

  size_t maxSize_;
};

}  // namespace

std::unique_ptr<FunctionPass> createLoopPeelPass(size_t maxLoopSize) { return std::make_unique<LoopPeel>(maxLoopSize); }

}  // namespace moc
