# 13 - 优化流水线与 optc 驱动

## 为什么需要"流水线"

单个 pass 只做一件事，优化效果来自**组合与顺序**。每个 pass 都会给别的 pass 创造机会：

| 前一个 pass | 为后续创造的机会 |
|---|---|
| inline | 实参变常量，被调函数体对 SCCP/GVN 可见 |
| mem2reg | load/store 变成 SSA 值，几乎所有标量优化的前提 |
| sccp | 常量条件 → 死分支，交给 simplifycfg 删除 |
| instcombine | 规范化（常量放右边、`mul x,4`→`shl x,2`），让 GVN 识别更多等价 |
| gvn | 删冗余计算，循环体变小 |
| licm | 把不变量移到 preheader |
| dce / simplifycfg | 收尾清理 |

## 优化级别（src/pipeline.cpp）

* `-O0`：不做任何变换；
* `-O1`：`mem2reg, constfold, simplifycfg, dce`，一次性运行——便宜的基础清理；
* `-O2`：`inline, mem2reg, sccp, instcombine, simplifycfg, gvn, licm, instcombine, dce, simplifycfg`，
  用 `runToFixpoint` 反复运行，直到 IR 不再变化（最多 8 轮）。

迭代到不动点是最简单的"阶段顺序问题（phase ordering）"的解法：一轮中靠后的 pass
创造的机会由下一轮靠前的 pass 利用。LLVM 的新 PassManager 则更精细地组织为
CGSCC 流水线（按调用图自底向上，对每个函数跑函数级流水线）+ 循环流水线。

## optc

```
optc [-O0|-O1|-O2] [-passes=a,b,c] [-print-after-all] [-verify] [-run fn args...] input.ir
```

`-run` 会在优化前后各解释执行一次，打印结果和执行步数，结果不一致则返回 1，
这是一个小型的"翻译校验"（translation validation）工具。

## 示例

`examples/loop.ir`（前端风格代码，n=100,k=7）：

```
-O1: steps 2310 -> 1806
-O2: steps 2310 -> 1007
```

-O2 之后：`scale` 被内联；两次调用的结果由 GVN 合并为一个 `%y`，并被 LICM 提到循环外；
`mul %i,4` 变成 `shl`；`eq 0,1` 的调试分支被 SCCP+SimplifyCFG 删除；`+0` 被 InstCombine 删除。

`examples/fold.ir`：内联 + SCCP 把整个 `main` 折叠为 `ret 9`（10 步 → 1 步）。

## 测试

`tests/test_pipeline.cpp` 对 -O0/-O1/-O2 做差分执行（多组输入下结果与原程序一致），
并检查 -O2 的步数少于 -O1、整程序常量折叠等端到端效果。