# 14 - 循环规范形式：LoopSimplify + LCSSA

从本篇开始进入**循环优化**专题。程序的大部分运行时间花在循环里，循环优化是优化编译器
收益最大的一类变换。但循环在 CFG 中千姿百态（多条回边、多个入口前驱、出口与其它路径汇合……），
如果每个变换都要处理所有情况，代码会非常复杂。现代编译器（LLVM 的 LoopSimplify/LCSSA）
的做法是：**先把循环变成规范形式，然后所有循环变换只处理规范形式**。

## 规范形式的四个条件

```
          preheader            ← 1. 唯一的循环外前驱，且只跳到 header
              │
              ▼
   ┌──────► header ◄─┐
   │          │      │
   │        body     │
   │          │      │
   └────── latch ────┘         ← 2. 唯一 latch（唯一回边）
              │
              ▼
          exit block           ← 3. 专用出口：前驱全部在循环内
     %v.lcssa = phi [%v, latch]  ← 4. LCSSA：循环内的值经过出口 phi 才能被外部使用
```

| 条件 | 用途 |
|---|---|
| preheader | 外提不变量的落脚点（LICM）、展开/剥离时"循环入口"的唯一位置 |
| 唯一 latch | 回边唯一，header phi 只有两个入值：初值（preheader）与迭代值（latch） |
| 专用出口 | 在出口块插入代码不会影响其它路径；LCSSA phi 的所有入边都来自循环 |
| LCSSA | 复制循环体时，只需给出口 phi 添加新入边，不必寻找并修补散落在各处的外部使用 |

## 实现（src/loop_utils.cpp）

核心工具 `splitPredecessors(target, preds)`：新建块 nb，把 preds→target 的边改为 preds→nb→target，
target 中 phi 来自 preds 的入值合并到 nb（多个前驱时在 nb 里建 phi）。三种 CFG 修补都是它的特例：

* 无 preheader：`splitPredecessors(header, 循环外前驱)`
* 多个 latch：`splitPredecessors(header, 所有 latch)` → 新块成为唯一 latch
* 出口非专用：`splitPredecessors(exit, 循环内前驱)` → 新块 `exit.loopexit`

每次修改 CFG 后循环分析失效，所以 `simplifyLoops` 每做一处修补就重建 DominatorTree/LoopInfo，
直到不动点。

### LCSSA（Loop-Closed SSA）

对循环内定义的每个值 v，找出其"循环外使用"。注意 **phi 的使用位置是对应入边的来源块**，
所以出口块中 `phi [%v, latch]` 被视为循环内使用——这就是 LCSSA phi 的定义。

对每个外部使用，找一个出口块 E 满足：E 支配使用点，且 v 的定义支配 E。
在 E 中建 `%v.lcssa = phi [%v, p]...`（对 E 的每个前驱 p），把该使用改为指向这个 phi。

> 若找不到这样的 E（值经多个出口汇合后才使用），需要通用的 SSAUpdater 在汇合点再插 phi，
> 本项目选择放弃，该循环保持非 LCSSA，后续变换会跳过它。

由内向外处理循环：内层循环的 LCSSA phi 位于外层循环中，外层循环的 LCSSA 会再为它建 phi。

## 规范形式会被破坏

constfold/SCCP 会把单入边 phi 直接替换掉，SimplifyCFG 会合并 preheader……所以本项目约定：
**每个循环变换 pass 在开始时自己调用 `simplifyLoops`**，结束后不保证维持规范形式。
（LLVM 新 PassManager 在循环流水线内部会持续维护 LoopSimplify/LCSSA。）

## 测试（tests/test_loop_simplify.cpp）

* 多回边 + 无 preheader + 共享出口的循环变为规范形式，行为不变，且再次运行无改动（幂等）；
* 循环内值被外部普通指令使用 → 出口块插入 LCSSA phi；
* 嵌套循环内外两层都满足规范形式。