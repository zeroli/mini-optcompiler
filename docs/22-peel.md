# 22 - 循环剥离（Loop Peeling）

## 思想

把循环的**第一次迭代**单独复制一份放在循环前面：

```c
x = init;                                 x = init;
for (i = 0; i < n; ++i) {                 { i = 0; s += x*i; x = 5; }          // 剥出的第一次迭代
  s += x * i;                     ==>     for (i = 1; i < n; ++i) { s += 5*i; }  // x 恒为 5
  x = 5;
}
```

剥离本身不减少工作量，它的价值在于**让剩下的循环更规整**：
第一次迭代的"特殊情况"被移出后，循环中的 phi 变成平凡的，常量传播、InstCombine、
强度削减、向量化等都能继续进行。

常见的使用场景：

* 只在第一次迭代取初值的变量（上例；也包括"上一次迭代的值" prev 的初始化）；
* 第一次迭代需要特判的分支（`if (i == 0)`）；
* 向量化前剥离若干次迭代使数组访问对齐。

## 何时剥离

header phi `p = [init, preheader], [next, latch]` 中，`next` 是循环不变量且 `next != init`：
说明 p 只有第一次迭代不同。（LLVM 的 LoopPeel 还会根据 profile 中的平均次数、
"若干次迭代后条件变为不变"等更多信息决定剥离几次。）

## 算法（src/passes/loop_peel.cpp）

与展开（第 21 步）共用 `cloneBlocks`：

1. 复制整个循环体（后缀 `.peel`），header phi 不复制，直接映射为**初值**；
2. 剥出部分的 latch 原本跳回自己的 header 副本，改为跳到**原循环 header**；
3. 出口 phi 补上来自剥出部分各出口块的入边（`addExitIncomingsForClone`，支持多出口）；
4. 原 header phi 的初值入边 `[init, preheader]` 改为 `[剥出部分算出的 next, 剥出 latch]`；
5. preheader 改为跳到剥出部分。

剥离后再运行 constfold/InstCombine：原 header 中的 `prev = [5, h.peel], [5, h]` 变为平凡 phi，
`mul prev, i` 变为 `mul 5, i`（进而可被强度削减）。

剥离与展开的关系：剥离 1 次 ≈ 在循环**前面**展开 1 份（且不要求知道循环次数）；
展开是在循环**内部**复制。

## 测试（tests/test_loop_peel.cpp）

* `prev` 只在第一次迭代为参数 %init：剥离 + 化简后剩余循环不再引用 %init，header 少一个 phi；
  n = 1、n <= 0 等边界与原程序一致；
* 没有"首次迭代特殊"的 phi：不剥离；
* 有两个出口（提前 break 与正常结束）的循环：剥离后在各种 break 位置下行为一致。