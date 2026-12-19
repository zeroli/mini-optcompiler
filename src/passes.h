// 所有优化 pass 的工厂函数。
#pragma once

#include <memory>

#include "pass.h"

namespace moc {

// 把只被 load/store 访问的 alloca 提升为 SSA 寄存器（插入 phi）。
std::unique_ptr<FunctionPass> createMem2RegPass();
// 常量折叠：两个操作数都是常量的运算直接求值；所有入值相同的 phi 直接替换。
std::unique_ptr<FunctionPass> createConstFoldPass();
// 死代码消除（标记-清除）：删除对副作用无贡献的指令。
std::unique_ptr<FunctionPass> createDCEPass();
// 稀疏条件常量传播：在只考虑可执行路径的前提下传播常量，并删除不可达代码。
std::unique_ptr<FunctionPass> createSCCPPass();
// 全局值编号：沿支配树消除冗余的纯运算（公共子表达式消除的全局版本）。
std::unique_ptr<FunctionPass> createGVNPass();
// CFG 化简：折叠常量分支、合并直线块、消除跳板块、删除不可达块。
std::unique_ptr<FunctionPass> createSimplifyCFGPass();
// 循环不变量外提：把循环中结果不变的纯运算移到 preheader（必要时创建 preheader）。
std::unique_ptr<FunctionPass> createLICMPass();
// 指令合并：代数恒等式、规范化、强度削减（乘 2^k → 左移）、常量重结合。
std::unique_ptr<FunctionPass> createInstCombinePass();
// 函数内联：被调函数指令数 <= threshold 且非直接递归时，把函数体复制到调用点。
std::unique_ptr<FunctionPass> createInlinerPass(size_t threshold = 40);

// ---- 循环优化（docs/14 起） ----
// 循环规范化：preheader、唯一 latch、专用出口、LCSSA。
std::unique_ptr<FunctionPass> createLoopSimplifyPass();
// 循环旋转：while 循环 → 守卫 + do-while（latch 成为唯一出口块）。
std::unique_ptr<FunctionPass> createLoopRotatePass(size_t maxHeaderSize = 16);
// 归纳变量化简：循环次数已知时，用闭式计算替换仿射的循环出口值。
std::unique_ptr<FunctionPass> createIndVarSimplifyPass();
// 循环强度削减：仿射值 * 常数 → 新的归纳变量（每次迭代一次加法）。
std::unique_ptr<FunctionPass> createLoopStrengthReducePass();
// 循环删除：无副作用、结果不被使用、可证明终止的循环。
std::unique_ptr<FunctionPass> createLoopDeletionPass();
// 循环外提判断：复制循环，把循环不变的条件分支提到循环外。
std::unique_ptr<FunctionPass> createLoopUnswitchPass(size_t maxLoopSize = 60, int maxUnswitches = 4);
// 循环展开：T*循环大小 <= fullThreshold 时完全展开，否则尝试按 8/4/2 部分展开（U*大小 <= partialThreshold）。
std::unique_ptr<FunctionPass> createLoopUnrollPass(size_t fullThreshold = 150, size_t partialThreshold = 80);
// 循环剥离：当某个 header phi 只在第一次迭代取初值时，把第一次迭代复制到循环之前。
std::unique_ptr<FunctionPass> createLoopPeelPass(size_t maxLoopSize = 40);

// 把 bb 的终结指令替换为跳往 target 的无条件跳转，并清理其它后继 phi 中来自 bb 的入边。
void setUnconditionalBr(BasicBlock* bb, BasicBlock* target);

// 若 phi 所有入值相同（忽略自引用）返回该值，否则返回 nullptr。
Value* trivialPhiValue(const Instruction* phi);

}  // namespace moc
