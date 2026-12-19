#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cwctype>
#include <limits>

namespace shzx {

static const char* HEXD = "0123456789abcdef";

std::string hex(const uint8_t* p, size_t n) {
    std::string s;
    s.resize(n * 2);
    for (size_t i = 0; i < n; i++) {
        s[2 * i] = HEXD[p[i] >> 4];
        s[2 * i + 1] = HEXD[p[i] & 15];
    }
    return s;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

Bytes unhex(const std::string& in) {
    std::string s;
    for (char c : in)
        if (!std::isspace((unsigned char)c)) s += c;
    if (s.size() % 2) throw std::invalid_argument("odd number of hex characters");
    Bytes out(s.size() / 2);
    for (size_t i = 0; i < out.size(); i++) {
        int a = hexval(s[2 * i]), b = hexval(s[2 * i + 1]);
        if (a < 0 || b < 0) throw std::invalid_argument("invalid hex: " + s.substr(2 * i, 2));
        out[i] = uint8_t(a * 16 + b);
    }
    return out;
}

std::string fmt(const char* f, ...) {
    va_list ap;
    va_start(ap, f);
    va_list ap2;
    va_copy(ap2, ap);
    int n = std::vsnprintf(nullptr, 0, f, ap);
    va_end(ap);
    std::string s(n > 0 ? size_t(n) : 0, '\0');
    if (n > 0) std::vsnprintf(&s[0], size_t(n) + 1, f, ap2);
    va_end(ap2);
    return s;
}

std::string lower_ascii(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string upper_ascii(std::string s) {
    for (auto& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return s;
}

std::string unicode_lower(const std::string& s) {
    if (is_ascii(s)) return lower_ascii(s);
    std::string out;
    for (char32_t c : utf8_to_utf32(s)) {
        uint32_t l = c;
        if (c >= 'A' && c <= 'Z') l = c + 32;
        else if (c >= 0xC0 && c <= 0xDE && c != 0xD7) l = c + 32;
        else if (c == 0x130) { out += "i\xCC\x87"; continue; }
        else if (c >= 0x100 && c <= 0x137 && !(c & 1)) l = c + 1;
        else if (c >= 0x139 && c <= 0x148 && (c & 1)) l = c + 1;
        else if (c >= 0x14A && c <= 0x177 && !(c & 1)) l = c + 1;
        else if (c == 0x178) l = 0xFF;
        else if (c >= 0x179 && c <= 0x17E && (c & 1)) l = c + 1;
        else if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) l = c + 32;
        else if (c >= 0x410 && c <= 0x42F) l = c + 32;
        else if (c >= 0x400 && c <= 0x40F) l = c + 80;
        else if (c < 0x10000) l = uint32_t(std::towlower(wint_t(c)));
        append_utf8(out, l);
    }
    return out;
}

std::string casefold(const std::string& s) {
    if (is_ascii(s)) return lower_ascii(s);
    std::u32string u = utf8_to_utf32(s);
    std::string out;
    for (char32_t c : u) {
        uint32_t l = c;
        if (c < 0x10000) l = uint32_t(std::towlower(wint_t(c)));
        if (c == 0x130) l = 'i';
        if (c == 0xDF) { out += "ss"; continue; }
        append_utf8(out, l);
    }
    return out;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == sep) {
            out.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

std::vector<std::string> split_ws(const std::string& s, const std::string& seps) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (seps.find(c) != std::string::npos) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool starts_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

bool ends_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

std::string replace_all(std::string s, const std::string& a, const std::string& b) {
    if (a.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(a, pos)) != std::string::npos) {
        s.replace(pos, a.size(), b);
        pos += b.size();
    }
    return s;
}

std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) out += sep;
        out += v[i];
    }
    return out;
}

size_t utf8_len(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) n++;
    return n;
}

std::string utf8_prefix(const std::string& s, size_t chars) {
    size_t n = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            if (n == chars) return s.substr(0, i);
            n++;
        }
    }
    return s;
}

std::string pad_right(const std::string& s, size_t w) {
    size_t n = utf8_len(s);
    return n >= w ? s : s + std::string(w - n, ' ');
}

std::string pad_left(const std::string& s, size_t w) {
    size_t n = utf8_len(s);
    return n >= w ? s : std::string(w - n, ' ') + s;
}

bool is_ascii(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 0x80) return false;
    return true;
}

static bool decode_utf8_at(const uint8_t* p, size_t n, size_t& i, uint32_t& cp) {
    uint8_t c = p[i];
    if (c < 0x80) { cp = c; i += 1; return true; }
    int len;
    uint32_t min;
    if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; min = 0x80; }
    else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; min = 0x800; }
    else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; min = 0x10000; }
    else return false;
    if (i + size_t(len) > n) return false;
    for (int k = 1; k < len; k++) {
        if ((p[i + size_t(k)] & 0xC0) != 0x80) return false;
        cp = (cp << 6) | (p[i + size_t(k)] & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF) return false;
    i += size_t(len);
    return true;
}

bool valid_utf8(const std::string& s) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
    size_t i = 0;
    uint32_t cp;
    while (i < s.size()) {
        if (!decode_utf8_at(p, s.size(), i, cp)) return false;
        if (cp >= 0xD800 && cp <= 0xDFFF) return false;
    }
    return true;
}

void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
    }
}

std::string latin1_to_utf8(const uint8_t* p, size_t n) {
    std::string out;
    for (size_t i = 0; i < n; i++) append_utf8(out, p[i]);
    return out;
}

std::string utf8_replace_invalid(const uint8_t* p, size_t n) {
    std::string out;
    size_t i = 0;
    while (i < n) {
        size_t start = i;
        uint32_t cp;
        if (decode_utf8_at(p, n, i, cp)) {
            out.append(reinterpret_cast<const char*>(p + start), i - start);
        } else {
            out += "\xEF\xBF\xBD";
            i = start + 1;
        }
    }
    return out;
}

std::u32string utf8_to_utf32(const std::string& s) {
    std::u32string out;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp;
        size_t start = i;
        if (!decode_utf8_at(p, s.size(), i, cp)) {
            cp = p[start];
            i = start + 1;
        }
        out += char32_t(cp);
    }
    return out;
}

std::u16string utf8_to_utf16(const std::string& s) {
    std::u16string out;
    for (char32_t c : utf8_to_utf32(s)) {
        if (c >= 0x10000) {
            uint32_t v = uint32_t(c) - 0x10000;
            out += char16_t(0xD800 + (v >> 10));
            out += char16_t(0xDC00 + (v & 0x3FF));
        } else {
            out += char16_t(c);
        }
    }
    return out;
}

std::string utf16_to_utf8(const std::u16string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (uint32_t(s[i + 1]) - 0xDC00);
            i++;
        }
        append_utf8(out, c);
    }
    return out;
}

static bool match_class(const std::string& pat, size_t& pi, char c, bool& ok) {
    size_t j = pi + 1;
    bool neg = false;
    if (j < pat.size() && pat[j] == '!') { neg = true; j++; }
    bool found = false;
    bool first = true;
    while (j < pat.size() && (first || pat[j] != ']')) {
        first = false;
        char lo = pat[j];
        if (j + 2 < pat.size() && pat[j + 1] == '-' && pat[j + 2] != ']') {
            char hi = pat[j + 2];
            if (c >= lo && c <= hi) found = true;
            j += 3;
        } else {
            if (c == lo) found = true;
            j++;
        }
    }
    if (j >= pat.size()) return false;
    pi = j + 1;
    ok = found != neg;
    return true;
}

static bool fnm(const std::string& s, size_t si, const std::string& p, size_t pi) {
    while (pi < p.size()) {
        char pc = p[pi];
        if (pc == '*') {
            while (pi < p.size() && p[pi] == '*') pi++;
            if (pi == p.size()) return true;
            for (size_t k = si; k <= s.size(); k++)
                if (fnm(s, k, p, pi)) return true;
            return false;
        }
        if (si >= s.size()) return false;
        if (pc == '?') { si++; pi++; continue; }
        if (pc == '[') {
            size_t save = pi;
            bool ok = false;
            if (match_class(p, pi, s[si], ok)) {
                if (!ok) return false;
                si++;
                continue;
            }
            pi = save;
        }
        if (pc != s[si]) return false;
        si++;
        pi++;
    }
    return si == s.size();
}

bool fnmatch_case(const std::string& name, const std::string& pat) { return fnm(name, 0, pat, 0); }

std::string thousands(uint64_t n, char sep) {
    std::string d = std::to_string(n);
    std::string out;
    int cnt = 0;
    for (size_t i = d.size(); i-- > 0;) {
        out.insert(out.begin(), d[i]);
        if (++cnt % 3 == 0 && i > 0) out.insert(out.begin(), sep);
    }
    return out;
}

std::string human_size(double n) {
    const char* units[] = {"B", "KB", "MB", "GB"};
    for (int i = 0; i < 4; i++) {
        if (n < 1024 || i == 3) return i == 0 ? fmt("%.0f %s", n, units[i]) : fmt("%.1f %s", n, units[i]);
        n /= 1024;
    }
    return "";
}

std::string repr_double(double d) {
    if (std::isnan(d)) return "nan";
    if (std::isinf(d)) return d > 0 ? "inf" : "-inf";
    char buf[64];
    for (int prec = 1; prec <= 17; prec++) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, d);
        if (std::strtod(buf, nullptr) == d) break;
    }
    std::string s = buf;
    size_t e = s.find('e');
    if (e != std::string::npos) {
        std::string mant = s.substr(0, e), ex = s.substr(e + 1);
        int ev = std::atoi(ex.c_str());
        if (ev >= -4 && ev < 16) {
            std::snprintf(buf, sizeof buf, "%.17f", d);
            std::string f = buf;
            for (int prec = 0; prec <= 17; prec++) {
                std::snprintf(buf, sizeof buf, "%.*f", prec, d);
                if (std::strtod(buf, nullptr) == d) { f = buf; break; }
            }
            if (f.find('.') == std::string::npos) f += ".0";
            return f;
        }
        char sign = ex[0] == '-' ? '-' : '+';
        std::string digits = std::to_string(std::abs(ev));
        if (digits.size() < 2) digits = "0" + digits;
        return mant + "e" + sign + digits;
    }
    if (s.find('.') == std::string::npos) s += ".0";
    return s;
}

bool parse_int_auto(const std::string& text, long long& out) {
    std::string t = trim(text);
    if (t.empty()) return false;
    std::string body = t;
    bool neg = false;
    if (body[0] == '+' || body[0] == '-') { neg = body[0] == '-'; body = body.substr(1); }
    if (body.empty()) return false;
    body = replace_all(body, "_", "");
    int base = 10;
    std::string lb = lower_ascii(body);
    if (starts_with(lb, "0x")) { base = 16; body = body.substr(2); }
    else if (starts_with(lb, "0o")) { base = 8; body = body.substr(2); }
    else if (starts_with(lb, "0b")) { base = 2; body = body.substr(2); }
    else if (body.size() > 1 && body[0] == '0') {
        for (char c : body) if (c != '0') return false;
    }
    if (body.empty()) return false;
    unsigned long long v = 0;
    for (char c : body) {
        int d = hexval(c);
        if (d < 0 || d >= base) return false;
        if (v > (std::numeric_limits<unsigned long long>::max() - unsigned(d)) / unsigned(base)) return false;
        v = v * unsigned(base) + unsigned(d);
    }
    if (neg) {
        if (v > (1ULL << 63)) return false;
        out = v == (1ULL << 63) ? std::numeric_limits<long long>::min() : -static_cast<long long>(v);
    } else {
        if (v >= (1ULL << 63)) return false;
        out = static_cast<long long>(v);
    }
    return true;
}

bool parse_double(const std::string& text, double& out) {
    std::string t = lower_ascii(trim(text));
    if (t.empty()) return false;
    if (t == "inf" || t == "+inf" || t == "infinity") { out = std::numeric_limits<double>::infinity(); return true; }
    if (t == "-inf" || t == "-infinity") { out = -std::numeric_limits<double>::infinity(); return true; }
    if (t == "nan" || t == "+nan" || t == "-nan") { out = std::numeric_limits<double>::quiet_NaN(); return true; }
    for (char c : t)
        if (!(std::isdigit((unsigned char)c) || c == '.' || c == 'e' || c == '+' || c == '-' || c == '_')) return false;
    t = replace_all(t, "_", "");
    char* end = nullptr;
    errno = 0;
    out = std::strtod(t.c_str(), &end);
    return end && *end == '\0';
}

std::string timestamp(const char* f) {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[64];
    std::strftime(buf, sizeof buf, f, &tm);
    return buf;
}

}
