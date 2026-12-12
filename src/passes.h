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

// 若 phi 所有入值相同（忽略自引用）返回该值，否则返回 nullptr。
Value* trivialPhiValue(const Instruction* phi);

}  // namespace moc
