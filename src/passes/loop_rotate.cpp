// 循环旋转（Loop Rotation）：把"顶部判断"的 while 循环变为"守卫 + 底部判断"的 do-while 循环。
//
//   P: br H                          P: (H 的副本，用初值)  condbr c0, B, E
//   H: phi..; ...; condbr c, B, E    B: phi [P 副本, P], [L 副本, L]   ← 新 header
//   B: ...                    ==>       ...
//   L: br H                          L: ...; (H 的副本，用迭代值)  condbr cL, B, E
//
// 旋转后 latch 成为唯一的出口块：循环次数分析、展开、剥离都只需处理这一种形状；
// 每次迭代也少执行一条无条件跳转。
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

using VMap = std::map<Value*, Value*>;

Value* lookup(const VMap& m, Value* v) {
  auto it = m.find(v);
  return it == m.end() ? v : it->second;
}

// 把 H 的非 phi、非终结指令复制到 dst 终结指令之前，phi 用 map 中给定的值代替。
void cloneHeaderInto(BasicBlock* h, BasicBlock* dst, VMap& map, const std::string& suffix) {
  for (auto& i : h->insts()) {
    if (i->op() == Op::Phi || i->isTerminator()) continue;
    auto c = std::make_unique<Instruction>(i->op(), i->name.empty() ? "" : i->name + suffix);
    for (Value* v : i->operands()) c->addOperand(lookup(map, v));
    c->callee = i->callee;
    map[i.get()] = dst->insertBeforeTerminator(std::move(c));
  }
}

void setCondBr(BasicBlock* bb, Value* cond, BasicBlock* t, BasicBlock* f) {
  bb->erase(bb->terminator());
  auto br = std::make_unique<Instruction>(Op::CondBr);
  br->addOperand(cond);
  br->blocks = {t, f};
  bb->append(std::move(br));
}

class LoopRotate : public FunctionPass {
 public:
  explicit LoopRotate(size_t maxHeader) : maxHeader_(maxHeader) {}
  const char* name() const override { return "loop-rotate"; }

  bool run(Function& f) override {
    bool changed = simplifyLoops(f);
    for (bool again = true; again;) {
      again = false;
      DominatorTree dt(f);
      LoopInfo li(f, dt);
      for (Loop* l : li.loops())
        if (rotate(f, *l)) {
          simplifyLoops(f);
          changed = again = true;
          break;
        }
    }
    return changed;
  }

 private:
  bool rotate(Function& f, Loop& loop) {
    if (!isSimplifiedLoop(loop)) return false;
    BasicBlock* h = loop.header;
    BasicBlock* p = loop.preheader();
    BasicBlock* l = singleLatch(loop);
    if (l == h || l->terminator()->op() != Op::Br) return false;  // 已经是底部判断
    Instruction* ht = h->terminator();
    if (ht->op() != Op::CondBr) return false;
    BasicBlock* t0 = ht->blocks[0];
    BasicBlock* t1 = ht->blocks[1];
    if (loop.contains(t0) == loop.contains(t1)) return false;  // 必须恰好一边出循环
    BasicBlock* body = loop.contains(t0) ? t0 : t1;
    BasicBlock* exit = loop.contains(t0) ? t1 : t0;
    if (body == h || body->preds().size() != 1) return false;
    size_t n = 0;
    for (auto& i : h->insts()) {
      if (i->op() == Op::Alloca) return false;
      if (i->op() != Op::Phi && !i->isTerminator()) ++n;
    }
    if (n > maxHeader_) return false;

    // body 只有 H 一个前驱，它的 phi 都是平凡的
    for (Instruction* phi : body->phis()) {
      phi->replaceAllUsesWith(phi->incomingValueFor(h));
      body->erase(phi);
    }

    // 1. 把 header 复制到 preheader（守卫）和 latch（底部判断）
    VMap mp, ml;
    for (Instruction* phi : h->phis()) {
      mp[phi] = phi->incomingValueFor(p);
      ml[phi] = phi->incomingValueFor(l);
    }
    cloneHeaderInto(h, p, mp, ".guard");
    cloneHeaderInto(h, l, ml, ".rot");
    Value* cond = ht->operand(0);
    setCondBr(p, lookup(mp, cond), t0, t1);
    setCondBr(l, lookup(ml, cond), t0, t1);

    // 2. 出口 phi：来自 H 的入边拆成来自 P 与 L 的两条
    for (Instruction* phi : exit->phis()) {
      int k = phi->incomingIndex(h);
      if (k < 0) continue;
      Value* v = phi->operand(k);
      phi->removeIncoming(h);
      phi->addIncoming(lookup(mp, v), p);
      phi->addIncoming(lookup(ml, v), l);
    }

    // 3. H 中定义、在循环其余部分使用的值：在新 header（body）建 phi 汇合两份副本
    for (auto& i : h->insts()) {
      if (i->isTerminator()) continue;
      Instruction* nv = nullptr;
      std::vector<Instruction*> users = i->users();
      for (Instruction* u : users)
        for (size_t k = 0; k < u->numOperands(); ++k) {
          if (u->operand(k) != i.get()) continue;
          BasicBlock* at = u->op() == Op::Phi ? u->blocks[k] : u->parent();
          if (at == h) continue;  // H 内部的使用随 H 一起删除
          if (!nv) {
            auto np = std::make_unique<Instruction>(Op::Phi, i->name);
            np->addIncoming(lookup(mp, i.get()), p);
            np->addIncoming(lookup(ml, i.get()), l);
            nv = body->insertAfterPhis(std::move(np));
          }
          u->setOperand(k, nv);
        }
    }

    // 4. H 已没有前驱
    f.eraseBlock(h);
    return true;
  }

  size_t maxHeader_;
};

}  // namespace

std::unique_ptr<FunctionPass> createLoopRotatePass(size_t maxHeaderSize) {
  return std::make_unique<LoopRotate>(maxHeaderSize);
}

}  // namespace moc
