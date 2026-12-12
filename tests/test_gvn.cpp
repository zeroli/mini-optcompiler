#include "opt_util.h"

using namespace moc;

TEST(local_cse) {
  const char* src = R"(
func @f(%a, %b) {
entry:
  %x = add %a, %b
  %y = add %a, %b
  %z = mul %x, %y
  ret %z
}
)";
  auto m = optimize(src, {createGVNPass});
  CHECK_EQ(toString(*m), std::string("func @f(%a, %b) {\nentry:\n  %x = add %a, %b\n  %z = mul %x, %x\n  ret %z\n}\n"));
}

TEST(commutative_and_swapped_compares) {
  const char* src = R"(
func @f(%a, %b) {
entry:
  %x = add %a, %b
  %y = add %b, %a
  %c1 = lt %a, %b
  %c2 = gt %b, %a
  %s = sub %a, %b
  %t = sub %b, %a
  %r1 = add %x, %y
  %r2 = add %c1, %c2
  %r3 = add %s, %t
  %r4 = add %r1, %r2
  %r5 = add %r4, %r3
  ret %r5
}
)";
  auto m = optimize(src, {createGVNPass});
  Function* f = m->getFunction("f");
  CHECK_EQ(countOp(*f, Op::Lt), size_t(1));
  CHECK_EQ(countOp(*f, Op::Gt), size_t(0));
  CHECK_EQ(countOp(*f, Op::Sub), size_t(2));  // 减法不满足交换律
  checkSameBehavior(src, *m, "f", {{1, 2}, {5, -3}, {4, 4}});
}

TEST(dominating_expression_reused) {
  const char* src = R"(
func @f(%a, %b, %c) {
entry:
  %x = mul %a, %b
  condbr %c, T, F
T:
  %y = mul %a, %b
  br J
F:
  br J
J:
  %p = phi [%y, T], [0, F]
  %z = mul %a, %b
  %r = add %p, %z
  ret %r
}
)";
  auto m = optimize(src, {createGVNPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Mul), size_t(1));
  checkSameBehavior(src, *m, "f", {{3, 4, 0}, {3, 4, 1}});
}

TEST(sibling_branches_not_merged) {
  // T 和 F 互不支配，各自的 mul 不能互相替换（作用域在离开 T 时撤销）。
  const char* src = R"(
func @f(%a, %b, %c) {
entry:
  condbr %c, T, F
T:
  %x = mul %a, %b
  ret %x
F:
  %y = mul %a, %b
  ret %y
}
)";
  auto m = optimize(src, {createGVNPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Mul), size_t(2));
}

TEST(redundant_phis_merged) {
  const char* src = R"(
func @f(%c, %a, %b) {
entry:
  condbr %c, T, J
T:
  br J
J:
  %p = phi [%a, entry], [%b, T]
  %q = phi [%b, T], [%a, entry]
  %r = sub %p, %q
  ret %r
}
)";
  auto m = optimize(src, {createGVNPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Phi), size_t(1));
}

TEST(memory_ops_not_numbered) {
  const char* src = R"(
func @f() {
entry:
  %p = alloca
  store %p, 1
  %x = load %p
  store %p, 2
  %y = load %p
  %r = add %x, %y
  ret %r
}
)";
  auto m = optimize(src, {createGVNPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Load), size_t(2));
  checkSameBehavior(src, *m, "f", {{}});
}

TEST_MAIN()
