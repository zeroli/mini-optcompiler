// 循环展开（Loop Unrolling）。
//
// 完全展开：循环次数 T 已知且很小时，把循环体复制 T 份顺序排列，循环本身消失。
// 部分展开：T 能被 U 整除时，循环体复制 U 份，每次迭代做原来 U 次的工作，
//          回边与退出判断的次数降为 1/U。
//
// 只处理最内层、已旋转（latch 是唯一出口块）、循环次数为常数的循环。
#include "induction.h"
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

class LoopUnroll : public FunctionPass {
 public:
  LoopUnroll(size_t fullThreshold, size_t partialThreshold)
      : full_(fullThreshold), partial_(partialThreshold) {}
  const char* name() const override { return "loop-unroll"; }

  bool run(Function& f) override {
    bool changed = simplifyLoops(f);
    std::set<BasicBlock*> done;  // 已展开过的 header（部分展开后循环仍在，不要重复展开）
    for (bool again = true; again;) {
      again = false;
      DominatorTree dt(f);
      LoopInfo li(f, dt);
      for (Loop* l : li.loops()) {
        if (done.count(l->header)) continue;
        if (int u = unroll(f, *l)) {
          if (u > 0) done.insert(l->header);
          simplifyLoops(f);
          changed = again = true;
          break;
        }
      }
    }
    return changed;
  }

 private:
  // 返回 0：未展开；-1：完全展开；>0：部分展开的因子。
  int unroll(Function& f, Loop& loop) {
    if (!loop.children.empty() || !isSimplifiedLoop(loop)) return 0;
    auto tc = InductionInfo(loop).tripCount();
    if (!tc) return 0;
    int64_t T = *tc;
    auto blocks = orderedBlocks(f, loop);
    size_t size = 0;
    for (BasicBlock* b : blocks) size += b->size();

    int64_t U = 0;
    bool fullUnroll = false;
    if (T <= static_cast<int64_t>(full_) && static_cast<uint64_t>(T) * size <= full_) {
      U = T;
      fullUnroll = true;
    } else {
      for (int64_t cand : {8, 4, 2})
        if (T % cand == 0 && static_cast<uint64_t>(cand) * size <= partial_) {
          U = cand;
          break;
        }
    }
    if (U == 0) return 0;

    BasicBlock* h = loop.header;
    BasicBlock* latch = singleLatch(loop);
    BasicBlock* exit = exitBlocks(loop)[0];
    auto phis = h->phis();
    // 修改前记录：header phi 的迭代值、出口 phi 的值
    std::map<Instruction*, Value*> backedge, exitVal;
    for (Instruction* p : phis) backedge[p] = p->incomingValueFor(latch);
    for (Instruction* p : exit->phis()) exitVal[p] = p->incomingValueFor(latch);

    // 1. 复制 U-1 份：第 k 份的 header phi 直接取第 k-1 份的迭代值
    std::vector<ValueMap> maps(1);
    std::vector<BasicBlock*> headers{h}, latches{latch};
    for (int64_t k = 1; k < U; ++k) {
      ValueMap vm;
      for (Instruction* p : phis) vm[p] = mapValue(maps.back(), backedge[p]);
      BlockMap bm;
      cloneBlocks(f, blocks, ".u" + std::to_string(k), vm, bm);
      maps.push_back(std::move(vm));
      headers.push_back(bm[h]);
      latches.push_back(bm[latch]);
    }

    // 2. 串联各份：第 k 份的 latch 无条件跳到第 k+1 份的 header
    for (int64_t k = 0; k + 1 < U; ++k) setUnconditionalBr(latches[k], headers[k + 1]);
    BasicBlock* last = latches.back();
    const ValueMap& lastMap = maps.back();
    if (fullUnroll) {
      setUnconditionalBr(last, exit);
      // header phi 只剩来自 preheader 的入边
      for (Instruction* p : phis) {
        p->replaceAllUsesWith(p->incomingValueFor(loop.preheader()));
        h->erase(p);
      }
    } else {
      // 最后一份保留退出判断，回边指向原 header
      if (last != latch) last->replaceSuccessor(headers.back(), h);
      for (Instruction* p : phis) {
        if (U > 1) p->addIncoming(mapValue(lastMap, backedge[p]), last);
      }
    }
    // 3. 出口 phi 的值来自最后一份
    for (auto& [p, v] : exitVal) {
      if (p->incomingIndex(latch) >= 0) p->removeIncoming(latch);
      if (p->incomingIndex(last) < 0) p->addIncoming(mapValue(lastMap, v), last);
    }
    return fullUnroll ? -1 : static_cast<int>(U);
  }

  size_t full_, partial_;
};

}  // namespace

std::unique_ptr<FunctionPass> createLoopUnrollPass(size_t fullThreshold, size_t partialThreshold) {
  return std::make_unique<LoopUnroll>(fullThreshold, partialThreshold);
}

}  // namespace moc
