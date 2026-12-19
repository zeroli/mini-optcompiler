#include "opt_util.h"

using namespace moc;

// a[i] 风格的地址计算：t = i*12 + b，以及嵌套在内层循环中的外层 IV 乘法。
static const char* kMul = R"(
func @f(%n, %b) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, h]
  %s = phi [0, entry], [%s1, h]
  %m = mul %i, 12
  %t = add %m, %b
  %u = shl %i, 3
  %s1 = add %s, %t
  %s2 = add %s1, %u
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  %r = add %s1, 0
  ret %r
}
)";

TEST(replaces_multiplications_with_ivs) {
  auto m = optimize(kMul, {createLoopStrengthReducePass, createDCEPass});
  Function& f = *m->getFunction("f");
  CHECK_EQ(countOp(f, Op::Mul), size_t(0));
  CHECK_EQ(countOp(f, Op::Shl), size_t(0));
  // 原有 2 个 phi，新增 1 个（mul 的）；shl 的结果没人用，被 DCE 删掉后它的 IV 也随之删除
  CHECK(f.findBlock("h")->phis().size() >= 3);
  checkSameBehavior(kMul, *m, "f", {{1, 0}, {5, 7}, {40, -3}});
}

TEST(non_affine_mul_kept) {
  const char* src = R"(
func @f(%n) {
entry:
  br h
h:
  %i = phi [1, entry], [%i1, h]
  %q = mul %i, %i
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  ret %q
}
)";
  auto m = optimize(src, {createLoopStrengthReducePass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Mul), size_t(1));
  checkSameBehavior(src, *m, "f", {{2}, {9}});
}

TEST(outer_iv_in_inner_loop) {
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
  %k = mul %i, 100
  %x = add %k, %j
  %s1 = add %s0, %x
  %j1 = add %j, 1
  %d = lt %j1, %n
  condbr %d, ih, ol
ol:
  %s1.lcssa = phi [%s1, ih]
  %i1 = add %i, 1
  %e = lt %i1, %n
  condbr %e, oh, exit
exit:
  %r = phi [%s1.lcssa, ol]
  ret %r
}
)";
  auto m = optimize(src, {createLoopStrengthReducePass, createDCEPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Mul), size_t(0));
  checkSameBehavior(src, *m, "f", {{1}, {3}, {7}});
}

TEST_MAIN()
