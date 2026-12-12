#include "opt_util.h"

using namespace moc;

TEST(constant_branch_and_merge) {
  const char* src = R"(
func @f(%a) {
entry:
  condbr 1, T, F
T:
  %x = add %a, 1
  br J
F:
  %y = sub %a, 1
  br J
J:
  %p = phi [%x, T], [%y, F]
  ret %p
}
)";
  auto m = optimize(src, {createSimplifyCFGPass});
  CHECK_EQ(toString(*m), std::string("func @f(%a) {\nentry:\n  %x = add %a, 1\n  ret %x\n}\n"));
  checkSameBehavior(src, *m, "f", {{3}});
}

TEST(same_target_condbr) {
  const char* src = "func @f(%c) { entry: condbr %c, X, X X: ret 5 }";
  auto m = optimize(src, {createSimplifyCFGPass});
  CHECK_EQ(m->getFunction("f")->blocks().size(), size_t(1));
}

TEST(trampoline_removed_with_phi_rewrite) {
  const char* src = R"(
func @f(%c) {
entry:
  condbr %c, A, B
A:
  br J
B:
  br J
J:
  %p = phi [1, A], [2, B]
  ret %p
}
)";
  auto m = optimize(src, {createSimplifyCFGPass});
  Function* f = m->getFunction("f");
  // 删除 A 后 entry 成为 J 的前驱；B 再删就会冲突（entry 已是 J 的前驱），保留。
  CHECK_EQ(f->blocks().size(), size_t(3));
  checkSameBehavior(src, *m, "f", {{0}, {1}});
}

TEST(chain_of_blocks_merged) {
  const char* src = R"(
func @f(%a) {
entry:
  br B1
B1:
  %x = add %a, 1
  br B2
B2:
  %y = mul %x, 2
  br B3
B3:
  ret %y
}
)";
  auto m = optimize(src, {createSimplifyCFGPass});
  CHECK_EQ(m->getFunction("f")->blocks().size(), size_t(1));
  checkSameBehavior(src, *m, "f", {{4}});
}

TEST(loops_preserved) {
  const char* src = R"(
func @sum(%n) {
entry:
  br loop
loop:
  %i = phi [0, entry], [%i1, latch]
  %i1 = add %i, 1
  br latch
latch:
  %c = lt %i1, %n
  condbr %c, loop, exit
exit:
  ret %i1
}
)";
  auto m = optimize(src, {createSimplifyCFGPass});
  checkSameBehavior(src, *m, "sum", {{0}, {1}, {10}});
  CHECK_EQ(countOp(*m->getFunction("sum"), Op::Phi), size_t(1));
}

TEST_MAIN()
