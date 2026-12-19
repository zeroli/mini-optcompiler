# mini-optcompiler

一个用于学习现代优化编译器中端构造的小型项目（C++17）。

自定义一套 SSA 形式的 IR，并在其上逐个实现经典的分析与优化：
支配树、mem2reg、常量折叠、DCE、SCCP、GVN、SimplifyCFG、LICM、InstCombine、内联……

* 总体计划：[docs/00-plan.md](docs/00-plan.md)
* 每个 commit 对应 `docs/` 下的一篇设计文档。

## 构建

```
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## 使用

```
build/optc -O2 -run main 100 7 examples/loop.ir   # 打印优化后的 IR，并对比执行结果与步数
build/optc -O3 -run main 7 examples/loops.ir       # -O3：追加循环优化阶段
build/optc -passes=mem2reg,sccp,dce -print-after-all examples/fold.ir
```

## 文档目录

| 步骤 | 文档 |
|---|---|
| 0 | [计划](docs/00-plan.md) |
| 1–3 | IR / 解析器 / 解释器 |
| 4 | 支配树 |
| 5 | PassManager + mem2reg |
| 6 | 常量折叠 + DCE |
| 7 | [SCCP](docs/07-sccp.md) |
| 8 | [GVN](docs/08-gvn.md) |
| 9–11 | SimplifyCFG / 循环分析 + LICM / InstCombine |
| 12 | [内联](docs/12-inline.md) |
| 13 | [流水线与 optc](docs/13-pipeline.md) |
| 14 | [LoopSimplify 与 LCSSA](docs/14-loop-simplify.md) |
| 15 | [归纳变量分析](docs/15-induction.md) |
| 16 | [循环旋转](docs/16-loop-rotate.md) |
| 17 | [IndVarSimplify](docs/17-indvars.md) |
| 18 | [强度削弱 LSR](docs/18-lsr.md) |
| 19 | [循环删除](docs/19-loop-deletion.md) |
| 20 | [循环外提判断 Unswitch](docs/20-unswitch.md) |
| 21 | [循环展开](docs/21-unroll.md) |
| 22 | [循环剥离](docs/22-peel.md) |
| 23 | [-O3 循环流水线](docs/23-loop-pipeline.md) |

所有文档都在 [docs/](docs/) 下。