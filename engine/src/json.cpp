// ShizukaProtect - minimal flat JSON (writer + flat-object parser) for the core engine.
#include "json.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace shz {

namespace {

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
}

void appendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
        out += (char)cp;
    } else if (cp < 0x800) {
        out += (char)(0xc0 | cp >> 6);
        out += (char)(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        out += (char)(0xe0 | cp >> 12);
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    } else {
        out += (char)(0xf0 | cp >> 18);
        out += (char)(0x80 | ((cp >> 12) & 0x3f));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
}

bool hex4(const std::string& s, size_t i, unsigned& v) {
    if (i + 4 > s.size()) return false;
    v = 0;
    for (size_t k = i; k < i + 4; k++) {
        char c = s[k];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return false;
    }
    return true;
}

bool parseString(const std::string& s, size_t& i, std::string& out) {
    if (i >= s.size() || s[i] != '"') return false;
    i++;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c != '\\') { out += c; continue; }
        if (i >= s.size()) return false;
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
                unsigned cp;
                if (!hex4(s, i, cp)) return false;
                i += 4;
                if (cp >= 0xd800 && cp < 0xdc00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    unsigned lo;
                    if (hex4(s, i + 2, lo) && lo >= 0xdc00 && lo < 0xe000) {
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                        i += 6;
                    }
                }
                appendUtf8(out, cp);
                break;
            }
            default: return false;
        }
    }
    return false;
}

size_t utf8Len(const std::string& s, size_t i) {
    unsigned char c = s[i];
    size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (n == 0 || i + n > s.size()) return 0;
    for (size_t k = 1; k < n; k++)
        if (((unsigned char)s[i + k] >> 6) != 2) return 0;
    return n;
}

}

bool parseFlatObject(const std::string& s, JObject& out) {
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') return false;
    i++;
    skipWs(s, i);
    if (i < s.size() && s[i] == '}') {
        i++;
        skipWs(s, i);
        return i == s.size();
    }
    while (i < s.size()) {
        std::string k;
        skipWs(s, i);
        if (!parseString(s, i, k)) return false;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        i++;
        skipWs(s, i);
        JValue v;
        if (i < s.size() && s[i] == '"') {
            v.kind = JValue::String;
            if (!parseString(s, i, v.str)) return false;
        } else if (s.compare(i, 4, "true") == 0) {
            v.kind = JValue::Bool; v.b = true; i += 4;
        } else if (s.compare(i, 5, "false") == 0) {
            v.kind = JValue::Bool; v.b = false; i += 5;
        } else if (s.compare(i, 4, "null") == 0) {
            i += 4;
        } else {
            size_t st = i;
            while (i < s.size() && (isdigit((unsigned char)s[i]) || s[i] == '-' || s[i] == '+' || s[i] == '.' || s[i] == 'e' || s[i] == 'E')) i++;
            if (st == i) return false;
            std::string n = s.substr(st, i - st);
            v.kind = JValue::Number;
            v.num = strtod(n.c_str(), nullptr);
            v.integer = strtoll(n.c_str(), nullptr, 10);
        }
        out[k] = v;
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') { i++; continue; }
        if (i < s.size() && s[i] == '}') {
            // Only whitespace may follow the closing brace ("{...}junk" must be rejected).
            i++;
            skipWs(s, i);
            return i == s.size();
        }
        return false;
    }
    return false;
}

std::string jsonString(const std::string& s) {
    std::string o = "\"";
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        if (c < 0x80) {
            switch (c) {
                case '"': o += "\\\""; break;
                case '\\': o += "\\\\"; break;
                case '\n': o += "\\n"; break;
                case '\r': o += "\\r"; break;
                case '\t': o += "\\t"; break;
                default:
                    if (c < 0x20 || c == 0x7f) {
                        char b[8];
                        snprintf(b, sizeof b, "\\u%04x", c);
                        o += b;
                    } else {
                        o += (char)c;
                    }
            }
            i++;
            continue;
        }
        size_t n = utf8Len(s, i);
        if (n == 0) {
            o += "\xef\xbf\xbd";
            i++;
        } else {
            o.append(s, i, n);
            i += n;
        }
    }
    return o + "\"";
}

std::string base64(const std::string& data) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve((data.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < data.size(); i += 3) {
        unsigned v = (unsigned char)data[i] << 16 | (unsigned char)data[i + 1] << 8 | (unsigned char)data[i + 2];
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63];
    }
    if (i + 1 == data.size()) {
        unsigned v = (unsigned char)data[i] << 16;
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += "==";
    } else if (i + 2 == data.size()) {
        unsigned v = (unsigned char)data[i] << 16 | (unsigned char)data[i + 1] << 8;
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += '=';
    }
    return o;
}

JsonWriter& JsonWriter::key(const std::string& k) {
    if (!body.empty()) body += ',';
    body += jsonString(k) + ':';
    return *this;
}

JsonWriter& JsonWriter::str(const std::string& k, const std::string& v) {
    key(k);
    body += jsonString(v);
    return *this;
}

JsonWriter& JsonWriter::num(const std::string& k, long long v) {
    key(k);
    body += std::to_string(v);
    return *this;
}

JsonWriter& JsonWriter::boolean(const std::string& k, bool v) {
    key(k);
    body += v ? "true" : "false";
    return *this;
}

JsonWriter& JsonWriter::raw(const std::string& k, const std::string& json) {
    key(k);
    body += json;
    return *this;
}

}
