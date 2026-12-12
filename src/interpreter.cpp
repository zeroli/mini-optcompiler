#include "interpreter.h"

#include <string>
#include <unordered_map>

namespace moc {

int64_t Interpreter::run(const std::string& fn, const std::vector<int64_t>& args) {
  const Function* f = m_.getFunction(fn);
  if (!f) throw InterpError("no such function @" + fn);
  return run(f, args);
}

int64_t Interpreter::run(const Function* f, const std::vector<int64_t>& args) { return exec(f, args, 0); }

int64_t Interpreter::exec(const Function* f, const std::vector<int64_t>& args, int depth) {
  if (depth > 1000) throw InterpError("recursion too deep");
  if (args.size() != f->args().size()) throw InterpError("wrong argument count for @" + f->name);
  if (!f->entry()) throw InterpError("function @" + f->name + " has no body");

  std::unordered_map<const Value*, int64_t> regs;
  for (size_t i = 0; i < args.size(); ++i) regs[f->arg(i)] = args[i];

  auto get = [&](const Value* v) -> int64_t {
    if (v->isConstant()) return static_cast<const Constant*>(v)->value;
    if (v->isUndef()) return 0;
    auto it = regs.find(v);
    if (it == regs.end()) throw InterpError("use of value before definition in @" + f->name);
    return it->second;
  };
  auto addr = [&](int64_t a) -> int64_t& {
    if (a <= 0 || static_cast<uint64_t>(a) > memory_.size()) throw InterpError("invalid memory address");
    return memory_[static_cast<size_t>(a - 1)];
  };

  const BasicBlock* prev = nullptr;
  const BasicBlock* bb = f->entry();
  while (true) {
    const auto& insts = bb->insts();
    size_t idx = 0;
    // phi 的语义是"在块入口同时赋值"：先全部读取，再统一写入，
    // 否则 phi 之间互相引用（如交换两个变量）会出错。
    std::vector<std::pair<const Instruction*, int64_t>> phiVals;
    for (; idx < insts.size() && insts[idx]->op() == Op::Phi; ++idx) {
      const Value* in = insts[idx]->incomingValueFor(prev);
      if (!in) throw InterpError("phi has no incoming value for predecessor in block " + bb->name);
      phiVals.push_back({insts[idx].get(), get(in)});
    }
    for (auto& pv : phiVals) regs[pv.first] = pv.second;
    steps_ += phiVals.size();

    const BasicBlock* nextBB = nullptr;
    for (; idx < insts.size(); ++idx) {
      const Instruction* i = insts[idx].get();
      if (++steps_ > maxSteps_) throw InterpError("step limit exceeded");
      Op op = i->op();
      if (isBinaryOp(op) || isCompareOp(op)) {
        auto r = evalBinary(op, get(i->operand(0)), get(i->operand(1)));
        if (!r) throw InterpError("division by zero");
        regs[i] = *r;
        continue;
      }
      switch (op) {
        case Op::Alloca:
          memory_.push_back(0);
          regs[i] = static_cast<int64_t>(memory_.size());
          break;
        case Op::Load:
          regs[i] = addr(get(i->operand(0)));
          break;
        case Op::Store:
          addr(get(i->operand(0))) = get(i->operand(1));
          break;
        case Op::Call: {
          std::vector<int64_t> a;
          for (const Value* v : i->operands()) a.push_back(get(v));
          regs[i] = exec(i->callee, a, depth + 1);
          break;
        }
        case Op::Br:
          nextBB = i->blocks[0];
          break;
        case Op::CondBr:
          nextBB = get(i->operand(0)) != 0 ? i->blocks[0] : i->blocks[1];
          break;
        case Op::Ret:
          return get(i->operand(0));
        case Op::Phi:
          throw InterpError("phi in the middle of block " + bb->name);
        default:
          throw InterpError(std::string("unsupported opcode ") + opName(op));
      }
    }
    if (!nextBB) throw InterpError("block " + bb->name + " fell through without terminator");
    prev = bb;
    bb = nextBB;
  }
}

}  // namespace moc
