// LICM：循环不变量外提（Loop Invariant Code Motion）。
//
// 从内到外处理每个循环：若一条纯运算的所有操作数都在循环外定义（或已被外提），
// 它在每次迭代中计算出的值都相同，可以移到 preheader 只算一次。
#include "loops.h"
#include "passes.h"

namespace moc {

namespace {

// 外提到 preheader 后，即使循环一次都不执行，指令也会执行，所以必须"不会出错"。
// 除法/取余只有在除数是非零常量时才安全（也排除 INT64_MIN / -1 之外无陷阱）。
bool safeToSpeculate(const Instruction* i) {
  if (i->op() == Op::Div || i->op() == Op::Rem) {
    Value* d = i->operand(1);
    return d->isConstant() && static_cast<Constant*>(d)->value != 0;
  }
  return isPureOp(i->op());
}

class LICM : public FunctionPass {
 public:
  const char* name() const override { return "licm"; }

  bool run(Function& f) override {
    bool changed = false;
    // 每处理一个循环都可能新建 preheader，从而改变 CFG，因此每轮重建分析。
    size_t idx = 0;
    while (true) {
      DominatorTree dt(f);
      LoopInfo li(f, dt);
      if (idx >= li.loops().size()) break;
      Loop* loop = li.loops()[idx++];
      BasicBlock* pre = loop->preheader();
      if (!pre) {
        ensurePreheader(f, *loop);
        changed = true;
        --idx;  // 重建分析后再处理同一个循环
        continue;
      }
      changed |= hoist(*loop, pre, dt);
    }
    return changed;
  }

 private:
  static bool isInvariant(const Value* v, const Loop& loop) {
    if (!v->isInstruction()) return true;
    return !loop.contains(static_cast<const Instruction*>(v)->parent());
  }

  static bool hoist(Loop& loop, BasicBlock* pre, const DominatorTree& dt) {
    bool changed = false, progress = true;
    while (progress) {
      progress = false;
      // 按 RPO 遍历循环体，保证外提顺序满足"定义在使用之前"
      for (BasicBlock* b : dt.rpo()) {
        if (!loop.contains(b)) continue;
        for (Instruction* i : b->instList()) {
          if (!safeToSpeculate(i)) continue;
          bool inv = true;
          for (Value* v : i->operands()) inv &= isInvariant(v, loop);
          if (!inv) continue;
          pre->insertBeforeTerminator(b->remove(i));
          changed = progress = true;
        }
      }
    }
    return changed;
  }
};

}  // namespace

std::unique_ptr<FunctionPass> createLICMPass() { return std::make_unique<LICM>(); }

}  // namespace moc
