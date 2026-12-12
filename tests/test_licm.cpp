#include "loops.h"
#include "opt_util.h"

using namespace moc;

static const char* kNested = R"(
func @f(%n, %a, %b) {
entry:
  br oh
oh:
  %i = phi [0, entry], [%i1, ol]
  %c1 = lt %i, %n
  condbr %c1, ih.pre, exit
ih.pre:
  br ih
ih:
  %j = phi [0, ih.pre], [%j1, ih]
  %s = phi [0, ih.pre], [%s1, ih]
  %k = mul %a, %b
  %k2 = add %k, %i
  %s1 = add %s, %k2
  %j1 = add %j, 1
  %c2 = lt %j1, %n
  condbr %c2, ih, ol
ol:
  %i1 = add %i, %s1
  br oh
exit:
  ret %i
}
)";

TEST(loop_info_nesting) {
  auto m = parseModule(kNested);
  Function* f = m->getFunction("f");
  DominatorTree dt(*f);
  LoopInfo li(*f, dt);
  CHECK_EQ(li.loops().size(), size_t(2));
  Loop* inner = li.loopFor(f->findBlock("ih"));
  Loop* outer = li.loopFor(f->findBlock("ol"));
  CHECK(inner->header == f->findBlock("ih"));
  CHECK(outer->header == f->findBlock("oh"));
  CHECK(inner->parent == outer);
  CHECK_EQ(inner->depth(), 2);
  CHECK_EQ(outer->blocks.size(), size_t(4));
  CHECK(inner->preheader() == f->findBlock("ih.pre"));
  CHECK(outer->preheader() == f->findBlock("entry"));
}

TEST(hoists_through_nest) {
  auto m = optimize(kNested, {createLICMPass});
  Function* f = m->getFunction("f");
  // a*b 对两层循环都不变：先提到 ih.pre，再提到 entry；k + i 只对内层不变。
  Instruction* k = nullptr;
  for (auto& i : f->entry()->insts())
    if (i->op() == Op::Mul) k = i.get();
  CHECK(k != nullptr);
  bool k2InPre = false;
  for (auto& i : f->findBlock("ih.pre")->insts())
    if (i->name == "k2") k2InPre = true;
  CHECK(k2InPre);
  auto steps = checkSameBehavior(kNested, *m, "f", {{0, 2, 3}, {3, 2, 3}, {6, -1, 5}});
  CHECK(steps.second < steps.first);
}

TEST(creates_preheader_when_missing) {
  // header 有两个循环外前驱：需要新建 preheader，并在其中合并 phi 入值。
  const char* src = R"(
func @f(%c, %n, %x) {
entry:
  condbr %c, A, B
A:
  br h
B:
  br h
h:
  %i = phi [0, A], [5, B], [%i1, h]
  %t = mul %x, 3
  %i1 = add %i, %t
  %d = lt %i1, %n
  condbr %d, h, exit
exit:
  ret %i1
}
)";
  auto m = optimize(src, {createLICMPass});
  Function* f = m->getFunction("f");
  BasicBlock* pre = f->findBlock("h.preheader");
  CHECK(pre != nullptr);
  CHECK_EQ(countOp(*f, Op::Mul), size_t(1));
  CHECK_EQ(f->findBlock("h")->phis()[0]->numOperands(), size_t(2));
  checkSameBehavior(src, *m, "f", {{0, 100, 7}, {1, 100, 7}, {1, 0, 1}});
}

TEST(division_not_speculated) {
  // 循环可能一次都不执行；把 div 提出去会在 %d == 0 时引入原本不存在的错误。
  const char* src = R"(
func @f(%n, %d) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, body]
  %c = lt %i, %n
  condbr %c, body, exit
body:
  %q = div 100, %d
  %r = div %d, 2
  %i1 = add %i, %q
  br h
exit:
  ret %i
}
)";
  auto m = optimize(src, {createLICMPass});
  Function* f = m->getFunction("f");
  CHECK(f->findBlock("body")->insts().front()->op() == Op::Div);  // div 100, %d 留在原地
  CHECK_EQ(f->entry()->size(), size_t(2));                          // 除以常量 2 可外提
  checkSameBehavior(src, *m, "f", {{0, 0}, {3, 7}});
}

TEST_MAIN()
