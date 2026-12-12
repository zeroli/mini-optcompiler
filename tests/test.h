// 极简单元测试框架：TEST 注册用例，CHECK/CHECK_EQ 断言，失败不中断当前用例。
#pragma once
#include <exception>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace moctest {

struct Case {
  const char* name;
  std::function<void()> fn;
};

inline std::vector<Case>& registry() {
  static std::vector<Case> r;
  return r;
}

inline int& failures() {
  static int f = 0;
  return f;
}

struct Registrar {
  Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

inline int runAll() {
  int failed = 0;
  for (auto& c : registry()) {
    int before = failures();
    try {
      c.fn();
    } catch (const std::exception& e) {
      std::cout << "  unexpected exception: " << e.what() << "\n";
      failures()++;
    }
    bool ok = failures() == before;
    std::cout << (ok ? "[PASS] " : "[FAIL] ") << c.name << "\n";
    if (!ok) failed++;
  }
  std::cout << registry().size() - failed << "/" << registry().size() << " passed\n";
  return failed == 0 ? 0 : 1;
}

}  // namespace moctest

#define TEST(name)                                              \
  static void name();                                           \
  static moctest::Registrar name##_registrar(#name, name);      \
  static void name()

#define CHECK(cond)                                                                   \
  do {                                                                                \
    if (!(cond)) {                                                                    \
      std::cout << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond "\n";      \
      moctest::failures()++;                                                          \
    }                                                                                 \
  } while (0)

#define CHECK_EQ(a, b)                                                                \
  do {                                                                                \
    auto _va = (a);                                                                   \
    auto _vb = (b);                                                                   \
    if (!(_va == _vb)) {                                                              \
      std::cout << __FILE__ << ":" << __LINE__ << ": CHECK_EQ failed: " #a " == " #b  \
                << "\n    lhs: " << _va << "\n    rhs: " << _vb << "\n";              \
      moctest::failures()++;                                                          \
    }                                                                                 \
  } while (0)

#define CHECK_THROWS(expr)                                                            \
  do {                                                                                \
    bool _thrown = false;                                                             \
    try {                                                                             \
      (void)(expr);                                                                   \
    } catch (...) {                                                                   \
      _thrown = true;                                                                 \
    }                                                                                 \
    if (!_thrown) {                                                                   \
      std::cout << __FILE__ << ":" << __LINE__ << ": expected exception: " #expr "\n"; \
      moctest::failures()++;                                                          \
    }                                                                                 \
  } while (0)

#define TEST_MAIN() \
  int main() { return moctest::runAll(); }
