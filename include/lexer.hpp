#pragma once
#include "common.hpp"
#include "types.hpp"
#include <format>
#include <cstddef>

enum class TokenType {
  // Single character tokens
  Colon = ':', Eq = '=', LessThan = '<', GreaterThan = '>',
  OCurly = '{', CCurly = '}', OBracket = '[', CBracket = ']',
  OParen = '(', CParen = ')', Semicolon = ';', Not = '!',
  Asterisk = '*', Slash = '/', Comma = ',', Ampersand = '&',
  Mod = '%', Pipe = '|', Question = '?', Plus = '+', Minus = '-',

  // Special tokens
  End = '\0', None = 256, Number, String, Char, Ident,

  // Operators with multiple chars
  ShlAssign, ShrAssign, EqEq, NotEq,
  LessEq, GreaterEq, Shl, Shr,
  Inc, Dec, PlusAssign, MinusAssign,
  MulAssign, DivAssign, ModAssign,
  AndAssign, OrAssign
};

constexpr std::string_view to_string(TokenType tt)
{
  switch (tt) {
  case TokenType::End: return "End";
  case TokenType::Number: return "Number";
  case TokenType::String: return "String";
  case TokenType::Char: return "Char";
  case TokenType::Ident: return "Ident";
  case TokenType::OCurly: return "OCurly";
  case TokenType::CCurly: return "CCurly";
  case TokenType::OBracket: return "OBracket";
  case TokenType::CBracket: return "CBracket";
  case TokenType::GreaterThan: return "GreaterThan";
  case TokenType::LessThan: return "LesserThan";
  case TokenType::OParen: return "OParen";
  case TokenType::CParen: return "CParen";
  case TokenType::Semicolon: return "Semicolon";
  case TokenType::Colon: return "Colon";
  case TokenType::Eq: return "Eq";
  case TokenType::Plus: return "Plus";
  case TokenType::Minus: return "Minus";
  case TokenType::Asterisk: return "Asterisk";
  case TokenType::Slash: return "Slash";
  case TokenType::Comma: return "Comma";
  case TokenType::Ampersand: return "Ampersand";
  case TokenType::Mod: return "Mod";
  case TokenType::Pipe: return "Pipe";
  case TokenType::Question: return "Question";
  case TokenType::None: return "None";
  case TokenType::ShlAssign: return "ShlAssign";
  case TokenType::ShrAssign: return "ShrAssign";
  case TokenType::EqEq: return "EqEq";
  case TokenType::NotEq: return "NotEq";
  case TokenType::LessEq: return "LessEq";
  case TokenType::GreaterEq: return "GreaterEq";
  case TokenType::Shl: return "Shl";
  case TokenType::Shr: return "Shr";
  case TokenType::Inc: return "Inc";
  case TokenType::Dec: return "Dec";
  case TokenType::PlusAssign: return "PlusAssign";
  case TokenType::MinusAssign: return "MinusAssign";
  case TokenType::MulAssign: return "MulAssign";
  case TokenType::DivAssign: return "DivAssign";
  case TokenType::ModAssign: return "ModAssign";
  case TokenType::AndAssign: return "AndAssign";
  case TokenType::OrAssign: return "OrAssign";
  default: return "<invalid>";
  }
}

extern std::string_view op_text(TokenType t);
extern bool is_assign_op(TokenType t);
extern bool is_constant(TokenType t);

SPECIALIZE_SV_FORMATTER_FOR(TokenType);

struct Token {
  TokenType type;
  std::string_view lexeme;
  Location loc;
};

class Lexer {
  File &m_tu;
  const CompilerConfig &m_cfg;
  std::string_view m_buf{};
  size_t m_row = 0, m_col = 0, m_cur = 0;

  void skip_comments_or_whitespaces();
  Token read_string(char indicator = '"');
  Token read_number();
  Token read_ident();

  char advance();
  char peek();

  template <typename... Args>
  void diag(DiagLevel level, size_t row, size_t col, std::format_string<Args...> fmt, Args &&...args)
  { m_tu.diag(level, {.loc={row, col}}, fmt, std::forward<Args>(args)...); }

  template <typename... Args>
  void diag(DiagLevel level, File::ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args)
  { m_tu.diag(level, opts, fmt, std::forward<Args>(args)...); }

#define X(E)                                                                                 \
  template <typename... Args>                                                                \
  void diag_##E(File::ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args) \
  { diag(DiagLevel::E, opts, fmt, std::forward<Args>(args)...); }                            \
  template <typename... Args>                                                                \
  void diag_##E(size_t row, size_t col, std::format_string<Args...> fmt, Args &&...args)     \
  { diag(DiagLevel::E, row, col, fmt, std::forward<Args>(args)...); }                        \
  template <typename... Args>                                                                \
  void diag_##E(std::format_string<Args...> fmt, Args &&...args)                             \
  { diag(DiagLevel::E, m_row, m_col, fmt, std::forward<Args>(args)...); }

DIAG_LEVELS
#undef X

public:
  Lexer(File &f, const CompilerConfig &cfg) : m_tu(f), m_cfg(cfg), m_buf(f.content) {}

  Token next();
  DISABLE_COPY(Lexer);
  DISABLE_MOVE(Lexer);
};
