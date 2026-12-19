#include "loop_utils.h"
#include "opt_util.h"

using namespace moc;

static PassFactory peel = [] { return createLoopPeelPass(); };

// prev 只有第一次迭代是参数 %init，之后恒为 5。
static const char* kFirst = R"(
func @f(%n, %init) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, h]
  %prev = phi [%init, entry], [5, h]
  %s = phi [0, entry], [%s1, h]
  %t = mul %prev, %i
  %s1 = add %s, %t
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  ret %s1
}
)";

static Loop* onlyLoop(Function& f, std::unique_ptr<DominatorTree>& dt, std::unique_ptr<LoopInfo>& li) {
  dt = std::make_unique<DominatorTree>(f);
  li = std::make_unique<LoopInfo>(f, *dt);
  CHECK_EQ(li->loops().size(), size_t(1));
  return li->loops()[0];
}

TEST(peels_first_iteration) {
  auto m = optimize(kFirst, {peel, createConstFoldPass, createInstCombinePass, createDCEPass});
  Function& f = *m->getFunction("f");
  std::unique_ptr<DominatorTree> dt;
  std::unique_ptr<LoopInfo> li;
  Loop* l = onlyLoop(f, dt, li);
  // 剩余循环中 prev 恒为 5：phi 消失，乘法变成 i*5
  CHECK_EQ(l->header->phis().size(), size_t(2));
  bool usesInit = false;
  for (BasicBlock* b : l->blocks)
    for (auto& i : b->insts())
      for (Value* v : i->operands()) usesInit |= v == f.arg(1);
  CHECK(!usesInit);
  checkSameBehavior(kFirst, *m, "f", {{1, 7}, {2, 7}, {10, -3}, {-1, 4}});
}

TEST(no_peel_without_benefit) {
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
  auto m = optimize(src, {peel});
  CHECK(m->getFunction("f")->findBlock("h.peel") == nullptr);
}

TEST(peel_with_multiple_exits) {
  // 循环有两个出口：提前 break 与正常结束
  const char* src = R"(
func @f(%n, %k) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, latch]
  %first = phi [1, entry], [0, latch]
  %brk = eq %i, %k
  condbr %brk, out1, latch
latch:
  %i1 = add %i, 1
  %t = add %i1, %first
  %c = lt %i1, %n
  condbr %c, h, out2
out1:
  %r1 = mul %i, 10
  ret %r1
out2:
  ret %t
}
)";
  auto m = optimize(src, {peel});
  CHECK(m->getFunction("f")->findBlock("h.peel") != nullptr);
  checkSameBehavior(src, *m, "f", {{1, 5}, {5, 0}, {5, 1}, {9, 4}, {9, 100}});
}

TEST_MAIN()
