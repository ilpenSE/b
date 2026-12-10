#include "common.hpp"

std::optional<File> read_entire_file(const char *file_name)
{
  FILE *f = fopen(file_name, "rb");
  if (!f) return std::nullopt;
  defer { fclose(f); };

  if (fseek(f, 0, SEEK_END) != 0) return std::nullopt;
  long lsize = ftell(f);
  if (lsize < 0) return std::nullopt;
  size_t size = (size_t)lsize;
  if (fseek(f, 0, SEEK_SET) != 0) return std::nullopt;

  std::string buffer(size + 1, '\0');
  size_t n = fread(buffer.data(), 1, size, f);
  if (n != size) return std::nullopt;
  File ret = {.name=file_name, .content=std::move(buffer)};
  ret.index_lines();
  return ret;
}

size_t write_entire_file(const std::string &name, const std::string &content)
{
  FILE *f = fopen(name.c_str(), "wb");
  if (!f) return 0;
  defer { fclose(f); };

  size_t w = fwrite(content.c_str(), 1, content.size(), f);
  if (w < content.size() && ferror(f)) return 0;
  return w;
}
