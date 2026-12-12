#include "opt_util.h"

using namespace moc;

// 经典例子：x 初值为 1，只有在 x != 1 时才会被改成 2。
// 悲观的分析（先假设 x 不是常量）无法得出结论；SCCP 乐观地假设 x == 1，
// 于是 then 分支不可达，假设自洽，x 确实恒为 1。
static const char* kOptimistic = R"(
func @f(%n) {
entry:
  br head
head:
  %x = phi [1, entry], [%x3, latch]
  %i = phi [0, entry], [%i1, latch]
  %c = lt %i, %n
  condbr %c, body, exit
body:
  %ne = ne %x, 1
  condbr %ne, then, latch
then:
  br latch
latch:
  %x3 = phi [%x, body], [2, then]
  %i1 = add %i, 1
  br head
exit:
  ret %x
}
)";

TEST(optimistic_loop_constant) {
  auto m = optimize(kOptimistic, {createSCCPPass});
  Function* f = m->getFunction("f");
  CHECK(f->findBlock("then") == nullptr);
  Instruction* ret = f->findBlock("exit")->terminator();
  CHECK(ret->operand(0) == m->getConst(1));
  checkSameBehavior(kOptimistic, *m, "f", {{0}, {5}});
}

TEST(constfold_alone_cannot_do_it) {
  auto m = optimize(kOptimistic, {createConstFoldPass, createDCEPass});
  CHECK(m->getFunction("f")->findBlock("then") != nullptr);
}

TEST(branch_on_constant_removes_dead_arm) {
  const char* src = R"(
func @f(%a) {
entry:
  %k = mul 3, 4
  %c = gt %k, 10
  condbr %c, T, F
T:
  %t = add %a, %k
  br J
F:
  %e = sub %a, %k
  br J
J:
  %p = phi [%t, T], [%e, F]
  ret %p
}
)";
  auto m = optimize(src, {createSCCPPass});
  Function* f = m->getFunction("f");
  CHECK(f->findBlock("F") == nullptr);
  CHECK_EQ(countOp(*f, Op::CondBr), size_t(0));
  CHECK_EQ(f->findBlock("J")->phis()[0]->numOperands(), size_t(1));
  checkSameBehavior(src, *m, "f", {{0}, {7}});
}

TEST(non_constant_values_untouched) {
  const char* src = R"(
func @f(%a) {
entry:
  %x = add %a, 1
  %c = lt %x, 10
  condbr %c, T, F
T:
  ret %x
F:
  ret 0
}
)";
  auto m = optimize(src, {createSCCPPass});
  CHECK_EQ(toString(*m), toString(*parseModule(src)));
}

TEST(phi_merging_different_constants_is_bottom) {
  const char* src = R"(
func @f(%a) {
entry:
  condbr %a, T, F
T:
  br J
F:
  br J
J:
  %p = phi [1, T], [2, F]
  %q = add %p, 1
  ret %q
}
)";
  auto m = optimize(src, {createSCCPPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Add), size_t(1));
  checkSameBehavior(src, *m, "f", {{0}, {1}});
}

TEST(division_by_zero_constant_is_not_folded) {
  const char* src = "func @f() { entry: %a = div 7, 0 ret %a }";
  auto m = optimize(src, {createSCCPPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Div), size_t(1));
}

TEST_MAIN()
