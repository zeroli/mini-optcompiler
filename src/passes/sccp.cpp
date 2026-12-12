// 稀疏条件常量传播（Sparse Conditional Constant Propagation）
// Wegman & Zadeck, "Constant Propagation with Conditional Branches", 1991。
//
// 同时在两张图上做乐观的数据流分析：
//   * CFG 边：只有"可执行"的边才会把值传到 phi；
//   * SSA 边：值的格（lattice）一旦下降，就通知其 users 重新计算。
// 格：Top（尚未确定，乐观假设）> Const(c) > Bottom（不是常量）。
#include <map>
#include <set>

#include "dominators.h"
#include "passes.h"

namespace moc {

void setUnconditionalBr(BasicBlock* bb, BasicBlock* target) {
  Instruction* t = bb->terminator();
  for (BasicBlock* s : bb->succs())
    if (s != target) s->removePhiIncoming(bb);
  bb->erase(t);
  auto br = std::make_unique<Instruction>(Op::Br);
  br->blocks = {target};
  bb->append(std::move(br));
}

namespace {

struct Lattice {
  enum State { Top, Const, Bottom } state = Top;
  int64_t value = 0;
  bool operator==(const Lattice& o) const { return state == o.state && (state != Const || value == o.value); }
  bool operator!=(const Lattice& o) const { return !(*this == o); }
  static Lattice constant(int64_t v) { return {Const, v}; }
  static Lattice bottom() { return {Bottom, 0}; }
};

// 格上的交汇（meet）：Top ⊓ x = x；c ⊓ c = c；其它 = Bottom。
Lattice meet(const Lattice& a, const Lattice& b) {
  if (a.state == Lattice::Top) return b;
  if (b.state == Lattice::Top) return a;
  if (a == b) return a;
  return Lattice::bottom();
}

class SCCP : public FunctionPass {
 public:
  const char* name() const override { return "sccp"; }

  bool run(Function& f) override {
    values_.clear();
    execBlocks_.clear();
    execEdges_.clear();
    cfgWork_.clear();
    ssaWork_.clear();

    markEdge(nullptr, f.entry());
    while (!cfgWork_.empty() || !ssaWork_.empty()) {
      while (!cfgWork_.empty()) {
        auto [from, to] = cfgWork_.back();
        cfgWork_.pop_back();
        visitEdge(from, to);
      }
      while (!ssaWork_.empty()) {
        Instruction* i = ssaWork_.back();
        ssaWork_.pop_back();
        visit(i);
      }
    }
    return rewrite(f);
  }

 private:
  Lattice get(Value* v) {
    if (v->isConstant()) return Lattice::constant(static_cast<Constant*>(v)->value);
    if (v->isInstruction()) {
      auto it = values_.find(static_cast<Instruction*>(v));
      return it == values_.end() ? Lattice{} : it->second;
    }
    return Lattice::bottom();  // 参数、undef
  }

  void update(Instruction* i, Lattice nv) {
    Lattice& cur = values_[i];
    if (cur == nv) return;
    cur = nv;
    for (Instruction* u : i->users()) ssaWork_.push_back(u);
  }

  void markEdge(BasicBlock* from, BasicBlock* to) {
    if (!execEdges_.insert({from, to}).second) return;
    cfgWork_.push_back({from, to});
  }

  void visitEdge(BasicBlock* /*from*/, BasicBlock* to) {
    if (execBlocks_.insert(to).second) {
      for (Instruction* i : to->instList()) visit(i);  // 第一次到达：访问全部指令
    } else {
      for (Instruction* p : to->phis()) visit(p);  // 新的入边只影响 phi
    }
  }

  void visit(Instruction* i) {
    if (!execBlocks_.count(i->parent())) return;
    Op op = i->op();
    if (op == Op::Phi) {
      Lattice r;
      for (size_t k = 0; k < i->numOperands(); ++k)
        if (execEdges_.count({i->blocks[k], i->parent()})) r = meet(r, get(i->operand(k)));
      update(i, r);
    } else if (isPureOp(op)) {
      Lattice a = get(i->operand(0)), b = get(i->operand(1));
      if (a.state == Lattice::Bottom || b.state == Lattice::Bottom) {
        update(i, Lattice::bottom());
      } else if (a.state == Lattice::Const && b.state == Lattice::Const) {
        auto r = evalBinary(op, a.value, b.value);
        update(i, r ? Lattice::constant(*r) : Lattice::bottom());
      }
      // 否则仍为 Top，等待操作数确定
    } else if (op == Op::Br) {
      markEdge(i->parent(), i->blocks[0]);
    } else if (op == Op::CondBr) {
      Lattice c = get(i->operand(0));
      if (c.state == Lattice::Const) {
        markEdge(i->parent(), i->blocks[c.value != 0 ? 0 : 1]);
      } else if (c.state == Lattice::Bottom) {
        markEdge(i->parent(), i->blocks[0]);
        markEdge(i->parent(), i->blocks[1]);
      }
    } else if (producesValue(op)) {
      update(i, Lattice::bottom());  // load、call、alloca
    }
  }

  bool rewrite(Function& f) {
    bool changed = false;
    for (BasicBlock* b : f.blockList()) {
      if (!execBlocks_.count(b)) continue;
      for (Instruction* i : b->instList()) {
        if (!producesValue(i->op()) || hasSideEffects(i->op())) continue;
        Lattice v = get(i);
        if (v.state != Lattice::Const) continue;
        i->replaceAllUsesWith(f.getConst(v.value));
        b->erase(i);
        changed = true;
      }
      // 只有一条出边可执行的条件跳转改为无条件跳转
      Instruction* t = b->terminator();
      if (t && t->op() == Op::CondBr && t->blocks[0] != t->blocks[1]) {
        bool e0 = execEdges_.count({b, t->blocks[0]}) > 0;
        bool e1 = execEdges_.count({b, t->blocks[1]}) > 0;
        if (e0 != e1) {
          setUnconditionalBr(b, t->blocks[e0 ? 0 : 1]);
          changed = true;
        }
      }
    }
    changed |= removeUnreachableBlocks(f);
    return changed;
  }

  std::map<Instruction*, Lattice> values_;
  std::set<BasicBlock*> execBlocks_;
  std::set<std::pair<BasicBlock*, BasicBlock*>> execEdges_;
  std::vector<std::pair<BasicBlock*, BasicBlock*>> cfgWork_;
  std::vector<Instruction*> ssaWork_;
};

}  // namespace

std::unique_ptr<FunctionPass> createSCCPPass() { return std::make_unique<SCCP>(); }

}  // namespace moc
