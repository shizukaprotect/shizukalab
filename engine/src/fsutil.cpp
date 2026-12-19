// ShizukaProtect - minimal filesystem helpers.
#include "fsutil.hpp"

#include <cstdio>
#include <system_error>

namespace shzx {

fs::path u8path(const std::string& s) { return fs::u8path(s); }

std::string path_str(const fs::path& p) {
    auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

Bytes read_file(const fs::path& p) {
    std::FILE* f = std::fopen(path_str(p).c_str(), "rb");
    if (!f) throw std::runtime_error("could not open file: " + path_str(p));
    Bytes out;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    bool err = std::ferror(f) != 0;
    std::fclose(f);
    if (err) throw std::runtime_error("could not read file: " + path_str(p));
    return out;
}

std::string read_text(const fs::path& p) {
    Bytes b = read_file(p);
    return std::string(b.begin(), b.end());
}

void write_file(const fs::path& p, const uint8_t* data, size_t n) {
    std::FILE* f = std::fopen(path_str(p).c_str(), "wb");
    if (!f) throw std::runtime_error("could not write file: " + path_str(p));
    bool bad = n && std::fwrite(data, 1, n, f) != n;
    if (std::fflush(f) != 0) bad = true;
    std::fclose(f);
    if (bad) throw std::runtime_error("could not write file (disk full?): " + path_str(p));
}

void write_text(const fs::path& p, const std::string& s) {
    write_file(p, reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

void write_atomic(const fs::path& p, const Bytes& b) {
    fs::path tmp = p;
    tmp += ".tmp";
    write_file(tmp, b);
    std::error_code ec;
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(p, ec);
        fs::rename(tmp, p, ec);
        if (ec) throw std::runtime_error("could not replace file: " + path_str(p) + ": " + ec.message());
    }
}

bool is_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

bool is_dir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}

bool path_exists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p, ec);
}

fs::path absolute_path(const fs::path& p) {
    std::error_code ec;
    fs::path a = fs::absolute(p, ec);
    return ec ? p : a;
}

}
