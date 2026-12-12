# 02 - 文本 IR 解析器

## 动机

用 IRBuilder 手写测试用例非常啰嗦。有了解析器，测试就可以直接写文本 IR，
优化前后的对比也可以直接比较字符串——这正是 LLVM `opt` + `FileCheck` 的工作方式。

## 语法

```
module   := function*
function := 'func' '@'name '(' [ '%'arg {',' '%'arg} ] ')' '{' block+ '}'
block    := label ':' inst*
inst     := [ '%'name '=' ] opcode operands
value    := '%'name | 整数 | 'undef'
```

`;` 到行尾是注释。换行没有语法意义——每种操作码的操作数个数是固定的，
所以解析器总知道一条指令何时结束。

## 实现要点

### 1. 词法分析

Token 种类：`Ident`（关键字/操作码/标签）、`Local`（`%x`）、`Global`（`@f`）、
`Int`、`Punct`（`(){}[],:=`）。每个 token 记录行号以便报错。

### 2. 向前引用

SSA 形式中，phi 经常引用"后面才定义"的值（循环回边）：

```
loop:
  %i = phi [0, entry], [%i.next, loop]   ; %i.next 尚未定义
  %i.next = add %i, 1
```

处理方式：遇到未定义名字时创建一个**占位符 Value**，等真正定义时对占位符做
`replaceAllUsesWith`。函数结束时若仍有被使用的占位符，报"use of undefined value"。

这里体现了 def-use 链的价值：不需要回填表，一次 RAUW 就完成了。

块的向前引用更简单：进入函数体时先**预扫描**所有 `标签 :` 模式，按出现顺序创建块。

函数调用允许先调用后定义：先记录 `PendingCall`，模块解析完后统一绑定 `callee`
并检查参数个数。

### 3. 生命周期陷阱

占位符被模块中的指令引用。若解析中途抛异常，模块析构时会访问占位符的 users 列表，
因此占位符存储（`phStorage_`）在 `Parser` 中**声明在 module_ 之前**，
保证它最后析构。C++ 中成员按声明逆序析构。

## 测试

* 解析 → 打印 → 再解析 → 再打印，两次输出一致（round-trip）；
* 向前引用正确绑定到真正的定义；
* 各种错误输入都会抛出 `ParseError`，且消息中带有行号。
