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
  Codegen(const Module &mod, const Scope &scope, const Target &t, std::unique_ptr<AsmDialect> dialect) :
    m_asm({}), m_ir(mod), m_global(scope), m_target(t), m_dialect(std::move(dialect))
  {
    m_dialect->out = &m_asm;
  }

  std::string m_asm;
  const Module &m_ir;
  const Scope &m_global;
  const Target &m_target;
  std::unique_ptr<AsmDialect> m_dialect;

  virtual void gen_func_prolog(std::string_view name) = 0;
  virtual void gen_func_epilog(std::string_view name) = 0;
  void emit_instr(const Function &fn, const Instr &instr);

#define X(Enum) virtual void gen_##Enum(const Function &fn, const Instr &instr) = 0;
OPS
#undef X

  void indent() { m_asm.append(4, ' '); }

  template <typename... Args>
  void append(std::format_string<Args...> fmt, Args &&...args)
  { format_append(m_asm, fmt, std::forward<Args>(args)...); }
};
