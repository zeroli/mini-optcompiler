// 循环变换的公共工具：规范形式（LoopSimplify / LCSSA）、出口查询、块克隆。
//
// 几乎所有循环变换都假设循环处于"规范形式"：
//   1. 有 preheader：header 唯一的循环外前驱，且它只跳到 header；
//   2. 唯一 latch：只有一条回边；
//   3. 专用出口（dedicated exits）：每个出口块的前驱全部在循环内；
//   4. LCSSA：循环内定义的值若在循环外使用，必须先经过出口块中的 phi。
// 有了这些保证，复制/搬移循环体时只需要修补极少数位置（preheader、回边、出口 phi）。
#pragma once

#include <map>
#include <string>
#include <vector>

#include "loops.h"

namespace moc {

// 在函数中生成一个尚未使用的块名（base, base.1, base.2 ...）。
std::string uniqueBlockName(const Function& f, const std::string& base);

// 新建块 nb，把 preds 到 target 的边全部改为经过 nb；target 中 phi 的相应入边合并到 nb
// （多个前驱时在 nb 中新建 phi）。返回 nb。
BasicBlock* splitPredecessors(Function& f, BasicBlock* target, const std::vector<BasicBlock*>& preds,
                              const std::string& name);

// 循环外、但有循环内前驱的块（按函数中的顺序，去重）。
std::vector<BasicBlock*> exitBlocks(const Loop& loop);
// 有循环外后继的循环内块。
std::vector<BasicBlock*> exitingBlocks(const Loop& loop);
// 唯一 latch，否则 nullptr。
BasicBlock* singleLatch(const Loop& loop);
// 循环块按函数中的顺序排列（集合本身按指针排序，结果不稳定）。
std::vector<BasicBlock*> orderedBlocks(const Function& f, const Loop& loop);

// 值 v 是否循环不变（常量/参数/循环外定义的指令）。
bool isLoopInvariant(const Value* v, const Loop& loop);

// 循环是否满足 LCSSA。
bool isLCSSA(const Loop& loop);
// 对单个循环建立 LCSSA（需要专用出口）。返回是否插入了 phi。
bool formLCSSA(Loop& loop, const DominatorTree& dt);

// 把函数中所有循环变为规范形式（preheader + 唯一 latch + 专用出口 + LCSSA）。
// 修改 CFG 后分析会失效，调用者之后需要重建 DominatorTree / LoopInfo。
bool simplifyLoops(Function& f);
// 单个循环是否已是规范形式（所有循环变换的前置检查）。
bool isSimplifiedLoop(const Loop& loop);

// ---- 克隆 ----
using ValueMap = std::map<Value*, Value*>;
using BlockMap = std::map<BasicBlock*, BasicBlock*>;

// 映射查找：不在表中则返回自身。
Value* mapValue(const ValueMap& vm, Value* v);

// 复制一组块（新块加在函数末尾，名字加 suffix）。
// * 指令的操作数/块引用若在 vmap/bmap 中则替换为副本，否则保持原样（如循环外的值）；
// * 调用前已在 vmap 中的指令不会被复制（用来"丢弃"header phi，改用指定的值）。
// 返回新块列表；vmap/bmap 中记录原→副本的映射。
std::vector<BasicBlock*> cloneBlocks(Function& f, const std::vector<BasicBlock*>& blocks, const std::string& suffix,
                                     ValueMap& vmap, BlockMap& bmap);

// 复制循环体后：出口块 phi 中每条来自被复制块 X 的入边 [v, X]，添加对应的 [v', X']。
void addExitIncomingsForClone(const std::vector<BasicBlock*>& exits, const ValueMap& vmap, const BlockMap& bmap);

}  // namespace moc
