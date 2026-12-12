// SimplifyCFG：反复应用一组局部 CFG 化简规则，直到不动点。
//   1. 常量条件 / 两目标相同的 condbr → br；
//   2. 删除不可达块；
//   3. 单入边块的 phi 直接替换为其入值；
//   4. 合并：B 只有唯一前驱 P，且 P 只有唯一后继 B → 把 B 拼接到 P 末尾；
//   5. 跳板消除：只含一条 br 的空块，让前驱直接跳到其目标。
#include <algorithm>

#include "dominators.h"
#include "passes.h"

namespace moc {

namespace {

class SimplifyCFG : public FunctionPass {
 public:
  const char* name() const override { return "simplifycfg"; }

  bool run(Function& f) override {
    bool any = false;
    bool changed = true;
    while (changed) {
      changed = false;
      changed |= foldBranches(f);
      changed |= removeUnreachableBlocks(f);
      changed |= foldSinglePredPhis(f);
      changed |= mergeBlocks(f);
      changed |= skipEmptyBlocks(f);
      any |= changed;
    }
    return any;
  }

 private:
  static bool foldBranches(Function& f) {
    bool changed = false;
    for (BasicBlock* b : f.blockList()) {
      Instruction* t = b->terminator();
      if (!t || t->op() != Op::CondBr) continue;
      if (t->blocks[0] == t->blocks[1]) {
        setUnconditionalBr(b, t->blocks[0]);
        changed = true;
      } else if (t->operand(0)->isConstant()) {
        bool c = static_cast<Constant*>(t->operand(0))->value != 0;
        setUnconditionalBr(b, t->blocks[c ? 0 : 1]);
        changed = true;
      }
    }
    return changed;
  }

  static bool foldSinglePredPhis(Function& f) {
    bool changed = false;
    for (BasicBlock* b : f.blockList()) {
      if (b->preds().size() != 1) continue;
      for (Instruction* p : b->phis()) {
        Value* v = p->operand(0);
        p->replaceAllUsesWith(v == p ? f.getUndef() : v);
        b->erase(p);
        changed = true;
      }
    }
    return changed;
  }

  static bool mergeBlocks(Function& f) {
    for (BasicBlock* b : f.blockList()) {
      if (b == f.entry()) continue;
      auto preds = b->preds();
      if (preds.size() != 1) continue;
      BasicBlock* p = preds[0];
      if (p == b || p->succs().size() != 1) continue;
      if (!b->phis().empty()) continue;  // 由 foldSinglePredPhis 先处理
      p->erase(p->terminator());
      for (Instruction* i : b->instList()) p->append(b->remove(i));
      // b 的后继中，来自 b 的 phi 入边改为来自 p
      for (BasicBlock* s : p->succs()) s->replacePhiIncomingBlock(b, p);
      f.eraseBlock(b);
      return true;  // 块列表已变，重新开始
    }
    return false;
  }

  // b 只含 "br s"：把 b 的每个前驱直接连到 s。
  // 若 s 有 phi 且某前驱已经是 s 的前驱，会产生冲突的入边，此时放弃。
  static bool skipEmptyBlocks(Function& f) {
    for (BasicBlock* b : f.blockList()) {
      if (b == f.entry() || b->size() != 1) continue;
      Instruction* t = b->terminator();
      if (t->op() != Op::Br) continue;
      BasicBlock* s = t->blocks[0];
      if (s == b) continue;
      auto preds = b->preds();
      auto sPreds = s->preds();
      bool conflict = false;
      if (!s->phis().empty())
        for (BasicBlock* p : preds)
          if (std::find(sPreds.begin(), sPreds.end(), p) != sPreds.end()) conflict = true;
      if (conflict || preds.empty()) continue;
      for (Instruction* phi : s->phis()) {
        Value* v = phi->incomingValueFor(b);
        phi->removeIncoming(b);
        for (BasicBlock* p : preds) phi->addIncoming(v, p);
      }
      for (BasicBlock* p : preds) p->replaceSuccessor(b, s);
      f.eraseBlock(b);
      return true;
    }
    return false;
  }
};

}  // namespace

std::unique_ptr<FunctionPass> createSimplifyCFGPass() { return std::make_unique<SimplifyCFG>(); }

}  // namespace moc
