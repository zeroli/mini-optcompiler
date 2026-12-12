// 函数内联：把被调函数体复制到调用点，消除调用开销，并让调用者的优化能"看穿"被调函数。
//
//   B:  ...前半段...           B:  ...前半段...
//       %r = call @g(%x)    =>     br g.entry
//       ...后半段...           g.entry ... (克隆的 g，参数替换为实参，ret 改为 br B.split)
//                              B.split:
//                                  %r = phi [返回值, 各个返回块]   (只有一个 ret 时直接替换)
//                                  ...后半段...
#include <unordered_map>

#include "passes.h"

namespace moc {

namespace {

bool callsItself(const Function* f) {
  for (const auto& b : f->blocks())
    for (const auto& i : b->insts())
      if (i->op() == Op::Call && i->callee == f) return true;
  return false;
}

class Inliner : public FunctionPass {
 public:
  explicit Inliner(size_t threshold) : threshold_(threshold) {}
  const char* name() const override { return "inline"; }

  bool run(Function& f) override {
    // 只处理运行前就存在的调用点：新克隆进来的调用留给下一轮，避免无限展开。
    std::vector<Instruction*> calls;
    for (BasicBlock* b : f.blockList())
      for (Instruction* i : b->instList())
        if (i->op() == Op::Call && shouldInline(f, i->callee)) calls.push_back(i);
    for (Instruction* c : calls) inlineCall(f, c);
    return !calls.empty();
  }

 private:
  bool shouldInline(const Function& caller, const Function* callee) const {
    if (!callee || callee == &caller || callee->blocks().empty()) return false;
    if (callsItself(callee)) return false;  // 直接递归无法完全内联
    return callee->instructionCount() <= threshold_;
  }

  static void inlineCall(Function& f, Instruction* call) {
    Function* g = call->callee;
    BasicBlock* bb = call->parent();

    // 1. 在调用点切分基本块
    BasicBlock* split = f.insertBlockAfter(bb, bb->name + ".split");
    size_t pos = bb->indexOf(call);
    for (Instruction* i : bb->instList())
      if (bb->indexOf(i) > pos) split->append(bb->remove(i));
    for (BasicBlock* s : split->succs()) s->replacePhiIncomingBlock(bb, split);

    // 2. 克隆被调函数的块与指令（先建空壳，再统一填操作数，以处理向前引用）
    std::unordered_map<const Value*, Value*> vmap;
    std::unordered_map<const BasicBlock*, BasicBlock*> bmap;
    for (size_t k = 0; k < g->args().size(); ++k) vmap[g->arg(k)] = call->operand(k);
    BasicBlock* insertPt = bb;
    for (const auto& gb : g->blocks()) {
      insertPt = f.insertBlockAfter(insertPt, g->name + "." + gb->name);
      bmap[gb.get()] = insertPt;
    }
    std::vector<std::pair<const Instruction*, Instruction*>> clones;
    for (const auto& gb : g->blocks())
      for (const auto& gi : gb->insts()) {
        auto ni = std::make_unique<Instruction>(gi->op(), gi->name);
        ni->callee = gi->callee;
        for (BasicBlock* t : gi->blocks) ni->blocks.push_back(bmap.at(t));
        Instruction* raw = bmap[gb.get()]->append(std::move(ni));
        vmap[gi.get()] = raw;
        clones.push_back({gi.get(), raw});
      }
    auto mapV = [&](Value* v) -> Value* {
      auto it = vmap.find(v);
      return it == vmap.end() ? v : it->second;  // 常量/undef 原样保留
    };
    for (auto& [orig, cl] : clones)
      for (Value* v : orig->operands()) cl->addOperand(mapV(v));

    // 3. ret 改为跳到 split，收集返回值
    std::vector<std::pair<Value*, BasicBlock*>> rets;
    for (auto& [orig, cl] : clones) {
      if (cl->op() != Op::Ret) continue;
      BasicBlock* rb = cl->parent();
      rets.push_back({cl->operand(0), rb});
      rb->erase(cl);
      auto br = std::make_unique<Instruction>(Op::Br);
      br->blocks = {split};
      rb->append(std::move(br));
    }
    Value* result = f.getUndef();
    if (rets.size() == 1) {
      result = rets[0].first;
    } else if (rets.size() > 1) {
      auto phi = std::make_unique<Instruction>(Op::Phi, call->name);
      for (auto& [v, b] : rets) phi->addIncoming(v, b);
      result = split->insertAfterPhis(std::move(phi));
    }

    // 4. 用返回值替换调用，原块跳到克隆的入口
    call->replaceAllUsesWith(result);
    bb->erase(call);
    auto br = std::make_unique<Instruction>(Op::Br);
    br->blocks = {bmap.at(g->entry())};
    bb->append(std::move(br));
  }

  size_t threshold_;
};

}  // namespace

std::unique_ptr<FunctionPass> createInlinerPass(size_t threshold) { return std::make_unique<Inliner>(threshold); }

}  // namespace moc
