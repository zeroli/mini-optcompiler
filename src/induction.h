// 归纳变量分析与循环次数计算：一个极简版的 SCEV（Scalar Evolution）。
//
// 对循环中的值 v，尝试把它表示成迭代次数 t（从 0 开始）的仿射函数：
//
//     v(t) = scale * base + offset + step * t
//
// 其中 base 是循环不变量（可为空表示 0），scale/offset/step 是常数。
// 这相当于 LLVM SCEV 中的仿射加法递推 {start,+,step}。
// 由于 IR 的整数运算都按 2^64 回绕，上式在回绕意义下对 add/sub/mul/shl 精确成立。
#pragma once

#include <map>
#include <optional>

#include "ir.h"
#include "loops.h"

namespace moc {

struct Affine {
  Value* base = nullptr;  // 循环不变的非常量部分（nullptr 表示没有）
  int64_t scale = 0;      // base 的系数
  int64_t offset = 0;
  int64_t step = 0;  // 每次迭代的增量；0 表示循环不变

  bool isConstant() const { return base == nullptr && step == 0; }
  // t 次迭代时的常数部分 offset + step*t（回绕运算）。
  int64_t constAt(int64_t t) const;
};

class InductionInfo {
 public:
  // 要求循环有 preheader 和唯一 latch，否则什么也分析不出来。
  explicit InductionInfo(const Loop& loop);

  // v 在第 t 次迭代中的仿射形式；不是仿射的返回 nullopt。
  // 循环不变量也是仿射的（step == 0）。
  std::optional<Affine> get(const Value* v) const;
  // header 中构成基本归纳变量的 phi（step != 0）。
  std::vector<Instruction*> basicIVs() const;

  // 循环体执行的次数（latch 执行的次数），要求：latch 是唯一出口块，
  // 退出条件是 "仿射值 cmp 常数"，且所有量都是常数。算不出时返回 nullopt。
  std::optional<int64_t> tripCount() const;

  const Loop& loop() const { return loop_; }

 private:
  void analyze();
  std::optional<Affine> compute(const Instruction* i) const;

  const Loop& loop_;
  std::map<const Value*, Affine> map_;
};

// 在 builder 的插入点生成计算 a 在第 t 次迭代时的值的指令（只能用于循环外/预头等
// base 可用的位置）。全为常数时不生成指令。
Value* materializeAffine(IRBuilder& b, const Affine& a, int64_t t);

// 纯函数形式的循环次数求解：x(t) = x0 + s*t，第 t 次迭代末尾判断 "x(t) pred n"，为真则继续；
// 返回循环体执行次数 T（第一次条件为假的 t 加 1）；无穷或会溢出时返回 nullopt。
std::optional<int64_t> solveTripCount(Op pred, int64_t x0, int64_t s, int64_t n);

}  // namespace moc
