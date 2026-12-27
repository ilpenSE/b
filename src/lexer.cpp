#include "lexer.hpp"
#include <cctype>

namespace {

constexpr const Token ops[] = {
  {TokenType::CShlAssign, "<<="}, {TokenType::CShrAssign, ">>="}, // C-style compound assignments
  {TokenType::ShlAssign, "=<<"},  {TokenType::ShrAssign, "=>>"}, // Classic compound assignments

  {TokenType::EqEq, "=="},       {TokenType::NotEq, "!="},
  {TokenType::LessEq, "<="},     {TokenType::GreaterEq, ">="},
  {TokenType::Shl, "<<"},        {TokenType::Shr, ">>"},
  {TokenType::Inc, "++"},        {TokenType::Dec, "--"},

  // C-style compound assignments
  {TokenType::CPlusAssign, "+="}, {TokenType::CMinusAssign, "-="},
  {TokenType::CMulAssign, "*="},  {TokenType::CDivAssign, "/="},
  {TokenType::CModAssign, "%="},  {TokenType::CAndAssign, "&="},
  {TokenType::COrAssign, "|="},

  // Classic compound assignments
  {TokenType::PlusAssign, "=+"}, {TokenType::MinusAssign, "=-"},
  {TokenType::MulAssign, "=*"},  {TokenType::DivAssign, "=/"},
  {TokenType::ModAssign, "=%"},  {TokenType::AndAssign, "=&"},
  {TokenType::OrAssign, "=|"},

  {TokenType::OCurly, "{"},    {TokenType::CCurly, "}"},
  {TokenType::OBracket, "["},  {TokenType::CBracket, "]"},
  {TokenType::OParen, "("},    {TokenType::CParen, ")"},
  {TokenType::LessThan, "<"},  {TokenType::GreaterThan, ">"},
  {TokenType::Mod, "%"},       {TokenType::Pipe, "|"},
  {TokenType::Colon, ":"},     {TokenType::Question, "?"},
  {TokenType::Asterisk, "*"},  {TokenType::Ampersand, "&"},
  {TokenType::Semicolon, ";"}, {TokenType::Comma, ","},
  {TokenType::Eq, "="},        {TokenType::Plus, "+"},
  {TokenType::Minus, "-"},     {TokenType::Not, "!"},
  {TokenType::Slash, "/"},
};

constexpr auto make_ops_table()
{
  std::array<std::string_view, 1024> t{};
  for (const auto &op : ops) t[static_cast<size_t>(op.type)] = op.lexeme;
  return t;
}

static constexpr auto ops_table = make_ops_table();
static constexpr size_t non_shared_compound_assignments_count = 9;
} // namespace

bool is_constant(TokenType t)
{
  switch (t) {
  case TokenType::Char:
  case TokenType::Number: case TokenType::String:
    return true;
  default: return false;
  }
}

bool is_cassign_op(TokenType t)
{
  switch (t) {
  case TokenType::CPlusAssign:
  case TokenType::CMinusAssign: case TokenType::CMulAssign:
  case TokenType::CDivAssign:   case TokenType::CModAssign:
  case TokenType::CShlAssign:   case TokenType::CShrAssign:
  case TokenType::CAndAssign:   case TokenType::COrAssign:
    return true;
  default:
    return false;
  }
}

bool is_bassign_op(TokenType t)
{
  switch (t) {
  case TokenType::PlusAssign:
  case TokenType::MinusAssign:  case TokenType::MulAssign:
  case TokenType::DivAssign:    case TokenType::ModAssign:
  case TokenType::ShlAssign:    case TokenType::ShrAssign:
  case TokenType::AndAssign:    case TokenType::OrAssign:
    return true;
  default:
    return false;
  }
}

bool is_assign_op(TokenType t)
{ return is_cassign_op(t) || is_bassign_op(t) || t == TokenType::Eq; }

TokenType to_cassign_op(TokenType b)
{ return static_cast<TokenType>(static_cast<size_t>(b) - non_shared_compound_assignments_count); }

TokenType to_bassign_op(TokenType c)
{ return static_cast<TokenType>(static_cast<size_t>(c) + non_shared_compound_assignments_count);}

std::string_view op_text(TokenType t)
{ return ops_table[static_cast<size_t>(t)]; }

Token Lexer::read_string(char indicator)
{
  char esc = m_cfg.c_escape_char ? '\\' : '*';
  size_t old_row = m_row, old_col = m_col, old_cur = m_cur;
  while (peek() != indicator) {
    if (m_cur >= m_buf.size()) {
      // TODO: Predict the intent and then safely continue with a nice error message
      diag_error(old_row, old_col, "unterminated {} literal",
                 indicator == '"' ? "string" : "character");
      return {.type=TokenType::None, .loc={.row=old_row, .col=old_col}};
    }
    // blindly skip any char after escape char
    if (peek() == esc) advance();
    advance();
  }

  defer { advance(); };
  return Token{
    .type=(indicator == '"' ? TokenType::String : TokenType::Char),
    .lexeme=m_buf.substr(old_cur, m_cur - old_cur),
    .loc={.row=old_row, .col=old_col},
  };
}

Token Lexer::read_number()
{
  size_t old_row = m_row, old_col = m_col, old_cur = m_cur;
  while (std::isdigit((unsigned char)peek())) advance();
  return Token{
    .type=TokenType::Number,
    .lexeme=m_buf.substr(old_cur, m_cur - old_cur),
    .loc={.row=old_row, .col=old_col},
  };
}

Token Lexer::read_ident()
{
  size_t old_row = m_row, old_col = m_col, old_cur = m_cur;
  while (std::isalnum((unsigned char)peek()) || peek() == '_') advance();
  return Token{
    .type=TokenType::Ident,
    .lexeme=m_buf.substr(old_cur, m_cur - old_cur),
    .loc={.row=old_row, .col=old_col},
  };
}

void Lexer::skip_comments_or_whitespaces()
{
  auto skipn = [&](size_t n){
    for (size_t i = 0; i < n; i++) advance();
  };

  auto cursor_expect = [&](std::string_view at) -> bool {
    if (m_cur + at.size() - 1 >= m_buf.size()) {
      return false;
    }

    if (m_buf.substr(m_cur, at.size()) == at) {
      skipn(at.size());
      return true;
    }
    return false;
  };

  auto cursor_eol = [&]{ return cursor_expect("\n") || cursor_expect("\r\n"); };

  while (true) {
    while (isspace((unsigned char)peek())) advance();
    size_t start_row = m_row, start_col = m_col;
    if (cursor_expect("/*")) {
      while (1) {
        if (m_cur >= m_buf.size()) {
          diag_error(start_row, start_col, "unclosed comment");
          break;
        }
        if (cursor_expect("*/")) break;
        advance(); // skip char in comment
      }
      continue;
    } else if (cursor_expect("//")) {
      if (!m_cfg.cxx_comments) {
        diag_error(start_row, start_col, "C++ comments (//) aren't supported");
        diag_note(start_row, start_col, "Pass -fc++-comments to enable the extension");
      } // To not barf out meaningless error messages, pretend that cxx comments are enabled

      while (1) {
        if (cursor_expect("\\") && !cursor_eol()) advance();
        if (cursor_expect("\n") || m_cur >= m_buf.size()) break;
        advance(); // skip char in comment
      }
      continue;
    }
    break;
  }
}

Token Lexer::next()
{
  skip_comments_or_whitespaces();

  char c = peek();

  if (c >= '0' && c <= '9') {
    return read_number();
  }

  if (c == '"' || c == '\'') {
    advance(); return read_string(c);
  }

  // Identifiers should contain ASCII and _ meaning that
  // no support for non-ASCII chars like special Turkish characters, Cyrillic/Indian/Japanese/Chinese alphabets etc.
  if (std::isalpha((unsigned char)c) || c == '_') return read_ident();

  // operator / symbol
  std::string_view rest = m_buf.substr(m_cur);
  for (auto &op : ops) {
    auto ttext = op.lexeme;
    TokenType ttype = op.type;

    if (rest.starts_with(ttext)) {
      Location loc = {.row=m_row, .col=m_col};

      File::ReportErrorOpts err_opts = {.loc=loc, .len=ttext.size()};
      bool b = !m_cfg.c_compound_assignments;
      if ((b ? is_cassign_op : is_bassign_op)(ttype)) {
        diag_error(err_opts, "{}-style compound assignments aren't supported.",
                  b ? "C" : "B");
        diag_note(err_opts, "Pass -f{}c-compound-assignments to have {}-style compound assignments",
                 b ? "" : "no-", b ? "C" : "B");
        ttype = (b ? to_bassign_op : to_cassign_op)(ttype);
      }

      Token t = {.type=ttype, .loc=loc};
      for (size_t i = 0; i < ttext.size(); i++) advance();
      return t;
    }
  }

  if (peek() == '\0') return Token{.type=TokenType::End, .loc={.row=m_row, .col=m_col}};

  // invalid char / unexpected symbol
  Token t = {.type=TokenType::None, .lexeme=m_buf.substr(m_cur, 1),
             .loc={.row=m_row, .col=m_col}};
  advance();
  diag_error("unexpected character '{}'", t.lexeme);
  return t;
}

char Lexer::advance()
{
  if (m_cur >= m_buf.size()) return '\0';
  char c = m_buf[m_cur++];
  if (c == '\n') (m_row++, m_col = 0); else m_col++;
  return c;
}

char Lexer::peek()
{
  if (m_cur >= m_buf.size()) return '\0';
  return m_buf[m_cur];
}
