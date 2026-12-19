// ShizukaProtect - minimal filesystem helpers used by the inspector workspace and serve layer.
#pragma once

#include <filesystem>
#include <string>

#include "common.hpp"

namespace shzx {

namespace fs = std::filesystem;

fs::path u8path(const std::string& s);
std::string path_str(const fs::path& p);
Bytes read_file(const fs::path& p);
std::string read_text(const fs::path& p);
void write_file(const fs::path& p, const uint8_t* data, size_t n);
inline void write_file(const fs::path& p, const Bytes& b) { write_file(p, b.data(), b.size()); }
void write_text(const fs::path& p, const std::string& s);
void write_atomic(const fs::path& p, const Bytes& b);
bool is_file(const fs::path& p);
bool is_dir(const fs::path& p);
bool path_exists(const fs::path& p);
fs::path absolute_path(const fs::path& p);

}
