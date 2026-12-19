# 第 23 步：-O3 循环优化流水线

## 目标

把第 14–22 步的循环 pass 组装成 `-O3`，并验证它们互相配合后的整体效果。

```
-O3 = -O2 标量流水线（迭代到不动点）
    → 循环阶段（只跑一次）：loop-rotate, licm, loop-unswitch, indvars, loop-deletion, loop-peel, loop-unroll
    → 清理阶段（迭代到不动点）：sccp, instcombine, simplifycfg, gvn, licm, dce, simplifycfg
```

实现见 `src/pipeline.cpp` 的 `buildLoopPipeline` / `buildCleanupPipeline` / `optimizeModule`；`optc` 新增 `-O3` 选项。

## 顺序的理由

| 位置 | pass | 原因 |
|---|---|---|
| 1 | -O2 | 先内联、mem2reg、常量传播：循环 pass 需要 SSA 形式与尽量化简的循环体 |
| 2 | loop-rotate | 变成 do-while 形状：只有 latch 退出，这是循环次数分析（第 15 步）的前提 |
| 3 | licm | 旋转后有了 guard 保护的 preheader，外提更彻底 |
| 4 | loop-unswitch | 把不变条件提到循环外，两份循环体都变成无分支的直线代码，利于后续展开 |
| 5 | indvars | 用闭式替换出口值，循环内的值不再被外部使用 |
| 6 | loop-deletion | 上一步之后，“只为算出口值”的循环就没有可观察效果，可以整体删除 |
| 7 | loop-peel | 剥掉首次迭代特例，使 phi 变成不变量 |
| 8 | loop-unroll | 放在最后：前面各步都在缩小循环体，展开的代价估计更准确 |
| 9 | 清理 | 展开后每份副本里的归纳变量都是常数，SCCP/InstCombine 折叠，SimplifyCFG 合并直线块 |

LSR 没有放进默认流水线：在本项目解释器的代价模型里 `mul` 与 `add` 步数相同，LSR 引入额外的 phi 反而让步数增加；真实编译器里它通常紧挨后端运行（LLVM 在 CodeGenPrepare 之前）。可以用 `-passes=...,lsr` 手动使用。

### 为什么循环阶段只跑一次

unswitch、peel、unroll 都会**复制代码**。如果放进不动点迭代，每轮都可能再复制一次，代码会指数增长；LLVM 同样只在流水线的固定位置调用它们各一次，并用阈值控制规模。

## 效果

`examples/loops.ir`（常数循环、不变条件、首次迭代特例、步长乘法四种模式）：

```
optc -O2 -run main 7 examples/loops.ir   ; steps: 278 -> 246
optc -O3 -run main 7 examples/loops.ir   ; steps: 278 -> 149
```

`sum(10)` 完全展开后被折叠为常数 45；只计算出口值的计数循环被 indvars + loop-deletion 删除。

## 测试

`tests/test_loop_pipeline.cpp`：
* 多组输入下 -O2/-O3 与原程序差分执行一致，且 -O3 步数少于 -O2；
* 常数次循环在 -O3 下变成单个基本块、无 phi、返回 45；
* 次数为 1000 的纯计数循环（太大不展开）被删除，结果为闭式值；
* -O3 输出可以再次解析并通过校验。

## 局限与未实现的循环优化

* 循环次数只支持与常数比较（第 15 步）；与参数 `%n` 比较的循环无法删除或完全展开。
* 下列经典优化依赖**数组/内存访问与依赖分析**，而本项目的 IR 只有标量 `alloca`，所以没有实现：
  * 循环融合（fusion）、分裂（distribution）
  * 循环交换（interchange）、分块（tiling）
  * 向量化（loop vectorize / SLP）
  * 软件流水（software pipelining，属于后端）

若要继续扩展，需要先给 IR 增加指针运算/数组类型，再实现依赖分析（距离向量、GCD/Banerjee 测试）。
