#pragma once
#include <string_view>
#include "common.hpp"
#include "ir.hpp"
#include "asm_dialect.hpp"
#include <memory>

class Codegen {
public:
  virtual ~Codegen() = default;
  std::string generate();

protected:
  Codegen(const ir::Module &mod, const ir::Scope &scope, const Target &t, std::unique_ptr<as::Dialect> dialect) :
    m_asm({}), m_ir(mod), m_global(scope), m_target(t), m_dialect(std::move(dialect))
  {
    m_dialect->out = &m_asm;
  }

  std::string m_asm;
  const ir::Module &m_ir;
  const ir::Scope &m_global;
  const Target &m_target;
  std::unique_ptr<as::Dialect> m_dialect;

  virtual void gen_func_prolog(const ir::Function &fn) = 0;
  virtual void gen_func_epilog() = 0;
  virtual void emit_op(const ir::Function &fn, const ir::Op &op) = 0;

  // Helpers for generating assembly lines
  void indent() { m_asm.append(4, ' '); }

  void line(std::string_view str)
  { indent(); m_asm += str; m_asm += '\n'; }

  template <typename... Args>
  void line(std::format_string<Args...> fmt, Args &&...args)
  {
    indent();
    format_append(m_asm, fmt, std::forward<Args>(args)...);
    m_asm += '\n';
  }
};
