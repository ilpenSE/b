#pragma once
#include "common.hpp"
#include "types.hpp"
#include <format>
#include <cstddef>

#define TOKEN_TYPES                                          \
 X(None) X(End) X(Number) X(String) X(Char) X(Ident)         \
 X(Colon) X(LessThan) X(GreaterThan)                         \
 X(OCurly) X(CCurly)                                         \
 X(OBracket) X(CBracket)                                     \
 X(OParen) X(CParen)                                         \
 X(Semicolon) X(Not) X(Asterisk) X(Slash)                    \
 X(Comma) X(Ampersand) X(Question)                           \
 X(Plus) X(Minus) X(Inc) X(Dec) X(Shl) X(Shr) X(Mod) X(Pipe) \
 X(EqEq) X(NotEq) X(LessEq) X(GreaterEq) X(Eq)               \
 X(CShlAssign) X(CShrAssign) X(CPlusAssign) X(CMinusAssign)  \
 X(CMulAssign) X(CDivAssign) X(CAndAssign) X(COrAssign)      \
 X(CModAssign)                                               \
 X(ShlAssign) X(ShrAssign) X(PlusAssign)                     \
 X(MinusAssign) X(MulAssign) X(DivAssign)                    \
 X(AndAssign) X(OrAssign) X(ModAssign)                       \

enum class TokenType {
#define X(E) E,
TOKEN_TYPES
#undef X
};

constexpr std::string_view to_string(TokenType tt)
{
  switch (tt) {
#define X(E) case TokenType::E: return #E;
TOKEN_TYPES
#undef X
  }
  return "<unknown>";
}

extern std::string_view op_text(TokenType t);
extern bool is_assign_op(TokenType t);
extern bool is_cassign_op(TokenType t);
extern bool is_bassign_op(TokenType t);
extern bool is_constant(TokenType t);
extern TokenType to_cassign_op(TokenType b);
extern TokenType to_bassign_op(TokenType c);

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
