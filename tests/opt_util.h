// 优化 pass 测试的公共工具：解析 → 运行 pass（逐个校验）→ 与原程序做差分执行。
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "dominators.h"
#include "interpreter.h"
#include "parser.h"
#include "pass.h"
#include "passes.h"
#include "test.h"

using PassFactory = std::function<std::unique_ptr<moc::FunctionPass>()>;

// 解析并运行给定 pass 序列，每个 pass 之后都做校验。
inline std::unique_ptr<moc::Module> optimize(const std::string& src, const std::vector<PassFactory>& passes) {
  auto m = moc::parseModule(src);
  moc::PassManager pm;
  pm.setVerifyEach(true);
  for (auto& p : passes) pm.add(p());
  pm.run(*m);
  return m;
}

// 在每组输入上比较原程序与优化后程序的返回值；返回 {原步数, 优化后步数}。
inline std::pair<uint64_t, uint64_t> checkSameBehavior(const std::string& src, const moc::Module& opt,
                                                       const std::string& fn,
                                                       const std::vector<std::vector<int64_t>>& inputs) {
  auto orig = moc::parseModule(src);
  moc::Interpreter a(*orig), b(opt);
  for (const auto& in : inputs) {
    int64_t ra = a.run(fn, in);
    int64_t rb = b.run(fn, in);
    CHECK_EQ(ra, rb);
  }
  return {a.steps(), b.steps()};
}

// 统计函数中某种操作码出现的次数。
inline size_t countOp(const moc::Function& f, moc::Op op) {
  size_t n = 0;
  for (const auto& b : f.blocks())
    for (const auto& i : b->insts())
      if (i->op() == op) ++n;
  return n;
}
