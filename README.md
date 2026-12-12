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
