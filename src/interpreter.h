// IR 解释器：直接执行 IR，用来验证优化前后程序语义一致，
// 并统计执行的指令条数，直观地观察优化效果。
#pragma once

#include <cstdint>
#include <stdexcept>
#include <vector>

#include "ir.h"

namespace moc {

class InterpError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class Interpreter {
 public:
  explicit Interpreter(const Module& m, uint64_t maxSteps = 100000000) : m_(m), maxSteps_(maxSteps) {}

  // 运行指定函数。出错（除零、越界访存、超过步数上限、递归过深）抛 InterpError。
  int64_t run(const std::string& fn, const std::vector<int64_t>& args);
  int64_t run(const Function* f, const std::vector<int64_t>& args);

  // 累计执行的指令条数（含 phi 与终结指令）。
  uint64_t steps() const { return steps_; }
  void resetSteps() { steps_ = 0; }

 private:
  int64_t exec(const Function* f, const std::vector<int64_t>& args, int depth);

  const Module& m_;
  uint64_t maxSteps_;
  uint64_t steps_ = 0;
  // 平坦内存：alloca 追加一个槽位，地址 = 下标 + 1（地址 0 视为空指针）。
  std::vector<int64_t> memory_;
};

}  // namespace moc
