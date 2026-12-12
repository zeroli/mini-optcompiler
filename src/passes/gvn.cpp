// GVN：基于支配树的作用域哈希值编号（Dominator-based Value Numbering）。
//
// 沿支配树 DFS，维护一张"表达式 -> 已有值"的作用域哈希表：
// 进入块时把本块的表达式加入表，离开时撤销。若当前表达式已在表中，
// 说明支配者中已经算过同样的值 —— 直接复用，删除当前指令。
#include <algorithm>
#include <functional>
#include <map>
#include <vector>

#include "dominators.h"
#include "passes.h"

namespace moc {

namespace {

struct ExprKey {
  Op op;
  std::vector<const void*> parts;  // 操作数（phi 还包括来源块与所在块）
  bool operator<(const ExprKey& o) const { return op != o.op ? op < o.op : parts < o.parts; }
};

// 比较的"镜像"：a > b 等价于 b < a。
Op swappedCompare(Op op) {
  switch (op) {
    case Op::Gt: return Op::Lt;
    case Op::Ge: return Op::Le;
    case Op::Lt: return Op::Gt;
    case Op::Le: return Op::Ge;
    default: return op;
  }
}

class GVN : public FunctionPass {
 public:
  const char* name() const override { return "gvn"; }

  bool run(Function& f) override {
    table_.clear();
    changed_ = false;
    DominatorTree dt(f);
    walk(f.entry(), dt);
    return changed_;
  }

 private:
  static bool keyFor(const Instruction* i, ExprKey& k) {
    Op op = i->op();
    if (isPureOp(op)) {
      const void* a = i->operand(0);
      const void* b = i->operand(1);
      // 规范化：gt/ge 改写为 lt/le 并交换操作数；交换律运算按地址排序。
      if (op == Op::Gt || op == Op::Ge) {
        op = swappedCompare(op);
        std::swap(a, b);
      } else if (isCommutative(op) && std::less<const void*>()(b, a)) {
        std::swap(a, b);
      }
      k = {op, {a, b}};
      return true;
    }
    if (op == Op::Phi) {
      // 同一块中入值完全相同的两个 phi 等价；入边按来源块排序，与书写顺序无关。
      std::vector<std::pair<const void*, const void*>> in;
      for (size_t n = 0; n < i->numOperands(); ++n) in.push_back({i->blocks[n], i->operand(n)});
      std::sort(in.begin(), in.end(), std::less<std::pair<const void*, const void*>>());
      k = {op, {i->parent()}};
      for (auto& e : in) {
        k.parts.push_back(e.first);
        k.parts.push_back(e.second);
      }
      return true;
    }
    return false;
  }

  void walk(BasicBlock* bb, const DominatorTree& dt) {
    std::vector<ExprKey> added;
    for (Instruction* i : bb->instList()) {
      ExprKey k;
      if (!keyFor(i, k)) continue;
      auto it = table_.find(k);
      if (it != table_.end()) {
        i->replaceAllUsesWith(it->second);
        bb->erase(i);
        changed_ = true;
      } else {
        table_.emplace(k, i);
        added.push_back(k);
      }
    }
    for (BasicBlock* c : dt.children(bb)) walk(c, dt);
    for (const auto& k : added) table_.erase(k);
  }

  std::map<ExprKey, Value*> table_;
  bool changed_ = false;
};

}  // namespace

std::unique_ptr<FunctionPass> createGVNPass() { return std::make_unique<GVN>(); }

}  // namespace moc
