# 17 - 归纳变量化简：出口值替换（IndVarSimplify）

## 思想

```c
s = 0; j = a;
for (i = 0; i < 100; ++i) { s += 3; j += 2; }
return s + j;
```

s、j 都是归纳变量（第 15 步）：`s = {0,+,3}`、`j = a + {0,+,2}`。循环次数 T = 100 已知，
所以离开循环时 `s = 300`、`j = a + 200`，完全可以在循环外**用闭式直接算出来**。
替换后循环的计算结果不再被使用，整个循环就成了死代码（第 19 步删除它）。

这就是 LLVM IndVarSimplify 中的 *exit value replacement*（也叫 "rewriteLoopExitValues"）。

## 算法（src/passes/indvars.cpp）

对每个规范形式的循环：

1. 用 `InductionInfo` 求循环次数 T（要求 latch 是唯一出口块——旋转后的形状）；
2. 出口块（专用出口，唯一前驱是 latch）中每个 LCSSA phi `[v, latch]`：
   若 v 是循环内的仿射值 `scale*base + offset + step*t`，离开循环时 t = T-1，
   在出口块中生成 `scale*base + (offset + step*(T-1))`，替换该 phi。

LCSSA 在这里再次发挥作用：所有"离开循环的值"都集中在出口 phi 上，找替换点非常容易。

示例（`optc -passes=loop-rotate,indvars,dce`）：

```
exit.loopexit:
  %t0 = add %a, 200            ; j 的出口值
  br exit
exit:
  %s.lcssa = phi [0, entry], [300, exit.loopexit]   ; s 的出口值
  %j.lcssa = phi [%a, entry], [%t0, exit.loopexit]
```

## 何时不能替换

* 循环次数未知（如边界是参数 `%n`）——LLVM 可以用符号表达式 `n-1` 等，本项目只支持常数；
* 值不是仿射的（如阶乘 `p = p * i`）；
* base 必须在出口处可用：base 是循环不变量，定义支配 preheader，因此也支配出口块。

## LLVM IndVarSimplify 的其它功能（未实现）

* **LFTR**（Linear Function Test Replace）：把退出条件改写为 `iv != 终值` 的规范形式；
* **IV 拓宽**：消除 32→64 位的符号扩展；
* **消除冗余 IV**：多个步长相同的 IV 合并为一个。

## 测试（tests/test_indvars.cpp）

* 求和循环：替换后循环体内的值在循环外没有任何使用，结果与原程序一致；
* 阶乘：非仿射的 `p` 保留 LCSSA phi，仿射的 `i` 被替换为常数 11；
* 符号循环次数：不做替换。