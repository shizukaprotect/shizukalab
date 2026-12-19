#pragma once

#include <cstdarg>
#include <string>
#include <vector>

#include "common.hpp"

namespace shzx {

std::string fmt(const char* f, ...)
#if defined(__MINGW32__)
    __attribute__((format(gnu_printf, 1, 2)))
#elif defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

std::string lower_ascii(std::string s);
std::string upper_ascii(std::string s);
std::string casefold(const std::string& s);
std::string unicode_lower(const std::string& s);
std::string trim(const std::string& s);
std::vector<std::string> split(const std::string& s, char sep);
std::vector<std::string> split_ws(const std::string& s, const std::string& seps = " \t\r\n,");
bool starts_with(const std::string& s, const std::string& p);
bool ends_with(const std::string& s, const std::string& p);
std::string replace_all(std::string s, const std::string& a, const std::string& b);
std::string join(const std::vector<std::string>& v, const std::string& sep);
std::string pad_right(const std::string& s, size_t w);
std::string pad_left(const std::string& s, size_t w);
size_t utf8_len(const std::string& s);
std::string utf8_prefix(const std::string& s, size_t chars);

bool is_ascii(const std::string& s);
bool valid_utf8(const std::string& s);
std::string latin1_to_utf8(const uint8_t* p, size_t n);
std::string utf8_replace_invalid(const uint8_t* p, size_t n);
std::u16string utf8_to_utf16(const std::string& s);
std::string utf16_to_utf8(const std::u16string& s);
std::u32string utf8_to_utf32(const std::string& s);
void append_utf8(std::string& out, uint32_t cp);

bool fnmatch_case(const std::string& name, const std::string& pat);
std::string thousands(uint64_t n, char sep = '.');
std::string human_size(double n);
std::string repr_double(double d);
bool parse_int_auto(const std::string& text, long long& out);
bool parse_double(const std::string& text, double& out);
std::string timestamp(const char* f = "%Y%m%d_%H%M%S");

}
