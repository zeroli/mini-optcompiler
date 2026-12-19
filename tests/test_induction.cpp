#include "induction.h"
#include "loop_utils.h"
#include "opt_util.h"

using namespace moc;

static const char* kAffine = R"(
func @f(%n, %a) {
entry:
  br h
h:
  %i = phi [3, entry], [%i1, h]
  %p = phi [%a, entry], [%p1, h]
  %x = mul %i, 4
  %y = add %x, %a
  %z = shl %y, 1
  %w = sub %z, %i
  %q = mul %i, %i
  %p1 = add %p, %x
  %i1 = add %i, 2
  %c = lt %i1, 20
  condbr %c, h, exit
exit:
  %r = add %w, %q
  ret %r
}
)";

TEST(affine_recurrences) {
  auto m = parseModule(kAffine);
  Function& f = *m->getFunction("f");
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  InductionInfo ind(*li.loops()[0]);
  auto val = [&](const char* name) -> std::optional<Affine> {
    for (auto& i : f.findBlock("h")->insts())
      if (i->name == name) return ind.get(i.get());
    return std::nullopt;
  };
  auto i = val("i");
  CHECK(i && !i->base && i->offset == 3 && i->step == 2);
  auto x = val("x");  // 4i = {12,+,8}
  CHECK(x && x->offset == 12 && x->step == 8);
  auto y = val("y");  // 4i + a
  CHECK(y && y->base == f.arg(1) && y->scale == 1 && y->offset == 12 && y->step == 8);
  auto z = val("z");  // 2a + {24,+,16}
  CHECK(z && z->scale == 2 && z->offset == 24 && z->step == 16);
  auto w = val("w");  // 2a + {21,+,14}
  CHECK(w && w->scale == 2 && w->offset == 21 && w->step == 14);
  CHECK(!val("q"));  // i*i 不是仿射的
  CHECK(!val("p"));  // p 的增量 x 不是常数，不是基本归纳变量
  CHECK_EQ(ind.basicIVs().size(), size_t(1));
  // i1 = {5,+,2}，在 i1 < 20 时继续：5,7,...,19 继续，21 停 → 循环体执行 9 次
  CHECK(ind.tripCount() && *ind.tripCount() == 9);
}

TEST(solve_trip_count_closed_form) {
  // T = 第一次条件为假的 t 再加 1（do-while：判断前已经执行了一次循环体）
  CHECK_EQ(*solveTripCount(Op::Lt, 1, 1, 10), int64_t(10));  // x=1..9 继续，x=10 停
  CHECK_EQ(*solveTripCount(Op::Lt, 50, 1, 10), int64_t(1));  // do-while 至少执行一次
  CHECK_EQ(*solveTripCount(Op::Le, 0, 3, 9), int64_t(5));    // 0,3,6,9 继续，12 停
  CHECK_EQ(*solveTripCount(Op::Gt, 10, -2, 0), int64_t(6));  // 10..2 继续，0 停
  CHECK_EQ(*solveTripCount(Op::Ge, 10, -2, 0), int64_t(7));  // 10..0 继续，-2 停
  CHECK_EQ(*solveTripCount(Op::Ne, 0, 4, 16), int64_t(5));
  CHECK(!solveTripCount(Op::Ne, 0, 4, 15));           // 跳过终点：无穷
  CHECK(!solveTripCount(Op::Lt, 0, -1, 10));          // 越走越远：无穷（直到回绕）
  CHECK(!solveTripCount(Op::Lt, 0, 1, INT64_MAX));    // 次数太大会回绕，拒绝
}

// 与解释器交叉验证：生成 do-while 循环，统计实际迭代次数。
TEST(trip_count_matches_interpreter) {
  struct Case { int64_t start, step; const char* pred; int64_t bound; bool exitOnTrue; };
  std::vector<Case> cases = {{0, 1, "lt", 10, false}, {0, 3, "lt", 10, false}, {7, -1, "gt", 2, false},
                             {7, -3, "ge", -5, false}, {0, 2, "ne", 12, false}, {0, 1, "ge", 6, true},
                             {5, 5, "le", 100, false}, {10, 1, "lt", 3, false}, {0, 1, "eq", 1, false}};
  for (auto& k : cases) {
    std::string src = "func @f() {\nentry:\n  br h\nh:\n  %i = phi [" + std::to_string(k.start) +
                      ", entry], [%i1, h]\n  %n = phi [0, entry], [%n1, h]\n  %n1 = add %n, 1\n  %i1 = add %i, " +
                      std::to_string(k.step) + "\n  %c = " + k.pred + " %i1, " + std::to_string(k.bound) +
                      "\n  condbr %c, " + (k.exitOnTrue ? "exit, h" : "h, exit") + "\nexit:\n  ret %n1\n}\n";
    auto m = parseModule(src);
    Function& f = *m->getFunction("f");
    DominatorTree dt(f);
    LoopInfo li(f, dt);
    InductionInfo ind(*li.loops()[0]);
    auto tc = ind.tripCount();
    CHECK(tc.has_value());
    Interpreter it(*m);
    CHECK_EQ(*tc, it.run("f", {}));
  }
}

TEST(no_trip_count_for_symbolic_bound) {
  auto m = parseModule(R"(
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
)");
  Function& f = *m->getFunction("f");
  DominatorTree dt(f);
  LoopInfo li(f, dt);
  InductionInfo ind(*li.loops()[0]);
  CHECK(!ind.tripCount());
  CHECK_EQ(ind.basicIVs().size(), size_t(1));
}

TEST_MAIN()
