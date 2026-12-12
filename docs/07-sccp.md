# 07 - 稀疏条件常量传播（SCCP）

Wegman & Zadeck, *Constant Propagation with Conditional Branches*, TOPLAS 1991。
LLVM 的 `-sccp` / `-ipsccp` 就是它。

## 常量折叠还不够吗？

```
x = 1
while (i < n) {
  if (x != 1) x = 2;   // 永远不会执行
  i++;
}
return x;              // 恒为 1
```

SSA 形式下，循环头有 `%x = phi [1, entry], [%x3, latch]`，而 `%x3 = phi [%x, body], [2, then]`。
常量折叠看到 phi 中有 1 和 2 两个不同的值，只能放弃。

问题出在**悲观**：它假设所有路径都可能执行。SCCP 采用**乐观**假设：
先假设一切都是"未知但可能是常量"（Top），只有被证明可执行的路径才参与计算。
如果假设自洽，就得到了更强的结论。

## 格（Lattice）

```
        Top        尚未确定（乐观假设）
   /  /  |  \  \
 ... -1  0  1  2 ...   Const(c)
   \  \  |  /  /
       Bottom      确定不是常量
```

值只会**单调下降**（Top → Const → Bottom），每个值最多下降两次，所以算法必然终止，
复杂度与 SSA 边数 + CFG 边数成线性。

交汇（meet）规则：`Top ⊓ x = x`，`c ⊓ c = c`，`c1 ⊓ c2 = Bottom`，`Bottom ⊓ x = Bottom`。

## 算法

维护两个工作表：

* **CFG 工作表**：新变为可执行的边 `(from, to)`；
* **SSA 工作表**：格值发生变化的指令的 users。

```
markEdge(null, entry)
while 任一工作表非空:
  取 CFG 边 (from, to):
    若 to 首次可执行: 访问 to 中所有指令
    否则: 只重新访问 to 中的 phi（多了一条入边）
  取 SSA 指令 i: 若 i 所在块可执行, 访问 i

visit(i):
  phi     : 只对"可执行入边"的值做 meet
  纯运算  : 任一操作数 Bottom → Bottom；全是 Const → 求值；否则保持 Top
  br      : 标记边可执行
  condbr  : 条件 Const → 只标记一条边；Bottom → 两条都标记；Top → 什么都不做
  其它    : Bottom（load / call / alloca）
```

关键点：condbr 条件为 Top 时**不标记任何边**——这就是"条件"二字的含义，
不可执行的代码不会污染分析结果。

## 改写

分析结束后：

1. 可执行块中格值为 Const 的指令 → RAUW 为常量并删除；
2. 只有一条出边可执行的 condbr → 改为 `br`，并删除另一个后继中 phi 的对应入边
   （`setUnconditionalBr`，后续 SimplifyCFG 也会复用）；
3. 不可执行的块此时已从入口不可达 → `removeUnreachableBlocks`。

## 参数与 undef

函数参数是 Bottom。`undef` 为了简单也视为 Bottom（理论上可以视为 Top
以获得更多优化机会，但需要更仔细地处理语义）。

## 与其它 pass 的关系

SCCP 同时完成了"常量传播 + 常量折叠 + 不可达代码删除"，并且比分别迭代这些 pass
更强（两者相互促进的情形只有同时求解才能发现）。这是"组合分析优于分别分析"的经典例子。
