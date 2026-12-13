#pragma once
#include <span>
#include <string>
#include "common.hpp"

namespace as {

enum class Section {
  Code, Data, Rodata, Bss,
};

struct Dialect {
  std::string *out = nullptr;
  Os os;

  virtual ~Dialect() = default;
  virtual void header() = 0;
  virtual void extrn(std::string_view sym) = 0;
  virtual void section(Section s) = 0;
  virtual void global(std::string_view sym) = 0;
  virtual void label(std::string_view sym) = 0;
  virtual void footer() = 0;
  virtual void data_bytes(const uint8_t *bytes, size_t count) = 0;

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
  void header() override;
  void section(Section s) override;
  void global(std::string_view sym) override;
  void label(std::string_view sym) override;
  void footer() override;
  void extrn(std::string_view sym) override;
  void data_bytes(const uint8_t *bytes, size_t count) override;
};

} // namespace as
