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

所有文档都在 [docs/](docs/) 下。