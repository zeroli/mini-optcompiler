// LoopSimplify + LCSSA：把循环变为规范形式，供后续循环变换使用。
#include "loop_utils.h"
#include "passes.h"

namespace moc {

namespace {

class LoopSimplify : public FunctionPass {
 public:
  const char* name() const override { return "loop-simplify"; }
  bool run(Function& f) override { return simplifyLoops(f); }
};

}  // namespace

std::unique_ptr<FunctionPass> createLoopSimplifyPass() { return std::make_unique<LoopSimplify>(); }

}  // namespace moc
