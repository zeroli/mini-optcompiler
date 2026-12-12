#include "pass.h"

#include <stdexcept>

#include "dominators.h"

namespace moc {

bool PassManager::run(Module& m) {
  bool changed = false;
  for (auto& p : passes_) {
    for (auto& f : m.functions()) {
      if (f->blocks().empty()) continue;
      changed |= p->run(*f);
      if (verify_) {
        auto errs = verifyFunction(*f);
        if (errs.empty()) errs = verifySSA(*f);
        if (!errs.empty())
          throw std::runtime_error(std::string("IR invalid after pass ") + p->name() + ": " + errs.front() +
                                   "\n" + toString(*f));
      }
    }
    if (print_) {
      *print_ << "; *** IR after " << p->name() << " ***\n";
      printModule(*print_, m);
    }
  }
  return changed;
}

bool PassManager::runToFixpoint(Module& m, int maxIters) {
  bool any = false;
  for (int i = 0; i < maxIters; ++i) {
    if (!run(m)) break;
    any = true;
  }
  return any;
}

}  // namespace moc
