// 所有优化 pass 的工厂函数。
#pragma once

#include <memory>

#include "pass.h"

namespace moc {

// 把只被 load/store 访问的 alloca 提升为 SSA 寄存器（插入 phi）。
std::unique_ptr<FunctionPass> createMem2RegPass();

}  // namespace moc
