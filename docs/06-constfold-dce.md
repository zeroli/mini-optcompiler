# 06 - 常量折叠与死代码消除

这是两个最基础、也最常被其它 pass "调用"的清理优化。

## 常量折叠（ConstFold）

规则很简单：

* 纯运算（二元/比较）的两个操作数都是常量 → 调用 `evalBinary` 求值，RAUW 为常量；
* phi 的所有入值相同（忽略对自身的引用）→ 替换为那个值（"平凡 phi"）。

### 工作表算法

折叠一条指令后，它的 users 可能也变得可折叠，所以把 users 放回工作表：

```
work = 所有指令
while work 非空:
  i = pop
  if (v = fold(i)):
    work += users(i)
    RAUW(i, v); erase(i)
```

这样一遍就能把 `add 2,3 → mul _,4 → sub _,1 → lt _,100` 整条链折叠完，
而不需要反复整遍扫描。工作表（worklist）是编译器中最常见的算法骨架，后面的
SCCP、InstCombine 都是同样的结构。

### 不折叠除零

`div 1, 0` 不折叠，保持原样留给运行时。折叠成任何值都不算错（UB），
但保持原样对调试更友好。

### 平凡 phi 与自引用

循环中的 `%p = phi [%x, entry], [%p, loop]` 去掉自引用后只剩 `%x`，所以 `%p ≡ %x`。
这种 phi 在 mem2reg 之后很常见（循环中从未修改的变量）。

## 死代码消除（DCE）

### 朴素做法的问题

"删除没有 users 且无副作用的指令"看起来就够了，但它无法处理**死环**：

```
loop:
  %d  = phi [0, entry], [%d1, loop]
  %d1 = add %d, 7          ; %d 与 %d1 互相使用，但都对结果没有贡献
```

### 标记-清除

反过来想：先假设一切都是死的，只有"有副作用"的指令（store、call、终结指令）
一定是活的；然后沿操作数传播"活"性：

```
live = { 有副作用的指令 }
work = live
while work 非空:
  i = pop
  for op in operands(i):
    if op 是指令 且 op ∉ live: live += op; push op
删除所有 ∉ live 的指令
```

删除时先对所有死指令 `dropAllOperands`，断开它们之间的引用，再逐一 erase，
这样 erase 的"无 users"检查不会误报。

### 进一步：激进的 DCE（ADCE）

本实现把所有分支都视为活的。LLVM 的 ADCE 还会利用**控制依赖**（后支配边界）
判断分支是否有用，从而删除整段无用的控制流。可作为扩展练习。

## 组合效果

```
mem2reg → constfold → dce
```

可以把 `store 6; store 7; load; load; mul` 这样的代码直接变成 `ret 42`。
这展示了 pass 组合的威力：每个 pass 只做一件简单的事。
