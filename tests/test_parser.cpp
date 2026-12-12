#include "parser.h"
#include "test.h"

using namespace moc;

static const char* kLoop = R"(
; 求 1 + 2 + ... + n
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

TEST(parse_and_roundtrip) {
  auto m = parseModule(kLoop);
  CHECK(verifyModule(*m).empty());
  std::string printed = toString(*m);
  auto m2 = parseModule(printed);
  CHECK_EQ(toString(*m2), printed);
  Function* f = m->getFunction("sum");
  CHECK(f != nullptr);
  CHECK_EQ(f->blocks().size(), size_t(3));
  CHECK_EQ(f->args().size(), size_t(1));
}

TEST(forward_value_reference_resolved) {
  auto m = parseModule(kLoop);
  Function* f = m->getFunction("sum");
  Instruction* phi = f->findBlock("loop")->phis()[0];
  Value* inc = phi->incomingValueFor(f->findBlock("loop"));
  CHECK(inc->isInstruction());
  CHECK_EQ(inc->name, std::string("i.next"));
}

TEST(memory_call_and_undef) {
  auto m = parseModule(R"(
func @main() {
entry:
  %p = alloca
  store %p, 5
  %v = load %p
  %r = call @id(%v)
  %u = add undef, %r
  ret %u
}
func @id(%x) {
entry:
  ret %x
}
)");
  CHECK(verifyModule(*m).empty());
  Function* mainF = m->getFunction("main");
  Instruction* call = mainF->entry()->insts()[3].get();
  CHECK(call->callee == m->getFunction("id"));
  auto m2 = parseModule(toString(*m));
  CHECK_EQ(toString(*m2), toString(*m));
}

TEST(parse_errors) {
  CHECK_THROWS(parseModule("func @f() { entry: ret %x }"));               // 未定义值
  CHECK_THROWS(parseModule("func @f() { entry: br nowhere }"));           // 未知块
  CHECK_THROWS(parseModule("func @f() { entry: %a = foo 1, 2 ret 0 }"));  // 未知操作码
  CHECK_THROWS(parseModule("func @f() { entry: %a = call @g() ret %a }"));
  CHECK_THROWS(parseModule("func @f() { entry: ret 0 add 1, 2 }"));       // 终结指令之后还有指令
  CHECK_THROWS(parseModule("func @f() { entry: %a = add 1, 2 %a = add 1, 2 ret %a }"));
  CHECK_THROWS(parseModule("func @f() { entry: %s = store 1, 2 ret 0 }"));
  CHECK_THROWS(parseModule("func @f() { entry: ret 99999999999999999999 }"));
}

TEST(error_message_has_line_number) {
  try {
    parseModule("func @f() {\nentry:\n  ret %nope\n}\n");
    CHECK(false);
  } catch (const ParseError& e) {
    CHECK(std::string(e.what()).find("line 3") != std::string::npos);
  }
}

TEST_MAIN()
