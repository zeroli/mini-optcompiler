# 16 - 循环旋转（Loop Rotation）

## 动机

前端生成的 `while (c) { body }` 是"顶部判断"的形状：

```
P:  br H
H:  %i = phi ...; %c = lt %i, %n; condbr %c, B, E     ← header 既是入口也是出口
B:  ...; br H                                         ← latch 无条件跳回
```

旋转为"守卫 + do-while"：

```
P:  %c.guard = lt %i0, %n; condbr %c.guard, B, E      ← 守卫：一次都不执行时直接跳出
B:  %i = phi [%i0, P], [%i.next, L]                   ← 新 header
    ...
L:  %c.rot = lt %i.next, %n; condbr %c.rot, B, E      ← 底部判断，latch 是唯一出口
```

好处：

1. **形状统一**：latch 成为唯一出口块，第 15 步的循环次数分析、后续的展开/剥离都只处理这种形状；
2. **少一条跳转**：每次迭代省一条无条件 `br`；
3. **LICM 更安全**：守卫保证循环体至少执行一次，外提有副作用风险的代码（如 load）更容易证明安全。

## 算法（src/passes/loop_rotate.cpp）

前提：规范形式（第 14 步），header H 以 `condbr` 结尾且恰好一个后继在循环外（E），
另一个后继 B 只有 H 一个前驱；latch L 以 `br H` 结尾；header 不超过 16 条指令（复制代价）。

1. **复制 header 两份**：
   * 复制到 preheader P 末尾，H 的 phi 替换为它们的**初值**（来自 P 的入值）；
   * 复制到 latch L 末尾，H 的 phi 替换为它们的**迭代值**（来自 L 的入值）；
   * P、L 的终结指令都改为 `condbr 副本条件, B, E`。
2. **出口 phi**：E 中来自 H 的入边 `[v, H]` 拆成 `[v 的 P 副本, P]` 和 `[v 的 L 副本, L]`。
3. **新 header 的 phi**：H 中定义的值 v 若在循环其它部分使用，在 B 中建
   `phi [v 的 P 副本, P], [v 的 L 副本, L]` 并替换这些使用。
4. 删除 H（它已没有前驱）。
5. 再运行 `simplifyLoops` 恢复规范形式（P 现在有两个后继，需要新的 preheader；E 需要专用出口）。

### 一个微妙之处：L 副本中的 phi

H 的 phi `%i = [%i0, P], [%i.next, L]` 在 L 副本中映射为 `%i.next`，
而不是 `%i.next` 在 L 中的副本——L 副本计算的是"下一次迭代的 header"，
它看到的 `%i` 就是本次迭代算出的 `%i.next`。

### 为什么需要 LCSSA

若循环外有普通指令直接使用 H 中的值，旋转后这个值有两个来源（P 副本或 L 副本），
需要在汇合点插 phi。LCSSA 保证外部使用只会是出口块的 phi，第 2 步处理它即可。

## 测试（tests/test_loop_rotate.cpp）

* while 循环旋转后 latch 是唯一出口块，原 header 被删除，执行步数减少；
* 旋转前算不出循环次数，旋转后算出 10；
* header 中的值同时在循环体和出口使用；
* 两层嵌套循环都被旋转；
* 所有用例都与原程序做差分执行，包括 n <= 0（守卫直接跳出）的情况。