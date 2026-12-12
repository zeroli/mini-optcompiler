// CFG 分析：逆后序、支配树、支配边界，以及基于支配关系的 SSA 校验。
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "ir.h"

namespace moc {

// 从入口出发的逆后序（Reverse Post Order），只包含可达块。
// RPO 的性质：除回边外，每条边都从 RPO 序号小的块指向序号大的块。
std::vector<BasicBlock*> computeRPO(const Function& f);

// 删除从入口不可达的块，返回是否有改动。
bool removeUnreachableBlocks(Function& f);

class DominatorTree {
 public:
  explicit DominatorTree(const Function& f);

  const std::vector<BasicBlock*>& rpo() const { return rpo_; }
  bool isReachable(const BasicBlock* b) const { return index_.count(b) > 0; }
  // 直接支配者；入口块或不可达块返回 nullptr。
  BasicBlock* idom(const BasicBlock* b) const;
  // a 支配 b（自反）。不可达块不被任何块支配。
  bool dominates(const BasicBlock* a, const BasicBlock* b) const;
  bool strictlyDominates(const BasicBlock* a, const BasicBlock* b) const { return a != b && dominates(a, b); }
  // 指令级支配：def 的值在 use 处可用。phi 的使用位置视为对应前驱块的末尾。
  bool dominatesUse(const Instruction* def, const Instruction* user, size_t operandIdx) const;
  const std::vector<BasicBlock*>& children(const BasicBlock* b) const;
  // 支配边界 DF(b)：b 支配某前驱但不严格支配自身的那些块。
  const std::vector<BasicBlock*>& frontier(const BasicBlock* b) const;

  // 调试输出：每行 "块: idom=X df={...}"
  std::string dump() const;

 private:
  int idx(const BasicBlock* b) const;
  std::vector<BasicBlock*> rpo_;
  std::unordered_map<const BasicBlock*, int> index_;
  std::vector<int> idom_;
  std::vector<std::vector<BasicBlock*>> children_, df_;
  // 支配树上的 DFS 进入/离开时间戳，用于 O(1) 判断支配关系。
  std::vector<int> tin_, tout_;
};

// SSA 校验：每个使用都被其定义支配（只检查可达块）。
std::vector<std::string> verifySSA(const Function& f);

}  // namespace moc
