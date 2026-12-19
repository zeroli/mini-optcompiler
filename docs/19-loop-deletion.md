# 19 - 循环删除（Loop Deletion）

## 思想

DCE（第 6 步）只能删除结果没人用的**指令**，删不掉循环：循环的 phi 互相使用、
latch 的 `condbr` 是终结指令（有"副作用"）。Loop Deletion 把整个循环当作一个单位：

> 若循环 (1) 没有副作用，(2) 计算结果在循环外不被使用，(3) 一定会终止，
> 那么执行它与不执行它没有可观察的差别——让 preheader 直接跳到出口即可。

这类死循环很少是程序员写的，而是**其它优化的产物**。典型组合：

```
rotate → indvars（出口值换成闭式） → loop-deletion（循环只剩空转，删除）
```

`for (i=0;i<100;++i) { s+=3; j+=2; } return s+j;` 最终变为 `return a + 500;`，
执行步数从约 700 步降到个位数（见测试）。

## 三个条件（src/passes/loop_deletion.cpp）

1. **无副作用**：循环中没有 store / call / alloca / ret。
   load 与除法被视为无副作用（与 DCE 的约定一致：死的 load/div 可以删除）。
2. **结果不被使用**：利用 LCSSA，只需检查唯一出口块中的 phi——
   它们来自循环的入值必须是**同一个循环不变量**，删除后改为来自 preheader 的入边。
3. **一定终止**：本循环及所有子循环的循环次数都可计算。

### 为什么必须证明终止

```c
while (i != n) i += 2;   // n 为奇数时是死循环
return 7;
```

若删掉循环，原本"永不返回"的程序变成"返回 7"，这是可观察的行为变化。
C/C++ 标准规定"无副作用的循环可以假设终止"（forward progress），LLVM 用函数属性
`mustprogress` 表达这一语义，从而能删除更多循环。我们的 IR 没有这条语义，只能靠循环次数分析证明。

## 变换

```
for (exit 中每个 phi) phi.addIncoming(不变量, preheader)
preheader: br header  →  br exit
删除循环的所有块（eraseBlocks 会同时移除出口 phi 中来自循环的入边）
```

由外向内尝试：外层循环可删时，内层随之一起删除。

## 测试（tests/test_loop_deletion.cpp）

* rotate + indvars + loop-deletion：循环被删除，步数降低 20 倍以上；
* 循环中有 store：保留；
* 结果（阶乘）被使用：保留；
* 边界和步长都是参数，无法证明终止：保留；
* 两层空循环整体删除。