#include "pipeline.h"

#include "passes.h"

namespace moc {

std::unique_ptr<FunctionPass> createPassByName(const std::string& n) {
  if (n == "mem2reg") return createMem2RegPass();
  if (n == "constfold") return createConstFoldPass();
  if (n == "dce") return createDCEPass();
  if (n == "sccp") return createSCCPPass();
  if (n == "gvn") return createGVNPass();
  if (n == "simplifycfg") return createSimplifyCFGPass();
  if (n == "licm") return createLICMPass();
  if (n == "instcombine") return createInstCombinePass();
  if (n == "inline") return createInlinerPass();
  if (n == "loop-simplify") return createLoopSimplifyPass();
  if (n == "loop-rotate") return createLoopRotatePass();
  if (n == "indvars") return createIndVarSimplifyPass();
  if (n == "lsr") return createLoopStrengthReducePass();
  if (n == "loop-deletion") return createLoopDeletionPass();
  if (n == "loop-unswitch") return createLoopUnswitchPass();
  if (n == "loop-unroll") return createLoopUnrollPass();
  if (n == "loop-peel") return createLoopPeelPass();
  return nullptr;
}

std::vector<std::string> availablePasses() {
  return {"mem2reg", "constfold", "dce", "sccp", "gvn", "simplifycfg", "licm", "instcombine", "inline",
          "loop-simplify", "loop-rotate", "indvars", "lsr", "loop-deletion", "loop-unswitch", "loop-unroll", "loop-peel"};
}

void buildPipeline(PassManager& pm, int level) {
  if (level <= 0) return;
  if (level == 1) {
    for (const char* n : {"mem2reg", "constfold", "simplifycfg", "dce"}) pm.add(createPassByName(n));
    return;
  }
  // 顺序的考虑：
  //   inline 先暴露跨函数机会；mem2reg 建立 SSA；
  //   sccp/instcombine 化简常量与代数；simplifycfg 清理分支；
  //   gvn 消除冗余；licm 外提不变量；最后 dce + simplifycfg 收尾。
  for (const char* n : {"inline", "mem2reg", "sccp", "instcombine", "simplifycfg", "gvn", "licm", "instcombine",
                        "dce", "simplifycfg"})
    pm.add(createPassByName(n));
}

void optimizeModule(Module& m, int level, bool verifyEach) {
  PassManager pm;
  pm.setVerifyEach(verifyEach);
  buildPipeline(pm, level);
  if (level >= 2)
    pm.runToFixpoint(m, 8);
  else
    pm.run(m);
}

}  // namespace moc
