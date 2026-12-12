// Pass 基础设施：FunctionPass 接口与 PassManager。
#pragma once

#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "ir.h"

namespace moc {

class FunctionPass {
 public:
  virtual ~FunctionPass() = default;
  virtual const char* name() const = 0;
  // 返回是否修改了函数。
  virtual bool run(Function& f) = 0;
};

class PassManager {
 public:
  void add(std::unique_ptr<FunctionPass> p) { passes_.push_back(std::move(p)); }
  // 每个 pass 之后运行结构校验与 SSA 校验，失败抛 std::runtime_error（开发时强烈建议打开）。
  void setVerifyEach(bool v) { verify_ = v; }
  // 每个 pass 之后把 IR 打印到 os（类似 LLVM 的 -print-after-all）。
  void setPrintAfterEach(std::ostream* os) { print_ = os; }

  // 依次对模块中每个函数运行所有 pass，返回是否有改动。
  bool run(Module& m);
  // 反复运行整个流水线直到不再变化（或达到上限）。
  bool runToFixpoint(Module& m, int maxIters = 10);

  size_t size() const { return passes_.size(); }

 private:
  std::vector<std::unique_ptr<FunctionPass>> passes_;
  bool verify_ = false;
  std::ostream* print_ = nullptr;
};

}  // namespace moc
