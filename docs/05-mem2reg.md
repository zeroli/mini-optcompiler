# 05 - Pass 管理器与 mem2reg（SSA 构造）

## Pass 管理器

```cpp
class FunctionPass {
  virtual const char* name() const = 0;
  virtual bool run(Function& f) = 0;   // 返回是否修改
};
```

`PassManager` 依次对每个函数运行每个 pass，并提供两个对学习/调试极其有用的开关：

* `setVerifyEach(true)`：每个 pass 后跑 `verifyFunction + verifySSA`，出错时报告
  是哪个 pass 破坏了 IR，并打印当前函数；
* `setPrintAfterEach(&os)`：每个 pass 后打印 IR，相当于 LLVM 的 `-print-after-all`。

`runToFixpoint` 反复运行整条流水线直到不再变化——优化之间会互相创造机会
（常量传播后分支变成常量 → CFG 化简 → 又暴露新的常量）。

## 为什么需要 mem2reg

前端最容易生成的是"每个局部变量一个栈槽"的代码：

```
%i = alloca
store %i, 0
...
%iv = load %i
```

这种代码不是 SSA，数据流藏在内存里，几乎所有优化都无从下手。
LLVM 的 Clang 正是这样生成代码，再交给 `mem2reg` 一次性构造 SSA。
这样前端不必关心 SSA 构造这个难题。

## 算法（Cytron et al. 1991）

### 1. 可提升性

alloca 可提升，当且仅当它的所有使用都是：
* `load %p`，或
* `store %p, v`（且 v 不是 %p 本身）。

只要地址被当成值使用（传给函数、存进内存……），就认为它**逃逸**了，可能被别名访问，不能提升。

### 2. phi 放置：迭代支配边界

变量 v 在块 b 中被定义（store），则在 DF(b) 的每个块中，来自 b 的定义和来自其它路径的定义
会汇合，所以需要 phi。而 phi 本身也是新定义，所以要对 phi 所在块继续求 DF——这就是
**迭代支配边界 DF+**，用工作表实现：

```
work = defBlocks(v)
while work 非空:
  b = pop
  for d in DF(b):
    if d 还没有 v 的 phi:
      在 d 插入 phi
      if d 没入过队: push d
```

本实现放置的是"最小 SSA"（minimal SSA），可能有死 phi，后续 DCE 会删掉。
"剪枝 SSA"（pruned SSA）需要额外的活跃变量分析，可作为扩展练习。

### 3. 重命名：支配树上的 DFS

每个变量一个栈，栈顶是"当前值"：

```
rename(b):
  for 指令 i in b:
    phi(v)      → push(v, i)
    load v      → 用 top(v) 替换所有使用，删除 load
    store v, x  → push(v, x)，删除 store
  for s in succ(b):
    s 中 v 的 phi 添加入边 [top(v), b]
  for c in domChildren(b): rename(c)
  弹出本块压入的所有元素
```

为什么沿支配树？因为在 b 处可见的定义，恰好是支配 b 的那些块中的最后一次定义；
支配树 DFS 的栈结构完美对应这一点。栈为空时值为 `undef`（读未初始化变量）。

## 示例

```
entry:                         entry:
  %r = alloca                    %neg = lt %x, 0
  %neg = lt %x, 0                condbr %neg, N, P
  condbr %neg, N, P            N:
N:                               %y = sub 0, %x
  %y = sub 0, %x      ==>        br J
  store %r, %y                 P:
  br J                           br J
P:                             J:
  store %r, %x                   %r = phi [%y, N], [%x, P]
  br J                           ret %r
J:
  %v = load %r
  ret %v
```

## 测试工具

`tests/opt_util.h` 中的 `optimize()` 运行 pass 并逐个校验，`checkSameBehavior()`
在多组输入上对比原程序与优化后程序的结果，并返回两者的执行步数。
