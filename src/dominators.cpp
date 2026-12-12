#include "dominators.h"

#include <algorithm>
#include <functional>
#include <set>
#include <sstream>

namespace moc {

std::vector<BasicBlock*> computeRPO(const Function& f) {
  std::vector<BasicBlock*> post;
  if (!f.entry()) return post;
  std::set<BasicBlock*> visited;
  // 显式栈的迭代 DFS，避免深 CFG 栈溢出。
  std::vector<std::pair<BasicBlock*, size_t>> stack;
  std::vector<std::vector<BasicBlock*>> succCache;
  stack.push_back({f.entry(), 0});
  // ??????,?? RPO ??????"???"??,????????
  auto revSuccs = [](BasicBlock* b) {
    auto s = b->succs();
    std::reverse(s.begin(), s.end());
    return s;
  };
  succCache.push_back(revSuccs(f.entry()));
  visited.insert(f.entry());
  while (!stack.empty()) {
    auto& top = stack.back();
    auto& succs = succCache.back();
    if (top.second < succs.size()) {
      BasicBlock* s = succs[top.second++];
      if (visited.insert(s).second) {
        stack.push_back({s, 0});
        succCache.push_back(revSuccs(s));
      }
    } else {
      post.push_back(top.first);
      stack.pop_back();
      succCache.pop_back();
    }
  }
  std::reverse(post.begin(), post.end());
  return post;
}

bool removeUnreachableBlocks(Function& f) {
  auto rpo = computeRPO(f);
  std::set<BasicBlock*> reach(rpo.begin(), rpo.end());
  std::vector<BasicBlock*> dead;
  for (BasicBlock* b : f.blockList())
    if (!reach.count(b)) dead.push_back(b);
  if (dead.empty()) return false;
  f.eraseBlocks(dead);
  return true;
}

// Cooper, Harvey, Kennedy. "A Simple, Fast Dominance Algorithm" (2001)。
// 在 RPO 上迭代求解 idom，intersect 沿 idom 链向上走到公共祖先。
DominatorTree::DominatorTree(const Function& f) {
  rpo_ = computeRPO(f);
  int n = static_cast<int>(rpo_.size());
  for (int i = 0; i < n; ++i) index_[rpo_[static_cast<size_t>(i)]] = i;

  std::vector<std::vector<int>> preds(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i)
    for (BasicBlock* s : rpo_[static_cast<size_t>(i)]->succs()) preds[static_cast<size_t>(index_[s])].push_back(i);

  idom_.assign(static_cast<size_t>(n), -1);
  if (n == 0) return;
  idom_[0] = 0;
  auto intersect = [&](int a, int b) {
    while (a != b) {
      while (a > b) a = idom_[static_cast<size_t>(a)];
      while (b > a) b = idom_[static_cast<size_t>(b)];
    }
    return a;
  };
  bool changed = true;
  while (changed) {
    changed = false;
    for (int i = 1; i < n; ++i) {
      int nd = -1;
      for (int p : preds[static_cast<size_t>(i)]) {
        if (idom_[static_cast<size_t>(p)] == -1) continue;  // 尚未处理
        nd = nd == -1 ? p : intersect(p, nd);
      }
      if (idom_[static_cast<size_t>(i)] != nd) {
        idom_[static_cast<size_t>(i)] = nd;
        changed = true;
      }
    }
  }

  children_.assign(static_cast<size_t>(n), {});
  for (int i = 1; i < n; ++i) children_[static_cast<size_t>(idom_[static_cast<size_t>(i)])].push_back(rpo_[static_cast<size_t>(i)]);

  // 支配边界：对每个汇合点 b，从每个前驱沿 idom 链向上走到 idom(b) 为止，
  // 途经的块的 DF 都包含 b。
  df_.assign(static_cast<size_t>(n), {});
  for (int b = 0; b < n; ++b) {
    if (preds[static_cast<size_t>(b)].size() < 2) continue;
    for (int p : preds[static_cast<size_t>(b)]) {
      int runner = p;
      while (runner != idom_[static_cast<size_t>(b)]) {
        auto& d = df_[static_cast<size_t>(runner)];
        if (std::find(d.begin(), d.end(), rpo_[static_cast<size_t>(b)]) == d.end()) d.push_back(rpo_[static_cast<size_t>(b)]);
        if (runner == 0) break;
        runner = idom_[static_cast<size_t>(runner)];
      }
    }
  }

  // 支配树 DFS 时间戳：a 支配 b <=> tin[a] <= tin[b] && tout[b] <= tout[a]。
  tin_.assign(static_cast<size_t>(n), 0);
  tout_.assign(static_cast<size_t>(n), 0);
  int clock = 0;
  std::vector<std::pair<int, size_t>> st{{0, 0}};
  tin_[0] = clock++;
  while (!st.empty()) {
    auto& [node, ci] = st.back();
    auto& ch = children_[static_cast<size_t>(node)];
    if (ci < ch.size()) {
      int c = index_[ch[ci++]];
      tin_[static_cast<size_t>(c)] = clock++;
      st.push_back({c, 0});
    } else {
      tout_[static_cast<size_t>(node)] = clock++;
      st.pop_back();
    }
  }
}

int DominatorTree::idx(const BasicBlock* b) const {
  auto it = index_.find(b);
  return it == index_.end() ? -1 : it->second;
}

BasicBlock* DominatorTree::idom(const BasicBlock* b) const {
  int i = idx(b);
  if (i <= 0) return nullptr;
  return rpo_[static_cast<size_t>(idom_[static_cast<size_t>(i)])];
}

bool DominatorTree::dominates(const BasicBlock* a, const BasicBlock* b) const {
  int ia = idx(a), ib = idx(b);
  if (ia < 0 || ib < 0) return false;
  return tin_[static_cast<size_t>(ia)] <= tin_[static_cast<size_t>(ib)] &&
         tout_[static_cast<size_t>(ib)] <= tout_[static_cast<size_t>(ia)];
}

bool DominatorTree::dominatesUse(const Instruction* def, const Instruction* user, size_t operandIdx) const {
  const BasicBlock* db = def->parent();
  if (user->op() == Op::Phi) {
    // phi 的操作数在对应前驱的末尾被"使用"。
    const BasicBlock* from = user->blocks[operandIdx];
    return dominates(db, from);
  }
  const BasicBlock* ub = user->parent();
  if (db != ub) return dominates(db, ub);
  return db->indexOf(def) < ub->indexOf(user);
}

static const std::vector<BasicBlock*> kEmpty;

const std::vector<BasicBlock*>& DominatorTree::children(const BasicBlock* b) const {
  int i = idx(b);
  return i < 0 ? kEmpty : children_[static_cast<size_t>(i)];
}

const std::vector<BasicBlock*>& DominatorTree::frontier(const BasicBlock* b) const {
  int i = idx(b);
  return i < 0 ? kEmpty : df_[static_cast<size_t>(i)];
}

std::string DominatorTree::dump() const {
  std::ostringstream os;
  for (BasicBlock* b : rpo_) {
    BasicBlock* d = idom(b);
    os << b->name << ": idom=" << (d ? d->name : "-") << " df={";
    bool first = true;
    for (BasicBlock* x : frontier(b)) {
      os << (first ? "" : ",") << x->name;
      first = false;
    }
    os << "}\n";
  }
  return os.str();
}

std::vector<std::string> verifySSA(const Function& f) {
  std::vector<std::string> errs;
  DominatorTree dt(f);
  for (BasicBlock* b : dt.rpo()) {
    for (const auto& ip : b->insts()) {
      const Instruction* i = ip.get();
      for (size_t k = 0; k < i->numOperands(); ++k) {
        const Value* v = i->operand(k);
        if (!v || !v->isInstruction()) continue;
        auto* d = static_cast<const Instruction*>(v);
        if (i->op() == Op::Phi && !dt.isReachable(i->blocks[k])) continue;
        if (!dt.dominatesUse(d, i, k))
          errs.push_back("@" + f.name + " block " + b->name + ": " + opName(i->op()) +
                         " uses a value whose definition does not dominate it");
      }
    }
  }
  return errs;
}

}  // namespace moc
