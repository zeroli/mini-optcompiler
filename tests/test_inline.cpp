#include "opt_util.h"

using namespace moc;

static std::unique_ptr<FunctionPass> inlineDefault() { return createInlinerPass(); }
static std::unique_ptr<FunctionPass> inlineTiny() { return createInlinerPass(1); }

static const char* kSimple = R"(
func @main(%x) {
entry:
  %a = call @sq(%x)
  %b = call @sq(3)
  %r = add %a, %b
  ret %r
}
func @sq(%v) {
entry:
  %m = mul %v, %v
  ret %m
}
)";

TEST(inline_simple_and_fold) {
  auto m = optimize(kSimple, {inlineDefault});
  CHECK_EQ(countOp(*m->getFunction("main"), Op::Call), size_t(0));
  checkSameBehavior(kSimple, *m, "main", {{0}, {4}, {-5}});
  // 内联后常量 3 传入，后续优化可以把 sq(3) 折成 9
  auto m2 = optimize(kSimple, {inlineDefault, createSimplifyCFGPass, createConstFoldPass, createDCEPass});
  std::string expect =
      "func @main(%x) {\nentry:\n  %m = mul %x, %x\n  %r = add %m, 9\n  ret %r\n}\n";
  CHECK_EQ(toString(*m2->getFunction("main")), expect);
}

TEST(inline_multiple_returns_creates_phi) {
  const char* src = R"(
func @main(%a, %b) {
entry:
  %r = call @max(%a, %b)
  %s = add %r, 1
  ret %s
}
func @max(%x, %y) {
entry:
  %c = gt %x, %y
  condbr %c, L, R
L:
  ret %x
R:
  ret %y
}
)";
  auto m = optimize(src, {inlineDefault});
  Function* f = m->getFunction("main");
  CHECK_EQ(countOp(*f, Op::Call), size_t(0));
  CHECK_EQ(countOp(*f, Op::Phi), size_t(1));
  checkSameBehavior(src, *m, "main", {{1, 2}, {5, -1}, {3, 3}});
}

TEST(call_inside_loop_with_phi_successor) {
  // 调用所在块的后继有 phi 引用该块：切分后入边要改为来自 split 块。
  const char* src = R"(
func @main(%n) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, body]
  %s = phi [0, entry], [%s1, body]
  %c = lt %i, %n
  condbr %c, body, exit
body:
  %t = call @inc(%i)
  %s1 = add %s, %t
  %i1 = add %i, 1
  br h
exit:
  ret %s
}
func @inc(%v) {
entry:
  %r = add %v, 1
  ret %r
}
)";
  auto m = optimize(src, {inlineDefault});
  CHECK_EQ(countOp(*m->getFunction("main"), Op::Call), size_t(0));
  checkSameBehavior(src, *m, "main", {{0}, {10}});
}

TEST(recursive_and_large_not_inlined) {
  const char* src = R"(
func @main(%n) {
entry:
  %r = call @fact(%n)
  %s = call @sq(%r)
  ret %s
}
func @fact(%n) {
entry:
  %c = le %n, 1
  condbr %c, B, R
B:
  ret 1
R:
  %m = sub %n, 1
  %f = call @fact(%m)
  %r = mul %n, %f
  ret %r
}
func @sq(%v) {
entry:
  %m = mul %v, %v
  ret %m
}
)";
  auto m = optimize(src, {inlineDefault});
  CHECK_EQ(countOp(*m->getFunction("main"), Op::Call), size_t(1));  // fact 递归不内联
  auto m2 = optimize(src, {inlineTiny});
  CHECK_EQ(countOp(*m2->getFunction("main"), Op::Call), size_t(2));  // 超过阈值
  checkSameBehavior(src, *m, "main", {{1}, {5}});
}

TEST(nested_inlining_over_iterations) {
  const char* src = R"(
func @a(%x) {
entry:
  %r = call @b(%x)
  ret %r
}
func @b(%x) {
entry:
  %r = call @c(%x)
  %s = add %r, 1
  ret %s
}
func @c(%x) {
entry:
  %r = mul %x, 2
  ret %r
}
)";
  auto m = parseModule(src);
  PassManager pm;
  pm.setVerifyEach(true);
  pm.add(createInlinerPass());
  pm.runToFixpoint(*m);
  CHECK_EQ(countOp(*m->getFunction("a"), Op::Call), size_t(0));
  checkSameBehavior(src, *m, "a", {{7}});
}

TEST_MAIN()
