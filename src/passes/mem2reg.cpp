// mem2reg：经典 SSA 构造算法（Cytron et al. 1991）。
//
//   1. 找出可提升的 alloca：地址只被 load 读、只被 store 写（地址没有"逃逸"）；
//   2. phi 放置：对每个变量，在其所有定义块（store 所在块）的
//      迭代支配边界 DF+ 处插入 phi；
//   3. 重命名：沿支配树 DFS，为每个变量维护"当前值"栈，
//      load 替换为栈顶，store 压栈，并填写后继块中 phi 的入边。
#include <map>
#include <set>

#include "dominators.h"
#include "passes.h"

namespace moc {

namespace {

bool isPromotable(const Instruction* a) {
  for (const Instruction* u : a->users()) {
    if (u->op() == Op::Load && u->operand(0) == a) continue;
    if (u->op() == Op::Store && u->operand(0) == a && u->operand(1) != a) continue;
    return false;  // 地址被当作值使用（传参、存入内存、参与运算……），视为逃逸
  }
  return true;
}

class Mem2Reg : public FunctionPass {
 public:
  const char* name() const override { return "mem2reg"; }

  bool run(Function& f) override {
    removeUnreachableBlocks(f);
    allocas_.clear();
    allocaIndex_.clear();
    phiVar_.clear();
    for (BasicBlock* b : f.blockList())
      for (Instruction* i : b->instList())
        if (i->op() == Op::Alloca && isPromotable(i)) {
          allocaIndex_[i] = allocas_.size();
          allocas_.push_back(i);
        }
    if (allocas_.empty()) return false;

    DominatorTree dt(f);
    insertPhis(dt);

    stacks_.assign(allocas_.size(), {});
    undef_ = f.getUndef();
    rename(f.entry(), dt);

    for (Instruction* a : allocas_) a->parent()->erase(a);
    return true;
  }

 private:
  void insertPhis(const DominatorTree& dt) {
    for (size_t v = 0; v < allocas_.size(); ++v) {
      Instruction* a = allocas_[v];
      std::set<BasicBlock*> defBlocks;
      for (Instruction* u : a->users())
        if (u->op() == Op::Store) defBlocks.insert(u->parent());
      // 迭代支配边界：新插入的 phi 本身也是定义，需要继续传播。
      std::vector<BasicBlock*> work(defBlocks.begin(), defBlocks.end());
      std::set<BasicBlock*> hasPhi, enqueued(defBlocks);
      while (!work.empty()) {
        BasicBlock* b = work.back();
        work.pop_back();
        for (BasicBlock* d : dt.frontier(b)) {
          if (!hasPhi.insert(d).second) continue;
          auto phi = std::make_unique<Instruction>(Op::Phi, a->name);
          phiVar_[d->insertBefore(d->empty() ? nullptr : d->insts().front().get(), std::move(phi))] = v;
          if (enqueued.insert(d).second) work.push_back(d);
        }
      }
    }
  }

  Value* current(size_t v) const { return stacks_[v].empty() ? undef_ : stacks_[v].back(); }

  void rename(BasicBlock* bb, const DominatorTree& dt) {
    std::vector<size_t> pushed;
    for (Instruction* i : bb->instList()) {
      if (i->op() == Op::Phi) {
        auto it = phiVar_.find(i);
        if (it != phiVar_.end()) {
          stacks_[it->second].push_back(i);
          pushed.push_back(it->second);
        }
      } else if (i->op() == Op::Load) {
        auto it = allocaIndex_.find(i->operand(0));
        if (it == allocaIndex_.end()) continue;
        i->replaceAllUsesWith(current(it->second));
        bb->erase(i);
      } else if (i->op() == Op::Store) {
        auto it = allocaIndex_.find(i->operand(0));
        if (it == allocaIndex_.end()) continue;
        stacks_[it->second].push_back(i->operand(1));
        pushed.push_back(it->second);
        bb->erase(i);
      }
    }
    for (BasicBlock* s : bb->succs())
      for (Instruction* phi : s->phis()) {
        auto it = phiVar_.find(phi);
        if (it != phiVar_.end()) phi->addIncoming(current(it->second), bb);
      }
    for (BasicBlock* c : dt.children(bb)) rename(c, dt);
    for (size_t v : pushed) stacks_[v].pop_back();
  }

  std::vector<Instruction*> allocas_;
  std::map<const Value*, size_t> allocaIndex_;
  std::map<const Instruction*, size_t> phiVar_;
  std::vector<std::vector<Value*>> stacks_;
  Value* undef_ = nullptr;
};

}  // namespace

std::unique_ptr<FunctionPass> createMem2RegPass() { return std::make_unique<Mem2Reg>(); }

}  // namespace moc
