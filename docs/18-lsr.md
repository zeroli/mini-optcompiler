# 18 - 循环强度削减（Loop Strength Reduction, LSR）

## 思想

"强度削减"是用便宜的运算代替昂贵的运算。InstCombine（第 11 步）只能做局部的
`x * 8 → x << 3`。在循环中有更强的形式：**乘法变累加**。

```c
for (i = 0; i < n; ++i)  use(i * 12 + b);
```

`i*12 + b` 是仿射的 `b + {0,+,12}`，每次迭代恰好增加 12，所以可以维护一个新的归纳变量：

```c
x = b;  for (i = 0; i < n; ++i) { use(x); x += 12; }
```

这在数组遍历中非常常见：`&a[i]` = `a + i*sizeof(T)`，强度削减后变成指针每次加 `sizeof(T)`。

## 算法（src/passes/lsr.cpp）

对每个有 preheader 和唯一 latch 的循环，对其中每条 `mul`/`shl` 指令 I：

1. 用 InductionInfo 求 I 的仿射形式 a，要求 `step != 0`（循环不变的乘法交给 LICM）；
2. preheader 中生成初值 `start = a(0)`；
3. header 中新建 `%I.lsr = phi [start, preheader], [%I.lsr.next, latch]`；
4. latch 末尾生成 `%I.lsr.next = add %I.lsr, step`；
5. 用新 phi 替换 I 的所有使用，删除 I。

正确性：phi 在第 t 次迭代的值是 `start + step*t = a(t)`，与 I 在第 t 次迭代的值相同；
即使 I 位于条件分支或内层循环中，它的值也只由 t 决定。

### 嵌套循环

`%k = mul %i, 100` 位于内层循环中、但 i 是外层 IV：对内层它是不变量（step=0，跳过），
对外层它是 `{0,+,100}`，在外层 header 建 IV。由内向外处理所有循环即可。

## 局限与 LLVM 的做法

* 乘数必须是常数：`i * %k` 在我们的仿射表示中不是仿射的（需要 SCEV 的符号步长 `{0,+,%k}`）；
* LLVM 的 LSR 是一个代价模型驱动的复杂 pass：它收集循环中所有"使用"（地址、比较等），
  枚举候选公式，考虑目标机的寻址模式与寄存器压力选出最优的 IV 集合。
  本项目只演示最核心的"乘法 → 新 IV"变换。
* 新增的 IV 会增加寄存器压力；若原来的乘法结果没人用，DCE 会把新 IV 也删掉（死 phi 环）。

## 测试（tests/test_lsr.cpp）

* `i*12` 与 `i<<3` 被替换，循环中不再有乘法/移位，结果一致；
* `i*i` 不是仿射的，保留；
* 内层循环中的外层 IV 乘法在外层被削减。