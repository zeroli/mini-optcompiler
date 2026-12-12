#include "opt_util.h"

using namespace moc;

static std::string combineBody(const std::string& body) {
  std::string src = "func @f(%x, %y) {\nentry:\n" + body + "}\n";
  auto m = optimize(src, {createInstCombinePass, createDCEPass});
  std::vector<std::vector<int64_t>> inputs = {{0, 0}, {1, 2}, {-7, 3}, {100, -100}, {5, 5}};
  checkSameBehavior(src, *m, "f", inputs);
  return toString(*m);
}

static std::string expectBody(const std::string& body) {
  return "func @f(%x, %y) {\nentry:\n" + body + "}\n";
}

TEST(identities) {
  CHECK_EQ(combineBody("  %a = add %x, 0\n  %b = mul %a, 1\n  %c = or %b, 0\n  ret %c\n"),
           expectBody("  ret %x\n"));
  CHECK_EQ(combineBody("  %a = mul %x, 0\n  ret %a\n"), expectBody("  ret 0\n"));
  CHECK_EQ(combineBody("  %a = and %x, -1\n  ret %a\n"), expectBody("  ret %x\n"));
  CHECK_EQ(combineBody("  %a = rem %x, 1\n  ret %a\n"), expectBody("  ret 0\n"));
}

TEST(same_operands) {
  CHECK_EQ(combineBody("  %a = sub %x, %x\n  ret %a\n"), expectBody("  ret 0\n"));
  CHECK_EQ(combineBody("  %a = xor %y, %y\n  ret %a\n"), expectBody("  ret 0\n"));
  CHECK_EQ(combineBody("  %a = le %x, %x\n  ret %a\n"), expectBody("  ret 1\n"));
  CHECK_EQ(combineBody("  %a = add %x, %x\n  ret %a\n"), expectBody("  %a = shl %x, 1\n  ret %a\n"));
}

TEST(constant_moved_right) {
  CHECK_EQ(combineBody("  %a = add 5, %x\n  ret %a\n"), expectBody("  %a = add %x, 5\n  ret %a\n"));
}

TEST(strength_reduction) {
  CHECK_EQ(combineBody("  %a = mul %x, 8\n  ret %a\n"), expectBody("  %a = shl %x, 3\n  ret %a\n"));
  CHECK_EQ(combineBody("  %a = mul %x, 6\n  ret %a\n"), expectBody("  %a = mul %x, 6\n  ret %a\n"));
  CHECK_EQ(combineBody("  %a = mul %x, -1\n  ret %a\n"), expectBody("  %a = sub 0, %x\n  ret %a\n"));
}

TEST(reassociation) {
  CHECK_EQ(combineBody("  %a = add %x, 3\n  %b = sub %a, 1\n  %c = add %b, 10\n  ret %c\n"),
           expectBody("  %c = add %x, 12\n  ret %c\n"));
  CHECK_EQ(combineBody("  %a = add %x, 3\n  %b = sub %a, 3\n  ret %b\n"), expectBody("  ret %x\n"));
}

TEST(add_sub_cancel) {
  CHECK_EQ(combineBody("  %a = add %x, %y\n  %b = sub %a, %y\n  ret %b\n"), expectBody("  ret %x\n"));
  CHECK_EQ(combineBody("  %a = add %x, %y\n  %b = sub %a, %x\n  ret %b\n"), expectBody("  ret %y\n"));
}

TEST(boolean_compares) {
  CHECK_EQ(combineBody("  %c = lt %x, %y\n  %d = ne %c, 0\n  ret %d\n"), expectBody("  %c = lt %x, %y\n  ret %c\n"));
  CHECK_EQ(combineBody("  %c = lt %x, %y\n  %d = eq %c, 0\n  ret %d\n"), expectBody("  %d = ge %x, %y\n  ret %d\n"));
}

TEST_MAIN()
