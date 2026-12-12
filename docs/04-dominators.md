# 04 - CFG 分析与支配树

几乎所有全局优化都建立在**支配关系**之上：

* mem2reg 用支配边界决定 phi 放在哪里；
* GVN 沿支配树遍历，复用"一定已经算过"的表达式；
* 循环识别依赖回边定义：`t -> h` 且 `h` 支配 `t`；
* SSA 正确性本身就是"定义支配使用"。

## 定义

* **a 支配 b**：从入口到 b 的每条路径都经过 a（自反）。
* **直接支配者 idom(b)**：b 的严格支配者中离 b 最近的那个。所有 idom 边构成**支配树**。
* **支配边界 DF(a)**：满足"a 支配 b 的某个前驱，但 a 不严格支配 b"的所有块 b。
  直观上：a 的支配"势力范围"在 DF(a) 处结束，那里会与其它路径汇合。

## 逆后序 RPO

对 CFG 做 DFS，按后序记录再反转。性质：除回边外，每条边都从 RPO 序号小的块
指向序号大的块。数据流分析按 RPO 迭代收敛最快。实现用显式栈避免递归过深。

## Cooper-Harvey-Kennedy 算法

论文 *A Simple, Fast Dominance Algorithm* (2001)：

```
idom[entry] = entry
repeat until 不变:
  for b in RPO (除 entry):
    new = b 的第一个已处理前驱
    for 其余已处理的前驱 p: new = intersect(p, new)
    idom[b] = new

intersect(a, b):            // 用 RPO 序号比较，沿 idom 链往上走
  while a != b:
    while a > b: a = idom[a]
    while b > a: b = idom[b]
```

比 Lengauer-Tarjan 简单得多，对实际程序通常 2~3 轮就收敛，LLVM 早期也用过类似方案。

## 支配边界

同一篇论文中的算法：对每个有 ≥2 个前驱的块 b，从每个前驱 p 出发，沿 idom 链往上走，
直到 idom(b)，途经的每个块的 DF 都加入 b。

## O(1) 支配查询

对支配树做一次 DFS，记录进入时间 `tin` 与离开时间 `tout`：

```
a 支配 b  <=>  tin[a] <= tin[b] && tout[b] <= tout[a]
```

## 指令级支配与 SSA 校验

`dominatesUse(def, user, k)`：

* 不同块：看块支配；
* 同一块：def 必须排在 user 之前；
* user 是 phi：第 k 个操作数的"使用点"是第 k 个来源前驱的**末尾**，
  所以只要求 def 所在块支配该前驱。这正是循环中 `%i = phi [..], [%i.next, loop]` 合法的原因。

`verifySSA` 对所有可达指令检查以上性质。之后每个 pass 的测试都会同时跑
`verifyFunction` 和 `verifySSA`。

## 删除不可达块

`removeUnreachableBlocks`：RPO 之外的块全部删除。删除时：

* 后继中的 phi 去掉来自死块的入边；
* 死块中的值若仍被使用（只可能被其它死块或 phi 使用），替换为 `undef`。
