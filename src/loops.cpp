#include "loops.h"

#include <algorithm>
#include <map>

namespace moc {

std::vector<BasicBlock*> Loop::outsidePreds() const {
  std::vector<BasicBlock*> r;
  for (BasicBlock* p : header->preds())
    if (!contains(p)) r.push_back(p);
  return r;
}

BasicBlock* Loop::preheader() const {
  auto out = outsidePreds();
  if (out.size() != 1 || out[0]->succs().size() != 1) return nullptr;
  return out[0];
}

LoopInfo::LoopInfo(const Function& /*f*/, const DominatorTree& dt) {
  // 1. 找回边 t -> h（h 支配 t），同一 header 的回边合并为一个循环
  std::map<BasicBlock*, Loop*> byHeader;
  for (BasicBlock* t : dt.rpo())
    for (BasicBlock* h : t->succs())
      if (dt.dominates(h, t)) {
        Loop*& l = byHeader[h];
        if (!l) {
          storage_.push_back(std::make_unique<Loop>());
          l = storage_.back().get();
          l->header = h;
          l->blocks.insert(h);
        }
        l->latches.push_back(t);
        // 2. 从 latch 逆向搜索到 header，途经的块都属于循环体
        std::vector<BasicBlock*> work{t};
        while (!work.empty()) {
          BasicBlock* b = work.back();
          work.pop_back();
          if (!l->blocks.insert(b).second && b != t) continue;
          if (b == h) continue;
          for (BasicBlock* p : b->preds())
            if (dt.isReachable(p) && !l->blocks.count(p)) work.push_back(p);
        }
      }
  for (auto& l : storage_) order_.push_back(l.get());
  std::sort(order_.begin(), order_.end(), [](Loop* a, Loop* b) { return a->blocks.size() < b->blocks.size(); });
  // 3. 嵌套关系：包含自己 header 的、比自己大的最小循环就是父循环
  for (size_t i = 0; i < order_.size(); ++i)
    for (size_t j = i + 1; j < order_.size(); ++j)
      if (order_[j]->contains(order_[i]->header)) {
        order_[i]->parent = order_[j];
        order_[j]->children.push_back(order_[i]);
        break;
      }
}

Loop* LoopInfo::loopFor(const BasicBlock* b) const {
  for (Loop* l : order_)
    if (l->contains(b)) return l;
  return nullptr;
}

BasicBlock* ensurePreheader(Function& f, Loop& loop) {
  if (BasicBlock* p = loop.preheader()) return p;
  BasicBlock* h = loop.header;
  auto outs = loop.outsidePreds();
  BasicBlock* pre = f.insertBlockBefore(h, h->name + ".preheader");
  // header 的每个 phi：把循环外入边汇总到 preheader（多个外部前驱时在 preheader 建 phi）
  for (Instruction* phi : h->phis()) {
    Value* v;
    if (outs.size() == 1) {
      v = phi->incomingValueFor(outs[0]);
    } else {
      auto np = std::make_unique<Instruction>(Op::Phi, phi->name);
      for (BasicBlock* o : outs) np->addIncoming(phi->incomingValueFor(o), o);
      v = pre->append(std::move(np));
    }
    for (BasicBlock* o : outs) phi->removeIncoming(o);
    phi->addIncoming(v, pre);
  }
  for (BasicBlock* o : outs) o->replaceSuccessor(h, pre);
  auto br = std::make_unique<Instruction>(Op::Br);
  br->blocks = {h};
  pre->append(std::move(br));
  return pre;
}

}  // namespace moc
