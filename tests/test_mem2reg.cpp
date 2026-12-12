#include "opt_util.h"

using namespace moc;

// 前端风格的代码：所有局部变量都放在 alloca 里。
static const char* kSum = R"(
func @sum(%n) {
entry:
  %i = alloca
  %acc = alloca
  store %i, 0
  store %acc, 0
  br cond
cond:
  %iv = load %i
  %c = lt %iv, %n
  condbr %c, body, exit
body:
  %a = load %acc
  %i2 = load %i
  %a2 = add %a, %i2
  store %acc, %a2
  %i3 = add %i2, 1
  store %i, %i3
  br cond
exit:
  %r = load %acc
  ret %r
}
)";

TEST(promotes_loop_variables) {
  auto m = optimize(kSum, {createMem2RegPass});
  Function* f = m->getFunction("sum");
  CHECK_EQ(countOp(*f, Op::Alloca), size_t(0));
  CHECK_EQ(countOp(*f, Op::Load), size_t(0));
  CHECK_EQ(countOp(*f, Op::Store), size_t(0));
  CHECK_EQ(f->findBlock("cond")->phis().size(), size_t(2));  // i 与 acc 各一个
  auto steps = checkSameBehavior(kSum, *m, "sum", {{0}, {1}, {10}, {-5}});
  CHECK(steps.second < steps.first);
}

TEST(diamond_gets_phi_at_join) {
  const char* src = R"(
func @abs(%x) {
entry:
  %r = alloca
  %neg = lt %x, 0
  condbr %neg, N, P
N:
  %y = sub 0, %x
  store %r, %y
  br J
P:
  store %r, %x
  br J
J:
  %v = load %r
  ret %v
}
)";
  auto m = optimize(src, {createMem2RegPass});
  std::string expect =
      "func @abs(%x) {\n"
      "entry:\n"
      "  %neg = lt %x, 0\n"
      "  condbr %neg, N, P\n"
      "N:\n"
      "  %y = sub 0, %x\n"
      "  br J\n"
      "P:\n"
      "  br J\n"
      "J:\n"
      "  %r = phi [%y, N], [%x, P]\n"
      "  ret %r\n"
      "}\n";
  CHECK_EQ(toString(*m), expect);
  checkSameBehavior(src, *m, "abs", {{5}, {-5}, {0}});
}

TEST(no_phi_needed_when_single_def) {
  const char* src = R"(
func @f(%x) {
entry:
  %p = alloca
  store %p, %x
  condbr %x, A, B
A:
  br J
B:
  br J
J:
  %v = load %p
  ret %v
}
)";
  auto m = optimize(src, {createMem2RegPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Phi), size_t(0));
}

TEST(load_before_store_becomes_undef) {
  const char* src = "func @f() { entry: %p = alloca %v = load %p ret %v }";
  auto m = optimize(src, {createMem2RegPass});
  CHECK_EQ(toString(*m), std::string("func @f() {\nentry:\n  ret undef\n}\n"));
}

TEST(escaped_alloca_not_promoted) {
  const char* src = R"(
func @f() {
entry:
  %p = alloca
  %q = alloca
  store %p, 1
  store %q, %p
  %v = load %p
  ret %v
}
)";
  auto m = optimize(src, {createMem2RegPass});
  Function* f = m->getFunction("f");
  // %p 的地址被存进 %q，逃逸了，不能提升；%q 可以提升。
  CHECK_EQ(countOp(*f, Op::Alloca), size_t(1));
  checkSameBehavior(src, *m, "f", {{}});
}

TEST(nested_loops) {
  const char* src = R"(
func @f(%n) {
entry:
  %i = alloca
  %j = alloca
  %s = alloca
  store %i, 0
  store %s, 0
  br oc
oc:
  %iv = load %i
  %c1 = lt %iv, %n
  condbr %c1, ob, exit
ob:
  store %j, 0
  br ic
ic:
  %jv = load %j
  %c2 = lt %jv, %iv
  condbr %c2, ib, olatch
ib:
  %sv = load %s
  %jv2 = load %j
  %t = mul %iv, %jv2
  %s2 = add %sv, %t
  store %s, %s2
  %j2 = add %jv2, 1
  store %j, %j2
  br ic
olatch:
  %i2 = add %iv, 1
  store %i, %i2
  br oc
exit:
  %r = load %s
  ret %r
}
)";
  auto m = optimize(src, {createMem2RegPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Alloca), size_t(0));
  checkSameBehavior(src, *m, "f", {{0}, {1}, {5}, {12}});
}

TEST_MAIN()
