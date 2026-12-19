#include "loop_utils.h"

#include <algorithm>

namespace moc {

std::string uniqueBlockName(const Function& f, const std::string& base) {
  if (!f.findBlock(base)) return base;
  for (int i = 1;; ++i) {
    std::string n = base + "." + std::to_string(i);
    if (!f.findBlock(n)) return n;
  }
}

BasicBlock* splitPredecessors(Function& f, BasicBlock* target, const std::vector<BasicBlock*>& preds,
                              const std::string& name) {
  BasicBlock* nb = f.insertBlockBefore(target, uniqueBlockName(f, name));
  for (Instruction* phi : target->phis()) {
    Value* v;
    if (preds.size() == 1) {
      v = phi->incomingValueFor(preds[0]);
    } else {
      auto np = std::make_unique<Instruction>(Op::Phi, phi->name);
      for (BasicBlock* p : preds) np->addIncoming(phi->incomingValueFor(p), p);
      v = nb->append(std::move(np));
    }
    for (BasicBlock* p : preds) phi->removeIncoming(p);
    phi->addIncoming(v, nb);
  }
  for (BasicBlock* p : preds) p->replaceSuccessor(target, nb);
  auto br = std::make_unique<Instruction>(Op::Br);
  br->blocks = {target};
  nb->append(std::move(br));
  return nb;
}

std::vector<BasicBlock*> orderedBlocks(const Function& f, const Loop& loop) {
  std::vector<BasicBlock*> r;
  for (BasicBlock* b : f.blockList())
    if (loop.contains(b)) r.push_back(b);
  return r;
}

std::vector<BasicBlock*> exitBlocks(const Loop& loop) {
  std::vector<BasicBlock*> r;
  for (BasicBlock* b : orderedBlocks(*loop.header->parent(), loop))
    for (BasicBlock* s : b->succs())
      if (!loop.contains(s) && std::find(r.begin(), r.end(), s) == r.end()) r.push_back(s);
  return r;
}

std::vector<BasicBlock*> exitingBlocks(const Loop& loop) {
  std::vector<BasicBlock*> r;
  for (BasicBlock* b : orderedBlocks(*loop.header->parent(), loop))
    for (BasicBlock* s : b->succs())
      if (!loop.contains(s)) {
        r.push_back(b);
        break;
      }
  return r;
}

BasicBlock* singleLatch(const Loop& loop) { return loop.latches.size() == 1 ? loop.latches[0] : nullptr; }

bool isLoopInvariant(const Value* v, const Loop& loop) {
  if (!v->isInstruction()) return true;
  return !loop.contains(static_cast<const Instruction*>(v)->parent());
}

namespace {

// 指令 i 的所有"循环外使用"：(使用者, 操作数下标)。
// phi 的使用位置是对应入边的来源块，而不是 phi 所在块——这正是 LCSSA phi 被视为"循环内使用"的原因。
std::vector<std::pair<Instruction*, size_t>> outsideUses(const Instruction* i, const Loop& loop) {
  std::vector<std::pair<Instruction*, size_t>> r;
  std::vector<Instruction*> users = i->users();
  std::sort(users.begin(), users.end());
  users.erase(std::unique(users.begin(), users.end()), users.end());
  for (Instruction* u : users)
    for (size_t k = 0; k < u->numOperands(); ++k) {
      if (u->operand(k) != i) continue;
      BasicBlock* at = u->op() == Op::Phi ? u->blocks[k] : u->parent();
      if (!loop.contains(at)) r.push_back({u, k});
    }
  return r;
}

bool hasDedicatedExits(const Loop& loop) {
  for (BasicBlock* e : exitBlocks(loop))
    for (BasicBlock* p : e->preds())
      if (!loop.contains(p)) return false;
  return true;
}

}  // namespace

bool isLCSSA(const Loop& loop) {
  for (BasicBlock* b : loop.blocks)
    for (auto& i : b->insts())
      if (!outsideUses(i.get(), loop).empty()) return false;
  return true;
}

bool formLCSSA(Loop& loop, const DominatorTree& dt) {
  bool changed = false;
  auto exits = exitBlocks(loop);
  for (BasicBlock* b : orderedBlocks(*loop.header->parent(), loop))
    for (Instruction* i : b->instList()) {
      auto uses = outsideUses(i, loop);
      if (uses.empty()) continue;
      std::map<BasicBlock*, Instruction*> phiIn;  // 出口块 -> 为 i 建的 LCSSA phi
      for (auto& [u, k] : uses) {
        BasicBlock* at = u->op() == Op::Phi ? u->blocks[k] : u->parent();
        // 找一个支配使用点、且被定义点支配的出口块。
        // 定义支配出口块 => 定义支配出口块的每个前驱，因此 phi 的每个入值都合法。
        BasicBlock* exit = nullptr;
        for (BasicBlock* e : exits)
          if (dt.isReachable(e) && dt.dominates(e, at) && dt.dominates(b, e)) {
            exit = e;
            break;
          }
        if (!exit) continue;  // 需要完整的 SSAUpdater 才能处理，这里放弃（循环保持非 LCSSA）
        Instruction*& phi = phiIn[exit];
        if (!phi) {
          auto np = std::make_unique<Instruction>(Op::Phi, i->name.empty() ? "" : i->name + ".lcssa");
          for (BasicBlock* p : exit->preds()) np->addIncoming(i, p);
          phi = exit->insertAfterPhis(std::move(np));
          changed = true;
        }
        u->setOperand(k, phi);
      }
    }
  return changed;
}

bool isSimplifiedLoop(const Loop& loop) {
  return loop.preheader() && singleLatch(loop) && hasDedicatedExits(loop) && isLCSSA(loop);
}

bool simplifyLoops(Function& f) {
  bool changed = false;
  // 每次修改 CFG 后都重建分析，直到所有循环都满足 1~3。
  for (bool again = true; again;) {
    again = false;
    DominatorTree dt(f);
    LoopInfo li(f, dt);
    for (Loop* l : li.loops()) {
      if (!l->preheader()) {
        ensurePreheader(f, *l);
      } else if (l->latches.size() > 1) {
        splitPredecessors(f, l->header, l->latches, l->header->name + ".latch");
      } else if (!hasDedicatedExits(*l)) {
        for (BasicBlock* e : exitBlocks(*l)) {
          std::vector<BasicBlock*> in, all = e->preds();
          for (BasicBlock* p : all)
            if (l->contains(p)) in.push_back(p);
          if (in.size() != all.size()) {
            splitPredecessors(f, e, in, e->name + ".loopexit");
            break;
          }
        }
      } else {
        continue;
      }
      changed = again = true;
      break;
    }
  }
  // LCSSA 不改 CFG，一次分析即可；由内向外处理，使外层循环也覆盖内层 LCSSA phi。
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  for (Loop* l : li.loops()) changed |= formLCSSA(*l, dt);
  return changed;
}

Value* mapValue(const ValueMap& vm, Value* v) {
  auto it = vm.find(v);
  return it == vm.end() ? v : it->second;
}

std::vector<BasicBlock*> cloneBlocks(Function& f, const std::vector<BasicBlock*>& blocks, const std::string& suffix,
                                     ValueMap& vmap, BlockMap& bmap) {
  std::vector<BasicBlock*> out;
  for (BasicBlock* b : blocks) {
    BasicBlock* nb = f.addBlock(uniqueBlockName(f, b->name + suffix));
    bmap[b] = nb;
    out.push_back(nb);
  }
  // 两遍：先建所有指令外壳并登记映射，再填操作数——phi 可能引用后面才定义的值
  std::vector<std::pair<Instruction*, Instruction*>> pairs;
  for (BasicBlock* b : blocks)
    for (auto& i : b->insts()) {
      if (vmap.count(i.get())) continue;
      auto c = std::make_unique<Instruction>(i->op(), i->name.empty() ? "" : i->name + suffix);
      c->callee = i->callee;
      Instruction* ci = bmap[b]->append(std::move(c));
      vmap[i.get()] = ci;
      pairs.push_back({i.get(), ci});
    }
  for (auto& [src, dst] : pairs) {
    for (Value* v : src->operands()) dst->addOperand(mapValue(vmap, v));
    for (BasicBlock* t : src->blocks) {
      auto it = bmap.find(t);
      dst->blocks.push_back(it == bmap.end() ? t : it->second);
    }
  }
  return out;
}

void addExitIncomingsForClone(const std::vector<BasicBlock*>& exits, const ValueMap& vmap, const BlockMap& bmap) {
  for (BasicBlock* e : exits)
    for (Instruction* phi : e->phis()) {
      size_t n = phi->numOperands();
      for (size_t k = 0; k < n; ++k) {
        auto it = bmap.find(phi->blocks[k]);
        if (it != bmap.end()) phi->addIncoming(mapValue(vmap, phi->operand(k)), it->second);
      }
    }
}

}  // namespace moc
