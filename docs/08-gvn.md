# 08 - 全局值编号（GVN）

## 目标

消除冗余计算：如果 `%y = add %a, %b` 之前在**所有路径上**都已经算过 `%x = add %a, %b`，
就用 `%x` 替换 `%y`。局部版本叫 CSE（公共子表达式消除），GVN 把它推广到整个函数。

## 为什么沿支配树

"所有路径上都已算过" 恰好就是 "定义所在块支配当前块"。因此：

```
walk(b):
  for i in b:
    k = key(i)
    if k in table: RAUW(i, table[k]); 删除 i
    else: table[k] = i; 记录 k
  for c in domChildren(b): walk(c)
  撤销本块加入的所有 k          ; 作用域哈希表（scoped hash table）
```

离开子树时撤销，保证兄弟分支（互不支配）之间不会互相替换——
否则会产生"定义不支配使用"的非法 SSA。

## 表达式键与规范化

键 = (操作码, 操作数指针)。由于 SSA 中每个值只定义一次，"操作数指针相同"即"值相同"。
为了让更多等价表达式命中，先做规范化：

* 交换律运算（add/mul/and/or/xor/eq/ne）按指针地址排序操作数；
* `gt a, b` 改写为 `lt b, a`，`ge` 改写为 `le`；
* phi：键包含所在块与 (来源块, 入值) 对，入边**按来源块排序**，
  所以书写顺序不同的等价 phi 也能合并。

只对纯运算与 phi 编号；load/store/call 涉及内存或副作用，需要别名分析/内存 SSA，
这里不处理（LLVM 的 GVN 借助 MemoryDependence/MemorySSA 才能处理 load）。

## 局限与扩展

* 这是"基于支配树的哈希值编号"，是悲观算法：循环中两个本质等价的 phi 环
  （如两个同样递增的归纳变量）无法识别。乐观的 GVN（Alpern-Wegman-Zadeck / SCC-based）
  或 NewGVN 可以做到。
* 不做部分冗余消除（PRE）：只在一条路径上冗余的表达式不会被消除。
* 结合 InstCombine 的代数化简，常能暴露更多冗余。
