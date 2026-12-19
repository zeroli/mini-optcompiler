#include "loop_utils.h"
#include "opt_util.h"

using namespace moc;

static PassFactory rotate = [] { return createLoopRotatePass(); };
static PassFactory unroll = [] { return createLoopUnrollPass(); };

static size_t numLoops(Function& f) {
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  return li.loops().size();
}

// 4 次迭代、带条件分支的循环（while 形式，需要先旋转）。
static const char* kSmall = R"(
func @f(%a) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, latch]
  %s = phi [%a, entry], [%s3, latch]
  %c = lt %i, 4
  condbr %c, body, exit
body:
  %odd = rem %i, 2
  condbr %odd, A, latch
A:
  %s1 = mul %s, 3
  br latch
latch:
  %s3 = phi [%s, body], [%s1, A]
  %s4 = add %s3, %i
  %i1 = add %i, 1
  br h
exit:
  ret %s
}
)";

TEST(full_unroll_removes_loop) {
  auto m = optimize(kSmall, {rotate, unroll, createSCCPPass, createSimplifyCFGPass, createDCEPass});
  Function& f = *m->getFunction("f");
  CHECK_EQ(numLoops(f), size_t(0));
  // 展开后 i 都是常数，rem 被 SCCP 折叠，奇偶分支也被消除
  CHECK_EQ(countOp(f, Op::Rem), size_t(0));
  CHECK_EQ(countOp(f, Op::CondBr), size_t(0));
  auto r = checkSameBehavior(kSmall, *m, "f", {{0}, {1}, {-7}});
  CHECK(r.second * 3 < r.first);
}

// 100 次迭代：太大不能完全展开，按 4 部分展开。
static const char* kBig = R"(
func @f(%a, %b) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, h]
  %s = phi [0, entry], [%s2, h]
  %x = mul %i, %a
  %y = xor %x, %b
  %s1 = add %s, %y
  %s2 = sub %s1, %i
  %i1 = add %i, 1
  %c = ne %i1, 100
  condbr %c, h, exit
exit:
  ret %s2
}
)";

TEST(partial_unroll_by_four) {
  auto m = optimize(kBig, {unroll, createSimplifyCFGPass});
  Function& f = *m->getFunction("f");
  CHECK_EQ(numLoops(f), size_t(1));
  // 循环 10 条指令：100 % 8 != 0；100 % 4 == 0 且 4*10 <= 80 → 展开因子 U = 4
  CHECK_EQ(countOp(f, Op::Mul), size_t(4));
  auto r = checkSameBehavior(kBig, *m, "f", {{1, 0}, {3, 5}, {-2, 99}});
  CHECK(r.second < r.first);
}

TEST(unknown_trip_count_not_unrolled) {
  const char* src = R"(
func @f(%n) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, h]
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  ret %i1
}
)";
  auto m = optimize(src, {unroll});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Add), size_t(1));
}

TEST(unrolls_inner_loop_of_nest) {
  const char* src = R"(
func @f(%n) {
entry:
  br oh
oh:
  %i = phi [0, entry], [%i1, ol]
  %s = phi [0, entry], [%s1.lcssa, ol]
  br ih
ih:
  %j = phi [0, oh], [%j1, ih]
  %s0 = phi [%s, oh], [%s1, ih]
  %t = mul %i, %j
  %s1 = add %s0, %t
  %j1 = add %j, 1
  %d = lt %j1, 3
  condbr %d, ih, ol
ol:
  %s1.lcssa = phi [%s1, ih]
  %i1 = add %i, 1
  %e = lt %i1, %n
  condbr %e, oh, exit
exit:
  ret %s1.lcssa
}
)";
  auto m = optimize(src, {unroll, createSCCPPass, createSimplifyCFGPass, createDCEPass});
  Function& f = *m->getFunction("f");
  CHECK_EQ(numLoops(f), size_t(1));  // 内层（3 次）完全展开，外层次数未知保留
  checkSameBehavior(src, *m, "f", {{1}, {4}, {10}});
}

TEST_MAIN()
