// 端到端测试：完整 -O1/-O2 流水线的正确性（差分执行）与优化效果。
#include <fstream>
#include <sstream>

#include "opt_util.h"
#include "pipeline.h"

using namespace moc;

static const char* kLoop = R"(
func @main(%n, %k) {
entry:
  %i = alloca
  %s = alloca
  store %i, 0
  store %s, 0
  br cond
cond:
  %iv = load %i
  %c = lt %iv, %n
  condbr %c, body, exit
body:
  %a = call @scale(%k)
  %b = mul %iv, 4
  %d = call @scale(%k)
  %t1 = add %a, %b
  %t2 = add %t1, %d
  %sv = load %s
  %s2 = add %sv, %t2
  store %s, %s2
  %dbg = eq 0, 1
  condbr %dbg, debug, latch
debug:
  %junk = mul %s2, 1000
  store %s, %junk
  br latch
latch:
  %iv2 = load %i
  %i2 = add %iv2, 1
  store %i, %i2
  br cond
exit:
  %r = load %s
  ret %r
}

func @scale(%x) {
entry:
  %y = mul %x, 3
  %z = add %y, 0
  ret %z
}
)";

static const char* kFold = R"(
func @main() {
entry:
  %a = call @poly(2)
  %b = call @pick(1, %a, 100)
  ret %b
}
func @poly(%x) {
entry:
  %x2 = mul %x, %x
  %t = mul %x2, 3
  %u = add %t, %x
  %v = sub %u, 5
  ret %v
}
func @pick(%c, %a, %b) {
entry:
  condbr %c, A, B
A:
  ret %a
B:
  ret %b
}
)";

static std::unique_ptr<Module> runLevel(const char* src, int level) {
  auto m = parseModule(src);
  optimizeModule(*m, level, /*verifyEach=*/true);
  CHECK(verifyModule(*m).empty());
  return m;
}

TEST(pass_by_name) {
  for (auto& n : availablePasses()) CHECK(createPassByName(n) != nullptr);
  CHECK(createPassByName("nope") == nullptr);
}

TEST(o0_keeps_program) {
  auto m = runLevel(kLoop, 0);
  CHECK_EQ(countOp(*m->getFunction("main"), Op::Call), size_t(2));
  CHECK_EQ(countOp(*m->getFunction("main"), Op::Alloca), size_t(2));
}

TEST(o1_promotes_memory) {
  auto m = runLevel(kLoop, 1);
  const Function& f = *m->getFunction("main");
  CHECK_EQ(countOp(f, Op::Alloca), size_t(0));
  CHECK_EQ(countOp(f, Op::Load), size_t(0));
  checkSameBehavior(kLoop, *m, "main", {{0, 1}, {5, 2}, {10, -3}});
}

TEST(o2_loop_end_to_end) {
  auto o1 = runLevel(kLoop, 1);
  auto o2 = runLevel(kLoop, 2);
  const Function& f = *o2->getFunction("main");
  CHECK_EQ(countOp(f, Op::Call), size_t(0));   // 已内联
  CHECK_EQ(countOp(f, Op::Alloca), size_t(0)); // 已提升
  std::vector<std::vector<int64_t>> in = {{0, 1}, {1, 7}, {20, 3}, {100, -5}};
  auto s0 = checkSameBehavior(kLoop, *o2, "main", in);
  auto s1 = checkSameBehavior(kLoop, *o1, "main", in);
  CHECK(s0.second < s0.first);
  CHECK(s0.second < s1.second);  // -O2 优于 -O1
}

TEST(o2_folds_whole_program) {
  auto m = runLevel(kFold, 2);
  const Function& f = *m->getFunction("main");
  CHECK_EQ(f.blocks().size(), size_t(1));
  CHECK_EQ(f.blocks().front()->insts().size(), size_t(1));  // 只剩 ret 9
  Interpreter it(*m);
  CHECK_EQ(it.run("main", {}), int64_t(9));
}

TEST_MAIN()
