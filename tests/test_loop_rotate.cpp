#include "induction.h"
#include "loop_utils.h"
#include "opt_util.h"

using namespace moc;

// 典型的 while 循环：header 判断，latch 无条件跳回。
static const char* kWhile = R"(
func @f(%n) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, body]
  %s = phi [0, entry], [%s1, body]
  %c = lt %i, %n
  condbr %c, body, exit
body:
  %s1 = add %s, %i
  %i1 = add %i, 1
  br h
exit:
  ret %s
}
)";

static PassFactory rotate = [] { return createLoopRotatePass(); };

static Loop* onlyLoop(Function& f, std::unique_ptr<DominatorTree>& dt, std::unique_ptr<LoopInfo>& li) {
  dt = std::make_unique<DominatorTree>(f);
  li = std::make_unique<LoopInfo>(f, *dt);
  CHECK_EQ(li->loops().size(), size_t(1));
  return li->loops()[0];
}

TEST(rotates_while_loop) {
  auto m = optimize(kWhile, {rotate});
  Function& f = *m->getFunction("f");
  std::unique_ptr<DominatorTree> dt;
  std::unique_ptr<LoopInfo> li;
  Loop* l = onlyLoop(f, dt, li);
  CHECK(isSimplifiedLoop(*l));
  auto exiting = exitingBlocks(*l);
  CHECK_EQ(exiting.size(), size_t(1));
  CHECK(exiting[0] == singleLatch(*l));  // latch 成为唯一出口块
  CHECK(f.findBlock("h") == nullptr);
  auto r = checkSameBehavior(kWhile, *m, "f", {{-5}, {0}, {1}, {2}, {100}});
  CHECK(r.second < r.first);  // 每次迭代省一条 br
}

TEST(rotation_enables_trip_count) {
  const char* src = R"(
func @f() {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, body]
  %c = lt %i, 10
  condbr %c, body, exit
body:
  %i1 = add %i, 1
  br h
exit:
  ret %i
}
)";
  auto m0 = parseModule(src);
  std::unique_ptr<DominatorTree> dt;
  std::unique_ptr<LoopInfo> li;
  CHECK(!InductionInfo(*onlyLoop(*m0->getFunction("f"), dt, li)).tripCount());
  auto m = optimize(src, {rotate});
  auto tc = InductionInfo(*onlyLoop(*m->getFunction("f"), dt, li)).tripCount();
  CHECK(tc && *tc == 10);
  checkSameBehavior(src, *m, "f", {{}});
}

TEST(header_values_used_in_body_and_exit) {
  // header 中计算的值既在循环体中用，也经 LCSSA 在出口使用
  const char* src = R"(
func @f(%n, %k) {
entry:
  br h
h:
  %i = phi [0, entry], [%i1, body]
  %s = phi [0, entry], [%s1, body]
  %t = mul %i, %k
  %c = lt %t, %n
  condbr %c, body, exit
body:
  %s1 = add %s, %t
  %i1 = add %i, 1
  br h
exit:
  %r = add %s, %t
  ret %r
}
)";
  auto m = optimize(src, {rotate});
  checkSameBehavior(src, *m, "f", {{0, 1}, {1, 1}, {50, 3}, {-1, 2}, {7, 2}});
}

TEST(rotates_nested_loops) {
  const char* src = R"(
func @f(%n) {
entry:
  br oh
oh:
  %i = phi [0, entry], [%i1, ol]
  %s = phi [0, entry], [%s2, ol]
  %c = lt %i, %n
  condbr %c, ih.pre, exit
ih.pre:
  br ih
ih:
  %j = phi [0, ih.pre], [%j1, ib]
  %s1 = phi [%s, ih.pre], [%s3, ib]
  %d = lt %j, %i
  condbr %d, ib, ol
ib:
  %s3 = add %s1, %j
  %j1 = add %j, 1
  br ih
ol:
  %s2 = add %s1, 1
  %i1 = add %i, 1
  br oh
exit:
  ret %s
}
)";
  auto m = optimize(src, {rotate});
  Function& f = *m->getFunction("f");
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  CHECK_EQ(li.loops().size(), size_t(2));
  for (Loop* l : li.loops()) {
    auto ex = exitingBlocks(*l);
    CHECK(ex.size() == 1 && ex[0] == singleLatch(*l));
  }
  checkSameBehavior(src, *m, "f", {{0}, {1}, {3}, {10}});
}

TEST_MAIN()
