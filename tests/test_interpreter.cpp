#include "interpreter.h"
#include "parser.h"
#include "test.h"

using namespace moc;

static int64_t runText(const char* text, const std::string& fn, std::vector<int64_t> args) {
  auto m = parseModule(text);
  Interpreter in(*m);
  return in.run(fn, args);
}

TEST(arith_and_branch) {
  const char* t = R"(
func @max(%a, %b) {
entry:
  %c = gt %a, %b
  condbr %c, L1, L2
L1:
  ret %a
L2:
  ret %b
}
)";
  CHECK_EQ(runText(t, "max", {3, 9}), int64_t(9));
  CHECK_EQ(runText(t, "max", {-3, -9}), int64_t(-3));
}

TEST(ssa_loop) {
  const char* t = R"(
func @sum(%n) {
entry:
  br loop
loop:
  %i = phi [0, entry], [%i.next, loop]
  %acc = phi [0, entry], [%acc.next, loop]
  %i.next = add %i, 1
  %acc.next = add %acc, %i.next
  %c = lt %i.next, %n
  condbr %c, loop, exit
exit:
  ret %acc.next
}
)";
  CHECK_EQ(runText(t, "sum", {10}), int64_t(55));
  CHECK_EQ(runText(t, "sum", {100}), int64_t(5050));
}

TEST(phis_are_evaluated_in_parallel) {
  // 每轮交换 a、b：如果 phi 顺序求值，结果会错。
  const char* t = R"(
func @swap(%n) {
entry:
  br loop
loop:
  %a = phi [1, entry], [%b, loop]
  %b = phi [2, entry], [%a, loop]
  %i = phi [0, entry], [%i1, loop]
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, loop, exit
exit:
  %r = mul %a, 10
  %r2 = add %r, %b
  ret %r2
}
)";
  CHECK_EQ(runText(t, "swap", {1}), int64_t(12));
  CHECK_EQ(runText(t, "swap", {2}), int64_t(21));
}

TEST(memory_and_calls) {
  const char* t = R"(
func @main(%x) {
entry:
  %p = alloca
  store %p, %x
  %v = load %p
  %r = call @fact(%v)
  ret %r
}
func @fact(%n) {
entry:
  %c = le %n, 1
  condbr %c, base, rec
base:
  ret 1
rec:
  %m = sub %n, 1
  %f = call @fact(%m)
  %r = mul %n, %f
  ret %r
}
)";
  CHECK_EQ(runText(t, "main", {5}), int64_t(120));
}

TEST(step_counting) {
  auto m = parseModule("func @f() {\nentry:\n  %a = add 1, 2\n  ret %a\n}\n");
  Interpreter in(*m);
  in.run("f", {});
  CHECK_EQ(in.steps(), uint64_t(2));
}

TEST(runtime_errors) {
  CHECK_THROWS(runText("func @f(%x) { entry: %a = div 1, %x ret %a }", "f", {0}));
  CHECK_THROWS(runText("func @f() { entry: %a = load 12345 ret %a }", "f", {}));
  auto loop = parseModule("func @f() { entry: br entry }");
  Interpreter limited(*loop, 1000);
  CHECK_THROWS(limited.run("f", {}));  // 死循环触发步数上限
  CHECK_THROWS(runText("func @f(%x) { entry: ret %x }", "f", {}));  // 参数个数不对
}

TEST_MAIN()
