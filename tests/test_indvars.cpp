#include "opt_util.h"

using namespace moc;

static PassFactory rotate = [] { return createLoopRotatePass(); };

// for (i = 0; i < 100; ++i) { s += 3; j += 2 }  return s + j（j 从参数 a 开始）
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

TEST(replaces_exit_values_with_closed_form) {
  auto m = optimize(kSum, {rotate, createIndVarSimplifyPass, createDCEPass});
  Function& f = *m->getFunction("f");
  // 出口值不再来自循环：循环体中定义的值在循环外没有任何使用
  BasicBlock* body = f.findBlock("body");
  CHECK(body != nullptr);
  for (auto& i : body->insts())
    for (Instruction* u : i->users()) CHECK(u->parent() == body);
  checkSameBehavior(kSum, *m, "f", {{0}, {5}, {-100}});
}

TEST(keeps_non_affine_exit_values) {
  const char* src = R"(
func @f() {
entry:
  br h
h:
  %i = phi [1, entry], [%i1, h]
  %p = phi [1, entry], [%p1, h]
  %p1 = mul %p, %i
  %i1 = add %i, 1
  %c = le %i1, 10
  condbr %c, h, exit
exit:
  %r = add %p1, %i1
  ret %r
}
)";
  auto m = optimize(src, {createIndVarSimplifyPass});
  Function& f = *m->getFunction("f");
  // i1 被替换为常数 11；p1 = 10! 不是仿射的，保留 LCSSA phi
  CHECK_EQ(f.findBlock("exit")->phis().size(), size_t(1));
  Interpreter it(*m);
  CHECK_EQ(it.run("f", {}), int64_t(3628800 + 11));
}

TEST(symbolic_trip_count_unchanged) {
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
  auto m = optimize(src, {createIndVarSimplifyPass});
  CHECK_EQ(m->getFunction("f")->findBlock("exit")->phis().size(), size_t(1));
  checkSameBehavior(src, *m, "f", {{1}, {9}});
}

TEST_MAIN()
