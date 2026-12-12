#include "parser.h"

#include <cctype>
#include <map>
#include <vector>

namespace moc {

namespace {

enum class Tok { Ident, Local, Global, Int, Punct, End };

struct Token {
  Tok kind;
  std::string text;
  int line;
};

bool isNameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }

std::vector<Token> lex(const std::string& s) {
  std::vector<Token> out;
  int line = 1;
  size_t i = 0;
  while (i < s.size()) {
    char c = s[i];
    if (c == '\n') {
      ++line;
      ++i;
    } else if (std::isspace(static_cast<unsigned char>(c))) {
      ++i;
    } else if (c == ';') {
      while (i < s.size() && s[i] != '\n') ++i;
    } else if (c == '%' || c == '@') {
      size_t j = i + 1;
      while (j < s.size() && isNameChar(s[j])) ++j;
      if (j == i + 1) throw ParseError("line " + std::to_string(line) + ": empty name after '" + c + "'");
      out.push_back({c == '%' ? Tok::Local : Tok::Global, s.substr(i + 1, j - i - 1), line});
      i = j;
    } else if (std::isdigit(static_cast<unsigned char>(c)) ||
               (c == '-' && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])))) {
      size_t j = i + 1;
      while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
      out.push_back({Tok::Int, s.substr(i, j - i), line});
      i = j;
    } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      size_t j = i;
      while (j < s.size() && isNameChar(s[j])) ++j;
      out.push_back({Tok::Ident, s.substr(i, j - i), line});
      i = j;
    } else if (std::string("(){}[],:=").find(c) != std::string::npos) {
      out.push_back({Tok::Punct, std::string(1, c), line});
      ++i;
    } else {
      throw ParseError("line " + std::to_string(line) + ": unexpected character '" + c + "'");
    }
  }
  out.push_back({Tok::End, "", line});
  return out;
}

class Parser {
 public:
  explicit Parser(std::vector<Token> toks) : toks_(std::move(toks)), module_(std::make_unique<Module>()) {}

  std::unique_ptr<Module> run() {
    while (peek().kind != Tok::End) parseFunction();
    // 解析结束后统一解析 call 的被调函数（允许先调用后定义）。
    for (auto& pc : pendingCalls_) {
      Function* f = module_->getFunction(pc.callee);
      if (!f) fail(pc.line, "call to undefined function @" + pc.callee);
      if (f->args().size() != pc.inst->numOperands())
        fail(pc.line, "wrong number of arguments in call to @" + pc.callee);
      pc.inst->callee = f;
    }
    return std::move(module_);
  }

 private:
  struct PendingCall {
    Instruction* inst;
    std::string callee;
    int line;
  };

  [[noreturn]] void fail(int line, const std::string& msg) {
    throw ParseError("line " + std::to_string(line) + ": " + msg);
  }
  [[noreturn]] void fail(const std::string& msg) { fail(peek().line, msg); }

  const Token& peek(size_t k = 0) const {
    size_t i = pos_ + k;
    return i < toks_.size() ? toks_[i] : toks_.back();
  }
  Token next() { return toks_[pos_ < toks_.size() - 1 ? pos_++ : pos_]; }
  bool isPunct(const char* p, size_t k = 0) const { return peek(k).kind == Tok::Punct && peek(k).text == p; }
  void expectPunct(const char* p) {
    if (!isPunct(p)) fail(std::string("expected '") + p + "', got '" + peek().text + "'");
    next();
  }
  Token expect(Tok kind, const char* what) {
    if (peek().kind != kind) fail(std::string("expected ") + what + ", got '" + peek().text + "'");
    return next();
  }
  bool atLabel() const { return peek().kind == Tok::Ident && isPunct(":", 1); }

  void parseFunction() {
    Token kw = expect(Tok::Ident, "'func'");
    if (kw.text != "func") fail(kw.line, "expected 'func'");
    Token name = expect(Tok::Global, "function name");
    if (module_->getFunction(name.text)) fail(name.line, "redefinition of @" + name.text);
    f_ = module_->addFunction(name.text);
    values_.clear();
    placeholders_.clear();
    blocks_.clear();

    expectPunct("(");
    while (!isPunct(")")) {
      Token a = expect(Tok::Local, "argument name");
      if (values_.count(a.text)) fail(a.line, "duplicate argument %" + a.text);
      values_[a.text] = f_->addArg(a.text);
      if (!isPunct(")")) expectPunct(",");
    }
    expectPunct(")");
    expectPunct("{");

    // 预扫描标签，按出现顺序创建块，以支持向前跳转。
    for (size_t i = pos_; i + 1 < toks_.size() && !(toks_[i].kind == Tok::Punct && toks_[i].text == "}"); ++i) {
      if (toks_[i].kind == Tok::Ident && toks_[i + 1].kind == Tok::Punct && toks_[i + 1].text == ":") {
        if (blocks_.count(toks_[i].text)) fail(toks_[i].line, "duplicate label " + toks_[i].text);
        blocks_[toks_[i].text] = f_->addBlock(toks_[i].text);
      }
    }
    if (blocks_.empty()) fail("function @" + f_->name + " has no blocks");

    while (!isPunct("}")) {
      if (!atLabel()) fail("expected block label, got '" + peek().text + "'");
      BasicBlock* bb = blocks_[next().text];
      next();  // ':'
      while (!atLabel() && !isPunct("}") && peek().kind != Tok::End) parseInst(bb);
    }
    expectPunct("}");

    for (auto& kv : placeholders_)
      if (kv.second.first->hasUsers()) fail(kv.second.second, "use of undefined value %" + kv.first);
  }

  BasicBlock* parseBlockRef() {
    Token t = expect(Tok::Ident, "block label");
    auto it = blocks_.find(t.text);
    if (it == blocks_.end()) fail(t.line, "unknown block " + t.text);
    return it->second;
  }

  Value* parseValue() {
    Token t = next();
    if (t.kind == Tok::Int) {
      try {
        return module_->getConst(std::stoll(t.text));
      } catch (const std::out_of_range&) {
        fail(t.line, "integer out of range: " + t.text);
      }
    }
    if (t.kind == Tok::Ident && t.text == "undef") return module_->getUndef();
    if (t.kind != Tok::Local) fail(t.line, "expected value, got '" + t.text + "'");
    auto it = values_.find(t.text);
    if (it != values_.end()) return it->second;
    // 向前引用：先用占位符，定义时再 RAUW。
    auto& ph = placeholders_[t.text];
    if (!ph.first) {
      phStorage_.push_back(std::make_unique<Argument>(t.text, 0, nullptr));
      ph = {phStorage_.back().get(), t.line};
    }
    return ph.first;
  }

  void define(const Token& name, Instruction* inst) {
    if (values_.count(name.text)) fail(name.line, "redefinition of %" + name.text);
    values_[name.text] = inst;
    auto it = placeholders_.find(name.text);
    if (it != placeholders_.end()) {
      it->second.first->replaceAllUsesWith(inst);
      placeholders_.erase(it);
    }
  }

  void parseInst(BasicBlock* bb) {
    Token result{Tok::End, "", 0};
    if (peek().kind == Tok::Local && isPunct("=", 1)) {
      result = next();
      next();
    }
    Token opTok = expect(Tok::Ident, "opcode");
    auto op = opFromName(opTok.text);
    if (!op) fail(opTok.line, "unknown opcode '" + opTok.text + "'");
    if (result.kind != Tok::End && !producesValue(*op)) fail(opTok.line, opTok.text + " does not produce a value");

    auto inst = std::make_unique<Instruction>(*op, result.text);
    Instruction* raw = inst.get();
    if (isBinaryOp(*op) || isCompareOp(*op) || *op == Op::Store) {
      inst->addOperand(parseValue());
      expectPunct(",");
      inst->addOperand(parseValue());
    } else if (*op == Op::Load || *op == Op::Ret) {
      inst->addOperand(parseValue());
    } else if (*op == Op::Alloca) {
      // 无操作数
    } else if (*op == Op::Phi) {
      do {
        expectPunct("[");
        Value* v = parseValue();
        expectPunct(",");
        BasicBlock* from = parseBlockRef();
        expectPunct("]");
        inst->addIncoming(v, from);
      } while (isPunct(",") && (next(), true));
    } else if (*op == Op::Call) {
      Token callee = expect(Tok::Global, "callee name");
      expectPunct("(");
      while (!isPunct(")")) {
        inst->addOperand(parseValue());
        if (!isPunct(")")) expectPunct(",");
      }
      expectPunct(")");
      pendingCalls_.push_back({raw, callee.text, callee.line});
    } else if (*op == Op::Br) {
      inst->blocks = {parseBlockRef()};
    } else if (*op == Op::CondBr) {
      inst->addOperand(parseValue());
      expectPunct(",");
      BasicBlock* t = parseBlockRef();
      expectPunct(",");
      BasicBlock* fb = parseBlockRef();
      inst->blocks = {t, fb};
    }
    if (bb->terminator()) fail(opTok.line, "instruction after terminator in block " + bb->name);
    bb->append(std::move(inst));
    if (result.kind != Tok::End) define(result, raw);
  }

  std::vector<Token> toks_;
  size_t pos_ = 0;
  // 占位符必须比 module_ 活得久（module_ 析构时会访问操作数的 users），所以声明在前。
  std::vector<std::unique_ptr<Argument>> phStorage_;
  std::unique_ptr<Module> module_;
  Function* f_ = nullptr;
  std::map<std::string, Value*> values_;
  std::map<std::string, std::pair<Argument*, int>> placeholders_;
  std::map<std::string, BasicBlock*> blocks_;
  std::vector<PendingCall> pendingCalls_;
};

}  // namespace

std::unique_ptr<Module> parseModule(const std::string& text) { return Parser(lex(text)).run(); }

}  // namespace moc
