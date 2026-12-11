#pragma once
#include <span>
#include <string>
#include "common.hpp"

struct AsmDialect {
  std::string *out = nullptr;
  Os os;

  virtual ~AsmDialect() = default;
  virtual void header() = 0;
  virtual void section(Section s) = 0;
  virtual void global(std::string_view sym) = 0;
  virtual void label(std::string_view sym) = 0;
  virtual void footer() = 0;

  template <typename... Args>
  void emit(std::format_string<Args...> fmt, Args &&...args) {
    format_append(*out, fmt, std::forward<Args>(args)...);
  }
};

struct FasmDialect : AsmDialect {
  void header() override;
  void section(Section s) override;
  void global(std::string_view sym) override;
  void label(std::string_view sym) override;
  void footer() override;
};
