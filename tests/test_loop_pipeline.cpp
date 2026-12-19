// 端到端测试：-O3 循环优化流水线（差分执行 + 优化效果）。
#include <fstream>
#include <sstream>

#include "opt_util.h"
#include "pipeline.h"

using namespace moc;

static std::string readExample() {
  std::ifstream in("examples/loops.ir");  // ctest 的工作目录是源码根目录
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

static std::unique_ptr<Module> runLevel(const std::string& src, int level) {
  auto m = parseModule(src);
  optimizeModule(*m, level, /*verifyEach=*/true);
  CHECK(verifyModule(*m).empty());
  return m;
}

static const std::vector<std::vector<int64_t>> kInputs = {{0}, {1}, {2}, {3}, {7}, {16}, {33}, {-4}};

TEST(o3_same_behavior_and_faster) {
  std::string src = readExample();
  CHECK(!src.empty());
  auto o2 = runLevel(src, 2);
  auto o3 = runLevel(src, 3);
  auto s2 = checkSameBehavior(src, *o2, "main", kInputs);
  auto s3 = checkSameBehavior(src, *o3, "main", kInputs);
  CHECK(s3.second < s2.second);
}

TEST(o3_folds_constant_loop) {
  const char* src = R"(
func @main() {
entry:
  br h
h:
  %i = phi [0, entry], [%i2, h]
  %s = phi [0, entry], [%s2, h]
  %s2 = add %s, %i
  %i2 = add %i, 1
  %c = lt %i2, 10
  condbr %c, h, x
x:
  ret %s2
}
)";
  auto m = runLevel(src, 3);
  const Function& f = *m->getFunction("main");
  CHECK_EQ(f.blocks().size(), size_t(1));
  CHECK_EQ(countOp(f, Op::Phi), size_t(0));
  Interpreter it(*m);
  CHECK_EQ(it.run("main", {}), int64_t(45));
}

TEST(o3_deletes_dead_counting_loop) {
  // 循环只计算出口值（常数次数 1000，太大不会展开）：indvars 给出闭式后 loop-deletion 删除循环
  const char* src = R"(
func @main() {
entry:
  br h
h:
  %i = phi [0, entry], [%i2, l]
  %j = phi [5, entry], [%j2, l]
  %c = lt %i, 1000
  condbr %c, l, x
l:
  %i2 = add %i, 1
  %j2 = add %j, 3
  br h
x:
  %r = add %i, %j
  ret %r
}
)";
  auto m = runLevel(src, 3);
  checkSameBehavior(src, *m, "main", {{}});
  const Function& f = *m->getFunction("main");
  CHECK_EQ(f.blocks().size(), size_t(1));
  Interpreter it(*m);
  CHECK_EQ(it.run("main", {}), int64_t(4005));
}

TEST(o3_whole_example_values) {
  auto m = runLevel(readExample(), 3);
  // 保证 -O3 能输出可解析、可执行的 IR
  std::ostringstream os;
  printModule(os, *m);
  auto again = parseModule(os.str());
  CHECK(verifyModule(*again).empty());
}

TEST_MAIN()