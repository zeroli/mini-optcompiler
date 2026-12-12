// 循环分析：基于回边识别自然循环，构建循环嵌套关系，并提供 preheader 规范化。
#pragma once

#include <memory>
#include <set>
#include <vector>

#include "dominators.h"

namespace moc {

struct Loop {
  BasicBlock* header = nullptr;
  std::set<BasicBlock*> blocks;     // 含 header
  std::vector<BasicBlock*> latches; // 回边的源块
  Loop* parent = nullptr;
  std::vector<Loop*> children;
  int depth() const { return parent ? parent->depth() + 1 : 1; }
  bool contains(const BasicBlock* b) const { return blocks.count(const_cast<BasicBlock*>(b)) > 0; }
  // header 在循环外的前驱
  std::vector<BasicBlock*> outsidePreds() const;
  // 唯一的循环外前驱且它只有一个后继（header）时返回它，否则 nullptr。
  BasicBlock* preheader() const;
};

class LoopInfo {
 public:
  LoopInfo(const Function& f, const DominatorTree& dt);
  // 从内到外（按块数升序）排列的全部循环
  const std::vector<Loop*>& loops() const { return order_; }
  // 包含 b 的最内层循环
  Loop* loopFor(const BasicBlock* b) const;

 private:
  std::vector<std::unique_ptr<Loop>> storage_;
  std::vector<Loop*> order_;
};

// 若循环没有 preheader 就创建一个，返回 preheader。会修改 CFG，调用后需重建分析。
BasicBlock* ensurePreheader(Function& f, Loop& loop);

}  // namespace moc
