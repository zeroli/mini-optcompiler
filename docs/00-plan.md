# mini-optcompiler 总体计划

本项目的目标是**学习现代优化编译器的中端（middle-end）是如何搭建起来的**。
我们不关心前端（词法/语法分析某种高级语言）和后端（寄存器分配、指令选择），
而是聚焦于：

1. 一个自定义的、类 LLVM 的 SSA 形式中间表示（IR）；
2. 围绕 IR 的基础设施：构建器、打印器、解析器、校验器、解释器；
3. 分析（Analysis）：CFG、支配树、支配边界、循环信息；
4. 变换（Transform / Pass）：一个个经典的优化算法；
5. Pass 管理器与优化流水线（-O0 / -O1 / -O2）。

## IR 设计要点

* 只有一种类型：`i64`。指针也是 `i64`（由 `alloca` 产生的"地址"）。
* 函数由基本块组成，每个基本块以且仅以一条终结指令（`br`/`condbr`/`ret`）结尾。
* 前端风格的代码用 `alloca/load/store` 表达局部变量（非 SSA），
  由 `mem2reg` 提升为真正的 SSA（带 `phi`）。
* 文本格式示例：

```
func @max(%a, %b) {
entry:
  %c = gt %a, %b
  condbr %c, L1, L2
L1:
  ret %a
L2:
  ret %b
}
```

## 提交计划（一个特性一个 commit，每个 commit 一篇文档）

| # | 特性 | 文档 |
|---|------|------|
| 1 | IR 核心数据结构、IRBuilder、打印器、结构校验器、测试框架 | docs/01-ir.md |
| 2 | 文本 IR 解析器 | docs/02-parser.md |
| 3 | 解释器（用于验证优化前后语义一致，并统计执行步数） | docs/03-interpreter.md |
| 4 | CFG 分析、支配树（Cooper-Harvey-Kennedy）、支配边界、SSA 校验 | docs/04-dominators.md |
| 5 | Pass 管理器 + mem2reg（SSA 构造：phi 插入 + 重命名） | docs/05-mem2reg.md |
| 6 | 常量折叠（ConstFold）+ 死代码消除（DCE, mark-sweep） | docs/06-constfold-dce.md |
| 7 | 稀疏条件常量传播（SCCP） | docs/07-sccp.md |
| 8 | 全局值编号（GVN，基于支配树的作用域哈希） | docs/08-gvn.md |
| 9 | CFG 化简（SimplifyCFG） | docs/09-simplifycfg.md |
| 10 | 循环分析（自然循环）+ 循环不变量外提（LICM） | docs/10-licm.md |
| 11 | 指令合并/窥孔优化（InstCombine，含强度削减） | docs/11-instcombine.md |
| 12 | 函数内联（Inliner） | docs/12-inline.md |
| 13 | 优化流水线、命令行驱动 `optc`、端到端测试 | docs/13-pipeline.md |

## 第二阶段：循环优化专题

| # | 特性 | 文档 |
|---|------|------|
| 14 | 循环规范形式：LoopSimplify（preheader/唯一 latch/专用出口）+ LCSSA | docs/14-loop-simplify.md |
| 15 | 归纳变量分析（仿射递推 {start,+,step}）与循环次数计算（简化版 SCEV） | docs/15-induction.md |
| 16 | 循环旋转（while → 带守卫的 do-while） | docs/16-loop-rotate.md |
| 17 | 归纳变量化简：出口值替换（IndVarSimplify） | docs/17-indvars.md |
| 18 | 循环强度削减（LSR：`i*c` → 新归纳变量） | docs/18-lsr.md |
| 19 | 循环删除（Loop Deletion） | docs/19-loop-deletion.md |
| 20 | 循环外提判断（Loop Unswitching） | docs/20-unswitch.md |
| 21 | 循环展开（完全展开 + 部分展开） | docs/21-unroll.md |
| 22 | 循环剥离（Loop Peeling） | docs/22-peel.md |
| 23 | -O3 循环优化流水线与端到端测试 | docs/23-loop-pipeline.md |

## 目录结构

```
src/            IR 与分析
src/passes/     各优化 pass
tests/          单元测试（每个模块一个可执行文件，由 ctest 驱动）
examples/       示例 .ir 程序
docs/           每个 commit 对应的中文设计文档
```

## 构建与测试

```
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```
