#pragma once
#include <string>
#include <unordered_map>
#include "common.hpp"
#include "types.hpp"
#include "ir.hpp"

namespace as {
struct Dialect {
  std::string *out = nullptr;
  Os os;

  Dialect(Os os) : os(os) {}

  virtual ~Dialect() = default;
  virtual void header() = 0;
  virtual void extrn(std::string_view sym) = 0;
  virtual void section(Section s) = 0;
  virtual void global(std::string_view sym) = 0;
  virtual void label(Label label) = 0;
  virtual void footer() = 0;
  virtual void data_words(std::span<const ir::Operand> words, size_t total) = 0;
  virtual void data_glbsym(std::string_view name) = 0; // Address of a global variable
  virtual void data_strsym(int idx) = 0; // Address of string that's indexed by idx
  virtual void data_int(Width w, int64_t value) = 0;
  virtual void data_bytes(const uint8_t *bytes, size_t count) = 0;
  virtual void reserve(Width w, size_t n) = 0;
  virtual std::string_view size_prefix(Width w) const = 0;
  virtual void block(std::string_view block) = 0;
  virtual void comment(std::string_view comment) = 0;

  // x86_64 specifics
  virtual void instr(x86_64::Instr instr, const x86_64::Operand &dst, const x86_64::Operand &src) = 0;
  virtual void instr(x86_64::Instr instr, const x86_64::Operand &operand) = 0;
  virtual void instr(x86_64::Instr instr) = 0;

  void indent() { out->append(4, ' '); }

  template <typename... Args>
  void emit(std::format_string<Args...> fmt, Args &&...args) {
    format_append(*out, fmt, std::forward<Args>(args)...);
  }

  template <typename... Args>
  void emitln(std::format_string<Args...> fmt, Args &&...args) {
    format_append(*out, fmt, std::forward<Args>(args)...);
    *out += '\n';
  }
};

struct Fasm : Dialect {
  using Dialect::Dialect;

  static constexpr std::string_view k_define[] = {"db", "dw", "dd", "dq"};
  static constexpr std::string_view k_reserve[] = {"rb", "rw", "rd", "rq"};
  static constexpr std::string_view k_size[] = {"byte", "word", "dword", "qword"};

  void header() override;
  void section(Section s) override;
  void global(std::string_view sym) override;
  void label(Label label) override;
  void footer() override;
  void extrn(std::string_view sym) override;
  void data_bytes(const uint8_t *bytes, size_t count) override;
  void data_int(Width w, int64_t value) override;
  void data_glbsym(std::string_view name) override;
  void data_strsym(int idx) override;
  void data_words(std::span<const ir::Operand> words, size_t total) override;
  void reserve(Width w, size_t n) override;
  std::string_view size_prefix(Width w) const override;
  void block(std::string_view block) override;
  void comment(std::string_view comment) override;

  // x86_64 specifics
  void instr(x86_64::Instr instr, const x86_64::Operand &dst, const x86_64::Operand &src) override;
  void instr(x86_64::Instr instr, const x86_64::Operand &operand) override;
  void instr(x86_64::Instr instr) override;
  void emit_prefix_if_needed(const x86_64::Operand &dst, const std::optional<const x86_64::Operand> &src = std::nullopt);
};

} // namespace as
