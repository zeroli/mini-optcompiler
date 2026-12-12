#include "opt_util.h"

using namespace moc;

TEST(fold_chain) {
  const char* src = R"(
func @f() {
entry:
  %a = add 2, 3
  %b = mul %a, 4
  %c = sub %b, 1
  %d = lt %c, 100
  ret %d
}
)";
  auto m = optimize(src, {createConstFoldPass});
  CHECK_EQ(toString(*m), std::string("func @f() {\nentry:\n  ret 1\n}\n"));
}

TEST(division_by_zero_not_folded) {
  auto m = optimize("func @f() { entry: %a = div 1, 0 ret %a }", {createConstFoldPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Div), size_t(1));
}

TEST(trivial_phi_removed) {
  const char* src = R"(
func @f(%x) {
entry:
  condbr %x, A, B
A:
  br J
B:
  br J
J:
  %p = phi [%x, A], [%x, B]
  ret %p
}
)";
  auto m = optimize(src, {createConstFoldPass});
  CHECK_EQ(countOp(*m->getFunction("f"), Op::Phi), size_t(0));
  checkSameBehavior(src, *m, "f", {{0}, {3}});
}

TEST(dce_removes_unused_and_keeps_side_effects) {
  const char* src = R"(
func @f(%x) {
entry:
  %p = alloca
  %dead1 = mul %x, %x
  %dead2 = add %dead1, 1
  store %p, %x
  %v = load %p
  %unused = load %p
  ret %v
}
)";
  auto m = optimize(src, {createDCEPass});
  std::string expect =
      "func @f(%x) {\nentry:\n  %p = alloca\n  store %p, %x\n  %v = load %p\n  ret %v\n}\n";
  CHECK_EQ(toString(*m), expect);
}

TEST(dce_removes_dead_phi_cycle) {
  // %d 在循环中递增但从未被使用：phi 与 add 互相引用，
  // 简单的"无 users 即删除"无法处理，标记-清除可以。
  const char* src = R"(
func @f(%n) {
entry:
  br loop
loop:
  %i = phi [0, entry], [%i1, loop]
  %d = phi [0, entry], [%d1, loop]
  %d1 = add %d, 7
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, loop, exit
exit:
  ret %i1
}
)";
  auto m = optimize(src, {createDCEPass});
  Function* f = m->getFunction("f");
  CHECK_EQ(countOp(*f, Op::Phi), size_t(1));
  CHECK_EQ(countOp(*f, Op::Add), size_t(1));
  checkSameBehavior(src, *m, "f", {{1}, {10}});
}

TEST(mem2reg_then_fold_then_dce) {
  const char* src = R"(
func @f() {
entry:
  %x = alloca
  %y = alloca
  store %x, 6
  store %y, 7
  %a = load %x
  %b = load %y
  %c = mul %a, %b
  %unused = add %c, %c
  ret %c
}
)";
  auto m = optimize(src, {createMem2RegPass, createConstFoldPass, createDCEPass});
  CHECK_EQ(toString(*m), std::string("func @f() {\nentry:\n  ret 42\n}\n"));
}

TEST_MAIN()
