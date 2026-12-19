// ShizukaProtect - JSON document model (parse/build/serialize) for the inspect/serve layer.
#include "jsonx.hpp"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <stdexcept>

#include "strutil.hpp"

namespace shzx {

static const Json NULL_JSON;

Json::Json(double v) : t_(Number) {
    if (std::isnan(v) || std::isinf(v)) {
        s_ = std::isnan(v) ? "NaN" : (v > 0 ? "Infinity" : "-Infinity");
    } else {
        s_ = repr_double(v);
    }
}

bool Json::as_bool() const {
    if (t_ != Bool) throw std::runtime_error("JSON: bool bekleniyordu");
    return b_;
}

long long Json::as_int() const {
    if (t_ == Bool) return b_ ? 1 : 0;
    if (t_ != Number) throw std::runtime_error("JSON: expected a number");
    if (s_.find_first_of(".eE") != std::string::npos) {
        double d = std::strtod(s_.c_str(), nullptr);
        if (!std::isfinite(d) || d < -9.2e18 || d > 9.2e18) throw std::runtime_error("JSON: integer out of range: " + s_);
        if (d != std::floor(d)) throw std::runtime_error("JSON: expected an integer: " + s_);
        return static_cast<long long>(d);
    }
    errno = 0;
    char* end = nullptr;
    long long v = std::strtoll(s_.c_str(), &end, 10);
    if (errno) throw std::runtime_error("JSON: integer out of range: " + s_);
    return v;
}

unsigned long long Json::as_uint() const {
    if (t_ != Number) throw std::runtime_error("JSON: expected a number");
    if (!s_.empty() && s_[0] == '-') throw std::runtime_error("JSON: expected a non-negative number: " + s_);
    if (s_.find_first_of(".eE") != std::string::npos) return static_cast<unsigned long long>(as_double());
    errno = 0;
    unsigned long long v = std::strtoull(s_.c_str(), nullptr, 10);
    if (errno) throw std::runtime_error("JSON: integer out of range: " + s_);
    return v;
}

double Json::as_double() const {
    if (t_ == Bool) return b_ ? 1 : 0;
    if (t_ != Number) throw std::runtime_error("JSON: expected a number");
    if (s_ == "NaN") return std::nan("");
    if (s_ == "Infinity") return INFINITY;
    if (s_ == "-Infinity") return -INFINITY;
    return std::strtod(s_.c_str(), nullptr);
}

const std::string& Json::as_string() const {
    if (t_ != String) throw std::runtime_error("JSON: metin bekleniyordu");
    return s_;
}

bool Json::truthy() const {
    switch (t_) {
    case Null: return false;
    case Bool: return b_;
    case Number: return as_double() != 0;
    case String: return !s_.empty();
    case Array: return !arr_.empty();
    case Object: return !obj_.empty();
    }
    return false;
}

void Json::push(Json v) {
    if (t_ == Null) t_ = Array;
    if (t_ != Array) throw std::runtime_error("JSON: dizi bekleniyordu");
    arr_.push_back(std::move(v));
}

bool Json::has(const std::string& k) const { return find(k) != nullptr; }

const Json* Json::find(const std::string& k) const {
    if (t_ != Object) return nullptr;
    for (auto& kv : obj_)
        if (kv.first == k) return &kv.second;
    return nullptr;
}

const Json& Json::at(const std::string& k) const {
    const Json* j = find(k);
    if (!j) throw std::runtime_error("JSON: key '" + k + "' is missing");
    return *j;
}

const Json& Json::get(const std::string& k) const {
    const Json* j = find(k);
    return j ? *j : NULL_JSON;
}

Json& Json::operator[](const std::string& k) {
    if (t_ == Null) t_ = Object;
    if (t_ != Object) throw std::runtime_error("JSON: nesne bekleniyordu");
    for (auto& kv : obj_)
        if (kv.first == k) return kv.second;
    obj_.emplace_back(k, Json());
    return obj_.back().second;
}

void Json::erase(const std::string& k) {
    for (auto it = obj_.begin(); it != obj_.end(); ++it)
        if (it->first == k) { obj_.erase(it); return; }
}

std::string Json::get_str(const std::string& k, const std::string& def) const {
    const Json* j = find(k);
    return j && j->is_string() ? j->s_ : def;
}

long long Json::get_int(const std::string& k, long long def) const {
    const Json* j = find(k);
    return j && (j->is_number() || j->is_bool()) ? j->as_int() : def;
}

bool Json::get_bool(const std::string& k, bool def) const {
    const Json* j = find(k);
    return j && !j->is_null() ? j->truthy() : def;
}

std::string json_quote(const std::string& s) {
    std::string out = "\"";
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
    for (size_t i = 0; i < s.size(); i++) {
        uint8_t c = p[i];
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20 || c == 0x7F) out += fmt("\\u%04x", c);
            else out += char(c);
        }
    }
    return out + "\"";
}

void Json::dump_to(std::string& out, int indent, int level) const {
    auto nl = [&](int lv) {
        if (indent < 0) return;
        out += '\n';
        out.append(size_t(indent * lv), ' ');
    };
    switch (t_) {
    case Null: out += "null"; break;
    case Bool: out += b_ ? "true" : "false"; break;
    case Number: out += s_; break;
    case String: out += json_quote(s_); break;
    case Array:
        if (arr_.empty()) { out += "[]"; break; }
        out += '[';
        for (size_t i = 0; i < arr_.size(); i++) {
            if (i) out += indent < 0 ? ", " : ",";
            nl(level + 1);
            arr_[i].dump_to(out, indent, level + 1);
        }
        nl(level);
        out += ']';
        break;
    case Object:
        if (obj_.empty()) { out += "{}"; break; }
        out += '{';
        for (size_t i = 0; i < obj_.size(); i++) {
            if (i) out += indent < 0 ? ", " : ",";
            nl(level + 1);
            out += json_quote(obj_[i].first);
            out += ": ";
            obj_[i].second.dump_to(out, indent, level + 1);
        }
        nl(level);
        out += '}';
        break;
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    dump_to(out, indent, 0);
    return out;
}

namespace {
struct Parser {
    const std::string& s;
    size_t i = 0;
    int depth = 0;

    [[noreturn]] void fail(const std::string& what) {
        size_t line = 1, col = 1;
        for (size_t k = 0; k < i && k < s.size(); k++) {
            if (s[k] == '\n') { line++; col = 1; } else col++;
        }
        throw std::runtime_error(fmt("JSON error: %s (line %zu, column %zu)", what.c_str(), line, col));
    }
    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
    }
    bool lit(const char* w) {
        size_t n = std::strlen(w);
        if (s.compare(i, n, w) == 0) { i += n; return true; }
        return false;
    }
    uint32_t hex4() {
        if (i + 4 > s.size()) fail("incomplete \\u escape");
        uint32_t v = 0;
        for (int k = 0; k < 4; k++) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
            else fail("invalid \\u escape");
        }
        return v;
    }
    std::string str() {
        i++;
        std::string out;
        while (true) {
            if (i >= s.size()) fail("unterminated string");
            char c = s[i++];
            if (c == '"') break;
            if (c == '\\') {
                if (i >= s.size()) fail("unterminated string");
                char e = s[i++];
                switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        size_t save = i;
                        i += 2;
                        uint32_t lo = hex4();
                        if (lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else i = save;
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: fail("invalid escape sequence");
                }
            } else {
                out += c;
            }
        }
        return out;
    }
    Json value() {
        ws();
        if (i >= s.size()) fail("beklenmeyen dosya sonu");
        char c = s[i];
        if (c == '{') {
            if (++depth > 512) fail("nesting too deep");
            i++;
            Json o = Json::object();
            ws();
            if (i < s.size() && s[i] == '}') { i++; depth--; return o; }
            while (true) {
                ws();
                if (i >= s.size() || s[i] != '"') fail("anahtar bekleniyordu");
                std::string k = str();
                ws();
                if (i >= s.size() || s[i] != ':') fail("':' bekleniyordu");
                i++;
                o.members().emplace_back(std::move(k), value());
                ws();
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == '}') { i++; break; }
                fail("',' ya da '}' bekleniyordu");
            }
            depth--;
            return o;
        }
        if (c == '[') {
            if (++depth > 512) fail("nesting too deep");
            i++;
            Json a = Json::array();
            ws();
            if (i < s.size() && s[i] == ']') { i++; depth--; return a; }
            while (true) {
                a.push(value());
                ws();
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == ']') { i++; break; }
                fail("',' ya da ']' bekleniyordu");
            }
            depth--;
            return a;
        }
        if (c == '"') return Json(str());
        if (lit("true")) return Json(true);
        if (lit("false")) return Json(false);
        if (lit("null")) return Json();
        if (lit("NaN")) return Json::number_text("NaN");
        if (lit("Infinity")) return Json::number_text("Infinity");
        if (lit("-Infinity")) return Json::number_text("-Infinity");
        size_t start = i;
        if (s[i] == '-') i++;
        while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.' || s[i] == 'e' || s[i] == 'E' ||
                                s[i] == '+' || s[i] == '-'))
            i++;
        if (start == i || (i - start == 1 && s[start] == '-')) fail("invalid value");
        // Syntax check: -?digit(.digit)?([eE][+-]?digit)? - text like "1-2-3" would be invalid JSON when written back.
        size_t k = start;
        auto digits = [&]() { size_t b = k; while (k < i && std::isdigit((unsigned char)s[k])) k++; return k > b; };
        if (s[k] == '-') k++;
        bool okn = digits();
        if (okn && k < i && s[k] == '.') { k++; okn = digits(); }
        if (okn && k < i && (s[k] == 'e' || s[k] == 'E')) { k++; if (k < i && (s[k] == '+' || s[k] == '-')) k++; okn = digits(); }
        if (!okn || k != i) fail("invalid number: " + s.substr(start, i - start));
        return Json::number_text(s.substr(start, i - start));
    }
};
}

Json Json::parse(const std::string& text) {
    Parser p{text};
    if (text.size() >= 3 && (uint8_t)text[0] == 0xEF && (uint8_t)text[1] == 0xBB && (uint8_t)text[2] == 0xBF) p.i = 3;
    Json v = p.value();
    p.ws();
    if (p.i != text.size()) p.fail("fazla veri");
    return v;
}

}
