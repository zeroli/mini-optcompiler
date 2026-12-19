#include "loop_utils.h"
#include "opt_util.h"

using namespace moc;

// 不规范的循环：entry 有两个后继（无 preheader）；a、b 两条回边；出口 done 也可从 entry 直达。
static const char* kMessy = R"(
func @f(%n, %m) {
entry:
  %c0 = lt %n, 0
  condbr %c0, done, h
h:
  %i = phi [0, entry], [%i1, a], [%i2, b]
  %t = mul %i, %m
  %c = lt %i, %n
  condbr %c, body, done
body:
  %odd = rem %i, 2
  condbr %odd, a, b
a:
  %i1 = add %i, 1
  br h
b:
  %i2 = add %i, 3
  br h
done:
  %r = phi [-1, entry], [%t, h]
  ret %r
}
)";

// 循环内的值 %i 在循环外被普通指令直接使用。
static const char* kLiveOut = R"(
func @g(%n) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, h]
  %s = phi [0, entry], [%s1, h]
  %s1 = add %s, %i
  %i1 = add %i, 1
  %c = lt %i1, %n
  condbr %c, h, exit
exit:
  %z = mul %s1, %i1
  ret %z
}
)";

static Loop* onlyLoop(Function& f, std::unique_ptr<DominatorTree>& dt, std::unique_ptr<LoopInfo>& li) {
  dt = std::make_unique<DominatorTree>(f);
  li = std::make_unique<LoopInfo>(f, *dt);
  CHECK_EQ(li->loops().size(), size_t(1));
  return li->loops()[0];
}

TEST(canonicalizes_messy_loop) {
  auto m0 = parseModule(kMessy);
  std::unique_ptr<DominatorTree> dt;
  std::unique_ptr<LoopInfo> li;
  Loop* before = onlyLoop(*m0->getFunction("f"), dt, li);
  CHECK(!before->preheader());
  CHECK(!isSimplifiedLoop(*before));

  auto m = optimize(kMessy, {createLoopSimplifyPass});
  Function& f = *m->getFunction("f");
  Loop* l = onlyLoop(f, dt, li);
  CHECK(l->preheader() != nullptr);
  CHECK(singleLatch(*l) != nullptr);
  CHECK(isSimplifiedLoop(*l));
  auto exits = exitBlocks(*l);
  CHECK_EQ(exits.size(), size_t(1));
  CHECK_EQ(exits[0]->preds().size(), size_t(1));  // 专用出口
  checkSameBehavior(kMessy, *m, "f", {{-3, 2}, {0, 2}, {1, 5}, {10, 7}});
  // 幂等：再跑一次不应有变化
  CHECK(!simplifyLoops(f));
}

TEST(lcssa_inserts_exit_phis) {
  auto m0 = parseModule(kLiveOut);
  std::unique_ptr<DominatorTree> dt;
  std::unique_ptr<LoopInfo> li;
  CHECK(!isLCSSA(*onlyLoop(*m0->getFunction("g"), dt, li)));

  auto m = optimize(kLiveOut, {createLoopSimplifyPass});
  Function& f = *m->getFunction("g");
  CHECK(isLCSSA(*onlyLoop(f, dt, li)));
  BasicBlock* exit = f.findBlock("exit");
  CHECK_EQ(exit->phis().size(), size_t(2));  // s1.lcssa, i1.lcssa
  Instruction* z = exit->terminator()->operand(0)->isInstruction()
                       ? static_cast<Instruction*>(exit->terminator()->operand(0))
                       : nullptr;
  CHECK(z && z->operand(0)->isInstruction() && static_cast<Instruction*>(z->operand(0))->op() == Op::Phi);
  checkSameBehavior(kLiveOut, *m, "g", {{1}, {5}, {20}});
}

TEST(nested_lcssa) {
  const char* src = R"(
func @h(%n) {
entry:
  br oh
oh:
  %i = phi [0, entry], [%i1, ol]
  br ih
ih:
  %j = phi [0, oh], [%j1, ih]
  %j1 = add %j, 1
  %c = lt %j1, %i
  condbr %c, ih, ol
ol:
  %i1 = add %i, 1
  %d = lt %i1, %n
  condbr %d, oh, exit
exit:
  %r = add %j1, %i1
  ret %r
}
)";
  auto m = optimize(src, {createLoopSimplifyPass});
  Function& f = *m->getFunction("h");
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  for (Loop* l : li.loops()) CHECK(isSimplifiedLoop(*l));
  checkSameBehavior(src, *m, "h", {{1}, {4}, {9}});
}

TEST_MAIN()
