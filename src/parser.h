// 文本 IR 解析器：把 printModule 输出的格式读回内存中的 Module。
//
// 语法（; 开始到行尾为注释）：
//   module   := function*
//   function := 'func' '@'name '(' [ '%'arg {',' '%'arg} ] ')' '{' block+ '}'
//   block    := label ':' inst*
//   inst     := [ '%'name '=' ] opcode operands
//   value    := '%'name | 整数 | 'undef'
#pragma once

#include <memory>
#include <stdexcept>
#include <string>

#include "ir.h"

namespace moc {

class ParseError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// 解析失败抛出 ParseError（信息中包含行号）。
std::unique_ptr<Module> parseModule(const std::string& text);

}  // namespace moc
