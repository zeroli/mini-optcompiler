// optc：命令行优化驱动，类似 LLVM 的 opt。
//
// 用法：optc [选项] <输入.ir>
//   -O0 / -O1 / -O2           优化级别（默认 -O2）
//   -passes=a,b,c             指定 pass 序列（覆盖 -O）
//   -print-after-all          每个 pass 后把 IR 打印到 stderr
//   -verify                   每个 pass 后校验 IR
//   -run <函数> [参数...]     优化前后各解释执行一次，打印结果与执行步数
#include <cctype>
#include <fstream>
#include <iostream>
#include <sstream>

#include "interpreter.h"
#include "parser.h"
#include "pipeline.h"

using namespace moc;

static int usage() {
  std::cerr << "usage: optc [-O0|-O1|-O2] [-passes=a,b,c] [-print-after-all] [-verify] "
               "[-run fn args...] input.ir\n  passes:";
  for (auto& p : availablePasses()) std::cerr << " " << p;
  std::cerr << "\n";
  return 2;
}

static bool isNumber(const char* s) {
  if (*s == '-') ++s;
  return std::isdigit(static_cast<unsigned char>(*s)) != 0;
}

int main(int argc, char** argv) {
  int level = 2;
  std::string passes, input, runFn;
  std::vector<int64_t> runArgs;
  bool printAll = false, verify = false;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "-O0" || a == "-O1" || a == "-O2") {
      level = a[2] - '0';
    } else if (a.rfind("-passes=", 0) == 0) {
      passes = a.substr(8);
    } else if (a == "-print-after-all") {
      printAll = true;
    } else if (a == "-verify") {
      verify = true;
    } else if (a == "-run" && i + 1 < argc) {
      runFn = argv[++i];
      while (i + 1 < argc && isNumber(argv[i + 1])) runArgs.push_back(std::stoll(argv[++i]));
    } else if (!a.empty() && a[0] != '-' && input.empty()) {
      input = a;
    } else {
      return usage();
    }
  }
  if (input.empty()) return usage();

  std::ifstream in(input);
  if (!in) {
    std::cerr << "cannot open " << input << "\n";
    return 1;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string src = ss.str();

  try {
    auto m = parseModule(src);
    auto errs = verifyModule(*m);
    if (!errs.empty()) {
      std::cerr << "invalid input IR: " << errs.front() << "\n";
      return 1;
    }
    int64_t before = 0;
    uint64_t stepsBefore = 0;
    if (!runFn.empty()) {
      auto orig = parseModule(src);
      Interpreter it(*orig);
      before = it.run(runFn, runArgs);
      stepsBefore = it.steps();
    }

    PassManager pm;
    pm.setVerifyEach(verify);
    if (printAll) pm.setPrintAfterEach(&std::cerr);
    if (!passes.empty()) {
      std::stringstream ps(passes);
      std::string n;
      while (std::getline(ps, n, ',')) {
        auto p = createPassByName(n);
        if (!p) {
          std::cerr << "unknown pass: " << n << "\n";
          return usage();
        }
        pm.add(std::move(p));
      }
      pm.run(*m);
    } else {
      buildPipeline(pm, level);
      if (level >= 2)
        pm.runToFixpoint(*m, 8);
      else
        pm.run(*m);
    }

    printModule(std::cout, *m);
    if (!runFn.empty()) {
      Interpreter it(*m);
      int64_t after = it.run(runFn, runArgs);
      std::cout << "; result: " << before << " -> " << after << (before == after ? "" : "  MISMATCH!") << "\n";
      std::cout << "; steps:  " << stepsBefore << " -> " << it.steps() << "\n";
      if (before != after) return 1;
    }
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}