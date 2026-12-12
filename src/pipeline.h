// 优化流水线：按优化级别组装 pass 序列；以及按名字创建 pass。
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "pass.h"

namespace moc {

// 支持的名字：mem2reg constfold dce sccp gvn simplifycfg licm instcombine inline
std::unique_ptr<FunctionPass> createPassByName(const std::string& name);
std::vector<std::string> availablePasses();

// level: 0 不优化；1 基础清理；2 完整流水线。
void buildPipeline(PassManager& pm, int level);
// 按级别优化模块（-O2 会迭代到不动点）。
void optimizeModule(Module& m, int level, bool verifyEach = false);

}  // namespace moc
