#include "loop_utils.h"
#include "opt_util.h"

using namespace moc;

static PassFactory unswitch = [] { return createLoopUnswitchPass(); };

static size_t numLoops(Function& f) {
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  return li.loops().size();
}

// 循环内的分支条件 %flag 是函数参数，循环不变。
static const char* kFlag = R"(
func @f(%n, %flag) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, latch]
  %s = phi [0, entry], [%s3, latch]
  condbr %flag, A, B
A:
  %s1 = add %s, %i
  br latch
B:
  %s2 = sub %s, %i
  br latch
latch:
  %s3 = phi [%s1, A], [%s2, B]
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  ret %s3
}
)";

static size_t invariantBranchesInLoops(Function& f) {
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  size_t n = 0;
  for (Loop* l : li.loops())
    for (BasicBlock* b : l->blocks) {
      Instruction* t = b->terminator();
      if (t->op() == Op::CondBr && isLoopInvariant(t->operand(0), *l)) ++n;
    }
  return n;
}

TEST(unswitches_invariant_branch) {
  auto m = optimize(kFlag, {unswitch, createSimplifyCFGPass, createDCEPass});
  Function& f = *m->getFunction("f");
  CHECK_EQ(numLoops(f), size_t(2));
  CHECK_EQ(invariantBranchesInLoops(f), size_t(0));
  auto r = checkSameBehavior(kFlag, *m, "f", {{1, 0}, {1, 1}, {10, 0}, {10, 1}, {100, 1}, {100, 0}});
  CHECK(r.second < r.first);
}

TEST(two_invariant_conditions_make_four_versions) {
  const char* src = R"(
func @f(%n, %p, %q) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, l2]
  %s = phi [0, entry], [%s4, l2]
  condbr %p, A, B
A:
  %s1 = add %s, 1
  br l1
B:
  %s2 = add %s, 2
  br l1
l1:
  %t = phi [%s1, A], [%s2, B]
  condbr %q, C, l2
C:
  %s3 = mul %t, 3
  br l2
l2:
  %s4 = phi [%t, l1], [%s3, C]
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  ret %s4
}
)";
  auto m = optimize(src, {unswitch, createSimplifyCFGPass, createDCEPass});
  Function& f = *m->getFunction("f");
  CHECK_EQ(numLoops(f), size_t(4));
  CHECK_EQ(invariantBranchesInLoops(f), size_t(0));
  checkSameBehavior(src, *m, "f", {{5, 0, 0}, {5, 0, 1}, {5, 1, 0}, {5, 1, 1}});
}

TEST(variant_branch_not_unswitched) {
  const char* src = R"(
func @f(%n) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, latch]
  %s = phi [0, entry], [%s3, latch]
  %odd = rem %i, 2
  condbr %odd, A, latch
A:
  %s1 = add %s, %i
  br latch
latch:
  %s3 = phi [%s, h], [%s1, A]
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  ret %s3
}
)";
  auto m = optimize(src, {unswitch});
  CHECK_EQ(numLoops(*m->getFunction("f")), size_t(1));
}

TEST(size_limit_respected) {
  auto m = parseModule(kFlag);
  PassManager pm;
  pm.add(createLoopUnswitchPass(/*maxLoopSize=*/3));
  pm.run(*m);
  CHECK_EQ(numLoops(*m->getFunction("f")), size_t(1));
}

TEST_MAIN()
