#include "dominators.h"
#include "parser.h"
#include "test.h"

using namespace moc;

// 经典示例：
//        entry
//        /   \  (A/B)
//       A     B
//        \   /
//         C  <---+
//         |      |
//         D -----+
//         |
//        exit
static const char* kCFG = R"(
func @f(%x) {
entry:
  condbr %x, A, B
A:
  br C
B:
  br C
C:
  br D
D:
  condbr %x, C, exit
exit:
  ret 0
}
)";

TEST(rpo_order) {
  auto m = parseModule(kCFG);
  auto rpo = computeRPO(*m->getFunction("f"));
  CHECK_EQ(rpo.size(), size_t(6));
  CHECK_EQ(rpo.front()->name, std::string("entry"));
  // C 必须排在 A、B 之后
  auto pos = [&](const char* n) {
    for (size_t i = 0; i < rpo.size(); ++i)
      if (rpo[i]->name == n) return i;
    return size_t(99);
  };
  CHECK(pos("A") < pos("C"));
  CHECK(pos("B") < pos("C"));
  CHECK(pos("C") < pos("D"));
}

TEST(idom_and_dominates) {
  auto m = parseModule(kCFG);
  Function* f = m->getFunction("f");
  DominatorTree dt(*f);
  auto B = [&](const char* n) { return f->findBlock(n); };
  CHECK(dt.idom(B("entry")) == nullptr);
  CHECK(dt.idom(B("A")) == B("entry"));
  CHECK(dt.idom(B("C")) == B("entry"));
  CHECK(dt.idom(B("D")) == B("C"));
  CHECK(dt.idom(B("exit")) == B("D"));
  CHECK(dt.dominates(B("entry"), B("exit")));
  CHECK(dt.dominates(B("C"), B("exit")));
  CHECK(!dt.dominates(B("A"), B("C")));
  CHECK(dt.dominates(B("D"), B("D")));
  CHECK(!dt.strictlyDominates(B("D"), B("D")));
}

TEST(dominance_frontier) {
  auto m = parseModule(kCFG);
  Function* f = m->getFunction("f");
  DominatorTree dt(*f);
  std::string expect =
      "entry: idom=- df={}\n"
      "B: idom=entry df={C}\n"
      "C: idom=entry df={C}\n"
      "D: idom=C df={C}\n"
      "exit: idom=D df={}\n"
      "A: idom=entry df={C}\n";
  // RPO 中 A/B 的先后取决于 DFS 顺序，这里只逐项检查
  CHECK(dt.frontier(f->findBlock("A")).size() == 1 && dt.frontier(f->findBlock("A"))[0]->name == "C");
  CHECK(dt.frontier(f->findBlock("D")).size() == 1 && dt.frontier(f->findBlock("D"))[0]->name == "C");
  CHECK(dt.frontier(f->findBlock("C")).size() == 1 && dt.frontier(f->findBlock("C"))[0]->name == "C");
  CHECK(dt.frontier(f->findBlock("entry")).empty());
  CHECK(dt.frontier(f->findBlock("exit")).empty());
}

TEST(unreachable_blocks) {
  auto m = parseModule(R"(
func @f() {
entry:
  br exit
dead1:
  %v = add 1, 2
  br dead2
dead2:
  %w = add %v, 1
  br exit
exit:
  %p = phi [0, entry], [%w, dead2]
  ret %p
}
)");
  Function* f = m->getFunction("f");
  DominatorTree dt(*f);
  CHECK(!dt.isReachable(f->findBlock("dead1")));
  CHECK(removeUnreachableBlocks(*f));
  CHECK_EQ(f->blocks().size(), size_t(2));
  CHECK(verifyFunction(*f).empty());
  CHECK_EQ(f->findBlock("exit")->phis()[0]->numOperands(), size_t(1));
  CHECK(!removeUnreachableBlocks(*f));
}

TEST(verify_ssa) {
  auto ok = parseModule(R"(
func @f(%n) {
entry:
  br loop
loop:
  %i = phi [0, entry], [%j, loop]
  %j = add %i, 1
  %c = lt %j, %n
  condbr %c, loop, exit
exit:
  ret %j
}
)");
  CHECK(verifySSA(*ok->getFunction("f")).empty());

  // %a 只在 A 中定义，却在汇合块 J 中被使用。
  auto bad = parseModule(R"(
func @f(%x) {
entry:
  condbr %x, A, J
A:
  %a = add %x, 1
  br J
J:
  ret %a
}
)");
  CHECK(!verifySSA(*bad->getFunction("f")).empty());

  // 同一块内先用后定义
  auto bad2 = parseModule("func @f() { entry: %a = add %b, 1 %b = add 1, 1 ret %a }");
  CHECK(!verifySSA(*bad2->getFunction("f")).empty());
}

TEST_MAIN()
