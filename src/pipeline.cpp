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

void buildLoopPipeline(PassManager& pm) {
  // 循环优化阶段（只运行一次，避免外提判断/展开在不动点迭代中反复复制代码）：
  //   rotate 产生底部判断的形状（循环次数分析的前提）；licm/unswitch 外提不变的值与分支；
  //   indvars 把出口值换成闭式 → loop-deletion 删除空转的循环；
  //   peel 消除首次迭代特例；unroll 展开小循环。
  for (const char* n : {"loop-rotate", "licm", "loop-unswitch", "indvars", "loop-deletion", "loop-peel",
                        "loop-unroll"})
    pm.add(createPassByName(n));
}

void buildCleanupPipeline(PassManager& pm) {
  // 展开/剥离/外提后的清理：常量传播折叠每份副本中的归纳变量，合并直线块，消除冗余。
  for (const char* n : {"sccp", "instcombine", "simplifycfg", "gvn", "licm", "dce", "simplifycfg"})
    pm.add(createPassByName(n));
}

void optimizeModule(Module& m, int level, bool verifyEach, std::ostream* printAfterEach) {
  auto config = [&](PassManager& pm) {
    pm.setVerifyEach(verifyEach);
    if (printAfterEach) pm.setPrintAfterEach(printAfterEach);
  };
  PassManager pm;
  config(pm);
  buildPipeline(pm, level);
  if (level <= 1) {
    pm.run(m);
    return;
  }
  pm.runToFixpoint(m, 8);
  if (level >= 3) {
    PassManager loops;
    config(loops);
    buildLoopPipeline(loops);
    loops.run(m);
    PassManager cleanup;
    config(cleanup);
    buildCleanupPipeline(cleanup);
    cleanup.runToFixpoint(m, 8);
  }
}

}  // namespace moc