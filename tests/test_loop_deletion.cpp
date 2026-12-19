#include "loop_utils.h"
#include "opt_util.h"

using namespace moc;

static PassFactory rotate = [] { return createLoopRotatePass(); };

static size_t numLoops(Function& f) {
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  return li.loops().size();
}

static const char* kSum = R"(
func @f(%a) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, body]
  %s = phi [0, entry], [%s1, body]
  %j = phi [%a, entry], [%j1, body]
  %c = lt %i, 100
  condbr %c, body, exit
body:
  %s1 = add %s, 3
  %j1 = add %j, 2
  %i1 = add %i, 1
  br h
exit:
  %r = add %s, %j
  ret %r
}
)";

TEST(deletes_loop_after_indvars) {
  auto m = optimize(kSum, {rotate, createIndVarSimplifyPass, createLoopDeletionPass});
  Function& f = *m->getFunction("f");
  CHECK_EQ(numLoops(f), size_t(0));
  auto r = checkSameBehavior(kSum, *m, "f", {{0}, {9}});
  CHECK(r.second * 20 < r.first);
}

TEST(keeps_loop_with_side_effects) {
  const char* src = R"(
func @f(%p) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, h]
  store %p, %i
  %i1 = add %i, 1
  %c = lt %i1, 10
  condbr %c, h, exit
exit:
  ret 0
}
)";
  auto m = optimize(src, {createLoopDeletionPass});
  CHECK_EQ(numLoops(*m->getFunction("f")), size_t(1));
}

TEST(keeps_loop_whose_result_is_used) {
  const char* src = R"(
func @f() {
entry:
  br h
h:
  %i = phi [1, entry], [%i1, h]
  %p = phi [1, entry], [%p1, h]
  %p1 = mul %p, %i
  %i1 = add %i, 1
  %c = le %i1, 5
  condbr %c, h, exit
exit:
  ret %p1
}
)";
  auto m = optimize(src, {createIndVarSimplifyPass, createLoopDeletionPass});
  CHECK_EQ(numLoops(*m->getFunction("f")), size_t(1));
  checkSameBehavior(src, *m, "f", {{}});
}

TEST(keeps_possibly_infinite_loop) {
  // 结果不被使用，但 n 未知时无法证明终止（如 n <= 0 且步长为 0 的情形下删除会改变行为）
  const char* src = R"(
func @f(%n, %k) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, h]
  %i1 = add %i, %k
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  ret 7
}
)";
  auto m = optimize(src, {createLoopDeletionPass});
  CHECK_EQ(numLoops(*m->getFunction("f")), size_t(1));
}

TEST(deletes_nested_dead_loops) {
  const char* src = R"(
func @f() {
entry:
  br oh
oh:
  %i = phi [0, entry], [%i1, ol]
  br ih
ih:
  %j = phi [0, oh], [%j1, ih]
  %j1 = add %j, 1
  %d = lt %j1, 10
  condbr %d, ih, ol
ol:
  %i1 = add %i, 1
  %e = lt %i1, 10
  condbr %e, oh, exit
exit:
  ret 42
}
)";
  auto m = optimize(src, {createLoopDeletionPass});
  CHECK_EQ(numLoops(*m->getFunction("f")), size_t(0));
  auto r = checkSameBehavior(src, *m, "f", {{}});
  CHECK(r.second < 5);
}

TEST_MAIN()
