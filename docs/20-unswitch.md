# 20 - 循环外提判断（Loop Unswitching）

## 思想

```c
for (i = 0; i < n; ++i) { if (flag) s += i; else s -= i; }
```

`flag` 在循环中不变，每次迭代都判断一次是浪费。把判断提到循环外，复制出两个循环：

```c
if (flag) for (i = 0; i < n; ++i) s += i;
else      for (i = 0; i < n; ++i) s -= i;
```

LICM 外提的是**值**（指令），unswitching 外提的是**控制流**（分支）。代价是循环体复制一份，
收益是每次迭代少一次判断，且每个版本的循环体更简单（分支消失后基本块可合并，
更容易展开、向量化）。

## 算法（src/passes/loop_unswitch.cpp）

对规范形式的循环，找一个条件循环不变（且不是常数）的 `condbr`（位于块 bb，目标 T/F）：

1. **复制整个循环**（`cloneBlocks`，名字加 `.us`），得到副本 L'；
2. **修补出口**：出口块 phi 中每条来自循环块 X 的入边 `[v, X]`，加上 `[v', X']`
   （`addExitIncomingsForClone`，LCSSA 保证外部使用只有这些 phi）；
3. 原循环中 bb 改为 `br T`，副本中 bb' 改为 `br F'`；
4. preheader 改为 `condbr cond, header, header'`。副本 header 的 phi 入边仍写着 preheader，
   复制时循环外的块不映射，所以无需修改；
5. 删除两个版本中变得不可达的块，重新规范化。

循环中每个不变分支都会触发一次外提，k 个独立条件会产生 2^k 个版本（测试中 2 个条件 → 4 个循环）。

## 新增基础设施：块克隆（src/loop_utils.cpp）

`cloneBlocks(blocks, suffix, vmap, bmap)` 是循环展开、剥离、外提的公共基础：

* 分两遍：先为所有指令建"外壳"并登记映射，再填操作数——phi 可能引用后面才定义的值；
* 操作数/块引用在映射表中就替换为副本，否则保持原样（循环外的值、出口块）；
* **预先放入 vmap 的指令不复制**：展开/剥离时用它"丢弃" header phi，直接指定其值。

## 代价控制

* 循环指令数 <= 60（`maxLoopSize`）；
* 每个函数最多外提 4 次（每次都使代码翻倍）。

LLVM 的 SimpleLoopUnswitch 还区分 **trivial unswitch**：当分支一边直接离开循环时，
无需复制循环，只要把判断移到 preheader，这种情况总是有利的。

## 测试（tests/test_loop_unswitch.cpp）

* 一个不变条件 → 2 个循环，循环内不再有不变分支，flag 取 0/1 都与原程序一致，步数减少；
* 两个不变条件 → 4 个循环，四种组合全部做差分执行；
* 条件依赖归纳变量（`i % 2`）：不外提；
* 超过大小限制：不外提。