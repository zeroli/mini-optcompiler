#include "ir.h"
#include "test.h"

using namespace moc;

// 构造 max(a, b)
static Function* buildMax(Module& m) {
  Function* f = m.addFunction("max");
  Argument* a = f->addArg("a");
  Argument* b = f->addArg("b");
  BasicBlock* entry = f->addBlock("entry");
  BasicBlock* l1 = f->addBlock("L1");
  BasicBlock* l2 = f->addBlock("L2");
  IRBuilder ib(f);
  ib.setInsertPoint(entry);
  Value* c = ib.cmp(Op::Gt, a, b, "c");
  ib.condBr(c, l1, l2);
  ib.setInsertPoint(l1);
  ib.ret(a);
  ib.setInsertPoint(l2);
  ib.ret(b);
  return f;
}

TEST(build_and_print) {
  Module m;
  Function* f = buildMax(m);
  std::string expect =
      "func @max(%a, %b) {\n"
      "entry:\n"
      "  %c = gt %a, %b\n"
      "  condbr %c, L1, L2\n"
      "L1:\n"
      "  ret %a\n"
      "L2:\n"
      "  ret %b\n"
      "}\n";
  CHECK_EQ(toString(*f), expect);
  CHECK(verifyFunction(*f).empty());
}

TEST(cfg_queries) {
  Module m;
  Function* f = buildMax(m);
  BasicBlock* entry = f->entry();
  CHECK_EQ(entry->succs().size(), size_t(2));
  CHECK_EQ(f->findBlock("L1")->preds().size(), size_t(1));
  CHECK(f->findBlock("L1")->preds()[0] == entry);
}

TEST(constants_are_uniqued) {
  Module m;
  CHECK(m.getConst(42) == m.getConst(42));
  CHECK(m.getConst(1) != m.getConst(2));
}

TEST(use_lists_and_rauw) {
  Module m;
  Function* f = m.addFunction("f");
  Argument* x = f->addArg("x");
  BasicBlock* bb = f->addBlock("entry");
  IRBuilder ib(f);
  ib.setInsertPoint(bb);
  Instruction* a = ib.add(x, x, "a");
  Instruction* b = ib.mul(a, ib.c(3), "b");
  ib.ret(b);
  CHECK_EQ(x->users().size(), size_t(2));  // add 用了两次
  CHECK_EQ(a->users().size(), size_t(1));

  // 把 a 替换成 x，然后删除 a
  a->replaceAllUsesWith(x);
  CHECK(!a->hasUsers());
  CHECK(b->operand(0) == x);
  bb->erase(a);
  CHECK_EQ(x->users().size(), size_t(1));
  CHECK(verifyFunction(*f).empty());
  CHECK_EQ(toString(*f), std::string("func @f(%x) {\nentry:\n  %b = mul %x, 3\n  ret %b\n}\n"));
}

TEST(erase_with_users_throws) {
  Module m;
  Function* f = m.addFunction("f");
  BasicBlock* bb = f->addBlock("entry");
  IRBuilder ib(f);
  ib.setInsertPoint(bb);
  Instruction* a = ib.add(ib.c(1), ib.c(2));
  ib.ret(a);
  CHECK_THROWS(bb->erase(a));
}

TEST(unnamed_values_get_numbers_and_names_are_uniqued) {
  Module m;
  Function* f = m.addFunction("f");
  BasicBlock* bb = f->addBlock("entry");
  IRBuilder ib(f);
  ib.setInsertPoint(bb);
  Instruction* a = ib.add(ib.c(1), ib.c(2));
  Instruction* b = ib.add(a, a, "x");
  Instruction* c = ib.add(b, b, "x");
  ib.ret(c);
  CHECK_EQ(toString(*f), std::string("func @f() {\nentry:\n  %t0 = add 1, 2\n  %x = add %t0, %t0\n"
                                     "  %x.1 = add %x, %x\n  ret %x.1\n}\n"));
}

TEST(phi_helpers_and_verifier) {
  Module m;
  Function* f = m.addFunction("f");
  Argument* c = f->addArg("c");
  BasicBlock* e = f->addBlock("entry");
  BasicBlock* t = f->addBlock("T");
  BasicBlock* j = f->addBlock("J");
  IRBuilder ib(f);
  ib.setInsertPoint(e);
  ib.condBr(c, t, j);
  ib.setInsertPoint(t);
  ib.br(j);
  ib.setInsertPoint(j);
  Instruction* p = ib.phi("p");
  p->addIncoming(ib.c(1), e);
  ib.ret(p);
  // 缺少来自 T 的入边
  CHECK(!verifyFunction(*f).empty());
  p->addIncoming(ib.c(2), t);
  CHECK(verifyFunction(*f).empty());
  CHECK(p->incomingValueFor(t) == m.getConst(2));
  p->removeIncoming(e);
  CHECK_EQ(p->numOperands(), size_t(1));
  CHECK(!verifyFunction(*f).empty());
}

TEST(verifier_detects_missing_terminator) {
  Module m;
  Function* f = m.addFunction("f");
  BasicBlock* bb = f->addBlock("entry");
  IRBuilder ib(f);
  ib.setInsertPoint(bb);
  ib.add(ib.c(1), ib.c(2));
  CHECK(!verifyFunction(*f).empty());
}

TEST(erase_blocks_rewrites_uses_to_undef) {
  Module m;
  Function* f = m.addFunction("f");
  BasicBlock* e = f->addBlock("entry");
  BasicBlock* dead = f->addBlock("dead");
  IRBuilder ib(f);
  ib.setInsertPoint(dead);
  Instruction* v = ib.add(ib.c(1), ib.c(2));
  ib.ret(v);
  ib.setInsertPoint(e);
  ib.ret(ib.c(0));
  f->eraseBlock(dead);
  CHECK_EQ(f->blocks().size(), size_t(1));
  CHECK(verifyFunction(*f).empty());
}

TEST(eval_binary_semantics) {
  CHECK_EQ(*evalBinary(Op::Add, INT64_MAX, 1), INT64_MIN);  // 回绕
  CHECK_EQ(*evalBinary(Op::Div, -7, 2), int64_t(-3));        // 向零截断
  CHECK_EQ(*evalBinary(Op::Rem, -7, 2), int64_t(-1));
  CHECK(!evalBinary(Op::Div, 1, 0).has_value());
  CHECK_EQ(*evalBinary(Op::Shr, -8, 1), int64_t(-4));  // 算术右移
  CHECK_EQ(*evalBinary(Op::Lt, 1, 2), int64_t(1));
}

TEST_MAIN()
