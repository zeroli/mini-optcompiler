// 优化流水线：按优化级别组装 pass 序列；以及按名字创建 pass。
#pragma once

#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "pass.h"

namespace moc {

// 支持的名字：mem2reg constfold dce sccp gvn simplifycfg licm instcombine inline
std::unique_ptr<FunctionPass> createPassByName(const std::string& name);
std::vector<std::string> availablePasses();

// level: 0 不优化；1 基础清理；>=2 完整标量流水线（-O3 在其后追加循环阶段）。
void buildPipeline(PassManager& pm, int level);
// -O3 的循环优化阶段，以及其后的清理阶段。
void buildLoopPipeline(PassManager& pm);
void buildCleanupPipeline(PassManager& pm);
// 按级别优化模块：-O1 跑一次；-O2 迭代到不动点；
// -O3 = -O2 → 循环阶段（一次）→ 清理阶段（迭代到不动点）。
void optimizeModule(Module& m, int level, bool verifyEach = false, std::ostream* printAfterEach = nullptr);

}  // namespace moc
