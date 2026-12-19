// ShizukaProtect - standard Lua 5.3 chunk model (parse / serialize / edit).
#include "lua_chunk.hpp"

#include <cctype>
#include <cmath>

#include "strutil.hpp"

namespace shzx {
namespace lua {

static std::unique_ptr<Proto> read_proto(BinaryReader& r, int sizet, int depth) {
    if (depth > 200) throw FormatError("nested function depth too deep");
    auto f = std::make_unique<Proto>();
    f->source = r.lua_string(sizet);
    f->linedefined = r.int32();
    f->lastlinedefined = r.int32();
    f->numparams = r.byte();
    f->is_vararg = r.byte();
    f->maxstack = r.byte();
    int32_t n = r.count("instruction");
    f->code.reserve(size_t(n));
    for (int32_t i = 0; i < n; i++) f->code.push_back(r.uint32());
    n = r.count("constant");
    for (int32_t i = 0; i < n; i++) {
        Const c;
        c.type = r.byte();
        switch (c.type) {
        case T_NIL: break;
        case T_BOOL: c.boolean = r.byte(); break;
        case T_FLOAT: c.raw8 = r.bytes(8); break;
        case T_INT: c.integer = r.int64(); break;
        case T_STR:
        case T_LSTR: {
            LStr s = r.lua_string(sizet);
            if (!s) throw FormatError("NULL string constant");
            c.str = *s;
            break;
        }
        default: throw FormatError(fmt("unknown constant type %d", c.type));
        }
        f->consts.push_back(std::move(c));
    }
    n = r.count("upvalue", 255);
    for (int32_t i = 0; i < n; i++) {
        uint8_t a = r.byte();
        uint8_t b = r.byte();
        f->upvals.emplace_back(a, b);
    }
    n = r.count("prototype");
    for (int32_t i = 0; i < n; i++) f->protos.push_back(read_proto(r, sizet, depth + 1));
    // Debug: standard Lua 5.3 stores line info as one int32 per instruction (no delta/abs encoding).
    n = r.count("lineinfo");
    f->lineinfo.reserve(size_t(n));
    for (int32_t i = 0; i < n; i++) f->lineinfo.push_back(r.int32());
    n = r.count("local variable");
    for (int32_t i = 0; i < n; i++) {
        LocVar lv;
        lv.name = r.lua_string(sizet);
        lv.startpc = r.int32();
        lv.endpc = r.int32();
        f->locvars.push_back(std::move(lv));
    }
    n = r.count("upvalue name", 255);
    for (int32_t i = 0; i < n; i++) f->upnames.push_back(r.lua_string(sizet));
    return f;
}

static void write_proto(Bytes& out, const Proto& f, int sizet) {
    put_lua_string(out, f.source, sizet);
    puti32(out, f.linedefined);
    puti32(out, f.lastlinedefined);
    out.push_back(f.numparams);
    out.push_back(f.is_vararg);
    out.push_back(f.maxstack);
    puti32(out, int32_t(f.code.size()));
    for (uint32_t c : f.code) put32(out, c);
    puti32(out, int32_t(f.consts.size()));
    for (auto& c : f.consts) {
        out.push_back(uint8_t(c.type));
        if (c.type == T_BOOL) out.push_back(uint8_t(c.boolean));
        else if (c.type == T_FLOAT) append(out, c.raw8);
        else if (c.type == T_INT) put64(out, uint64_t(c.integer));
        else if (c.type == T_STR || c.type == T_LSTR) put_lua_string(out, c.str, sizet);
    }
    puti32(out, int32_t(f.upvals.size()));
    for (auto& u : f.upvals) {
        out.push_back(u.first);
        out.push_back(u.second);
    }
    puti32(out, int32_t(f.protos.size()));
    for (auto& p : f.protos) write_proto(out, *p, sizet);
    puti32(out, int32_t(f.lineinfo.size()));
    for (int32_t v : f.lineinfo) puti32(out, v);
    puti32(out, int32_t(f.locvars.size()));
    for (auto& lv : f.locvars) {
        put_lua_string(out, lv.name, sizet);
        puti32(out, lv.startpc);
        puti32(out, lv.endpc);
    }
    puti32(out, int32_t(f.upnames.size()));
    for (auto& n : f.upnames) put_lua_string(out, n, sizet);
}

LuaChunk LuaChunk::parse(const Bytes& data) {
    if (!is_lua_chunk(data)) throw FormatError("not a Lua chunk (missing \\x1bLua signature)");
    if (data.size() <= size_t(HEADER_SIZE)) throw FormatError(fmt("Lua chunk is truncated or corrupt (only %zu bytes)", data.size()));
    if (data[4] != 0x53) throw FormatError(fmt("unsupported Lua bytecode version 0x%02X (need 0x53 / Lua 5.3)", (unsigned char)data[4]));
    int sizet = data[HEADER_SIZET_OFFSET];
    if (sizet != 4 && sizet != 8) throw FormatError(fmt("unsupported sizeof(size_t)=%d in header", sizet));
    LuaChunk c;
    c.sizet = sizet;
    BinaryReader r(data);
    r.pos = HEADER_SIZE;
    c.nupvals = r.byte();
    c.main = std::shared_ptr<Proto>(read_proto(r, sizet, 0).release());
    if (r.pos != data.size()) throw FormatError(fmt("%zu trailing bytes (format not recognized)", data.size() - r.pos));
    c.header.assign(data.begin(), data.begin() + HEADER_SIZE);
    return c;
}

Bytes LuaChunk::serialize() const {
    Bytes out = header;
    out.push_back(nupvals);
    write_proto(out, *main, sizet);
    return out;
}

static void walk(const std::string& path, Proto* f, std::vector<std::pair<std::string, Proto*>>& out) {
    out.emplace_back(path, f);
    for (size_t i = 0; i < f->protos.size(); i++) walk(path + "/" + std::to_string(i), f->protos[i].get(), out);
}

std::vector<std::pair<std::string, Proto*>> LuaChunk::functions() const {
    std::vector<std::pair<std::string, Proto*>> out;
    walk("main", main.get(), out);
    return out;
}

Proto* LuaChunk::find(const std::string& path) const {
    for (auto& f : functions())
        if (f.first == path) return f.second;
    throw std::out_of_range("no such function: " + path);
}

std::string ConstRef::type_name() const {
    switch (type) {
    case T_NIL: return "nil";
    case T_BOOL: return "bool";
    case T_FLOAT: return "float";
    case T_INT: return "int";
    case T_STR: case T_LSTR: return "str";
    default: return "?";
    }
}

std::string escape_bytes(const Bytes& b) {
    std::string out;
    size_t i = 0;
    while (i < b.size()) {
        uint8_t c = b[i];
        size_t len = 0;
        uint32_t cp = 0;
        if (c < 0x80) { len = 1; cp = c; }
        else if (c >= 0xC2 && c <= 0xDF) { len = 2; cp = c & 0x1F; }
        else if (c >= 0xE0 && c <= 0xEF) { len = 3; cp = c & 0x0F; }
        else if (c >= 0xF0 && c <= 0xF4) { len = 4; cp = c & 0x07; }
        bool ok = len > 0 && i + len <= b.size();
        for (size_t k = 1; ok && k < len; k++) {
            if ((b[i + k] & 0xC0) != 0x80) ok = false;
            else cp = (cp << 6) | (b[i + k] & 0x3F);
        }
        if (ok && len == 3 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) ok = false;
        if (ok && len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ok = false;
        if (!ok) {
            out += fmt("\\x%02x", c);
            i++;
            continue;
        }
        if (len == 1) {
            if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else if (c < 0x20 || c == 0x7F) out += fmt("\\x%02x", c);
            else out += char(c);
        } else {
            out.append(reinterpret_cast<const char*>(&b[i]), len);
        }
        i += len;
    }
    return out;
}

static int hexd(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Lua 5.3 string escapes (llex.c read_string): \a \b \f \n \r \t \v \\ \" \' \<newline>,
// \xXX, \ddd (up to three DECIMAL digits, at most 255), \z (skips following whitespace) and
// \u{XXX} (UTF-8). Anything else is an error, as in Lua.
Bytes unescape_text(const std::string& s) {
    Bytes out;
    auto bad = [&](size_t at, const std::string& why) {
        return std::invalid_argument(fmt("invalid escape sequence (position %zu): %s; write \\\\ for a backslash", at, why.c_str()));
    };
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c != '\\') {
            out.push_back(uint8_t(c));
            continue;
        }
        size_t at = i;
        if (i + 1 >= s.size()) throw std::invalid_argument("invalid escape sequence: trailing \\ in string");
        char e = s[++i];
        switch (e) {
        case '\n':
            out.push_back('\n');
            if (i + 1 < s.size() && s[i + 1] == '\r') i++;
            break;
        case '\r':
            out.push_back('\n');
            if (i + 1 < s.size() && s[i + 1] == '\n') i++;
            break;
        case '\\': out.push_back('\\'); break;
        case '\'': out.push_back('\''); break;
        case '"': out.push_back('"'); break;
        case 'a': out.push_back(7); break;
        case 'b': out.push_back(8); break;
        case 'f': out.push_back(12); break;
        case 'n': out.push_back(10); break;
        case 'r': out.push_back(13); break;
        case 't': out.push_back(9); break;
        case 'v': out.push_back(11); break;
        case 'x': {
            int a = i + 1 < s.size() ? hexd(s[i + 1]) : -1;
            int b = i + 2 < s.size() ? hexd(s[i + 2]) : -1;
            if (a < 0 || b < 0) throw std::invalid_argument(fmt("invalid escape sequence: invalid \\x escape at position %zu", at));
            out.push_back(uint8_t(a * 16 + b));
            i += 2;
            break;
        }
        case 'z':
            while (i + 1 < s.size() && std::isspace(static_cast<unsigned char>(s[i + 1]))) i++;
            break;
        case 'u': {
            if (i + 1 >= s.size() || s[i + 1] != '{') throw bad(at, "expected '{' after \\u");
            i++;
            uint64_t cp = 0;
            size_t digits = 0;
            while (i + 1 < s.size() && hexd(s[i + 1]) >= 0) {
                cp = cp * 16 + uint64_t(hexd(s[++i]));
                digits++;
                if (cp > 0x7FFFFFFFu) throw bad(at, "UTF-8 value too large");
            }
            if (!digits) throw bad(at, "expected a hex number inside \\u{...}");
            if (i + 1 >= s.size() || s[i + 1] != '}') throw bad(at, "expected '}' at the end of \\u{...");
            i++;
            // luaO_utf8esc: up to 6-byte sequences for values up to 0x7FFFFFFF.
            uint32_t x = uint32_t(cp);
            if (x < 0x80) {
                out.push_back(uint8_t(x));
            } else {
                uint8_t buf[8];
                int n = 1;
                unsigned mfb = 0x3f;
                do {
                    buf[8 - (n++)] = uint8_t(0x80 | (x & 0x3f));
                    x >>= 6;
                    mfb >>= 1;
                } while (x > mfb);
                buf[8 - n] = uint8_t((~mfb << 1) | x);
                out.insert(out.end(), buf + 8 - n, buf + 8);
            }
            break;
        }
        default:
            if (e >= '0' && e <= '9') {
                int v = e - '0';
                for (int k = 0; k < 2 && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9'; k++) v = v * 10 + (s[++i] - '0');
                if (v > 255) throw bad(at, fmt("\\%d is greater than 255 (in Lua \\ddd is decimal)", v));
                out.push_back(uint8_t(v));
            } else {
                throw bad(at, std::string("unknown escape \\") + e);
            }
        }
    }
    return out;
}

std::string format_const(const Const& c) {
    switch (c.type) {
    case T_NIL: return "nil";
    case T_BOOL: return c.boolean ? "true" : "false";
    case T_FLOAT: {
        double d;
        uint64_t u = rd64(c.raw8.data());
        std::memcpy(&d, &u, 8);
        return repr_double(d);
    }
    case T_INT: return std::to_string(c.integer);
    default: return escape_bytes(c.str);
    }
}

std::vector<ConstRef> list_constants(const LuaChunk& chunk) {
    std::vector<ConstRef> out;
    for (auto& f : chunk.functions())
        for (size_t i = 0; i < f.second->consts.size(); i++)
            out.push_back({f.first, i, f.second->consts[i].type, format_const(f.second->consts[i])});
    return out;
}

static bool int_syntax(const std::string& t) {
    std::string s = t;
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) s = s.substr(1);
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c)) && c != '_') return false;
    return true;
}

void set_constant(LuaChunk& chunk, const std::string& path, size_t index, const std::string& text_in) {
    Proto* f = chunk.find(path);
    if (index >= f->consts.size()) throw std::out_of_range(fmt("no constant #%zu (the function has %zu constants)", index, f->consts.size()));
    Const& c = f->consts[index];
    int t = c.type;
    std::string text = (t != T_STR && t != T_LSTR) ? trim(text_in) : text_in;
    if (t == T_NIL) {
        if (text != "nil") throw std::invalid_argument("a nil constant cannot be changed");
        return;
    }
    if (t == T_BOOL) {
        if (text != "true" && text != "false") throw std::invalid_argument("write true or false");
        c.boolean = text == "true" ? 1 : 0;
        return;
    }
    if (t == T_INT || t == T_FLOAT) {
        if (t == T_INT) {
            long long v;
            if (parse_int_auto(text, v)) {
                c = Const{};
                c.type = T_INT;
                c.integer = v;
                return;
            }
            if (int_syntax(text)) throw std::invalid_argument("outside 64-bit integer range");
        }
        double d;
        if (!parse_double(text, d)) throw std::invalid_argument("not a number: '" + text + "'");
        c = Const{};
        c.type = T_FLOAT;
        uint64_t u;
        std::memcpy(&u, &d, 8);
        c.raw8.clear();
        put64(c.raw8, u);
        return;
    }
    Bytes b = unescape_text(text);
    c = Const{};
    c.type = b.size() <= SHORT_STR_MAX ? T_STR : T_LSTR;
    c.str = b;
}

static std::string short_const(const Const& c, size_t n = 30) {
    std::string s = format_const(c);
    if (c.type == T_STR || c.type == T_LSTR) s = "\"" + (utf8_len(s) <= n ? s : utf8_prefix(s, n) + "\xE2\x80\xA6") + "\"";
    return s;
}

static std::string rk_text(int x, const std::vector<Const>& consts) {
    if (x & BITRK) {
        size_t i = size_t(x & 0xFF);
        return fmt("K%zu", i) + (i < consts.size() ? "(" + short_const(consts[i]) + ")" : "(?)");
    }
    return fmt("R%d", x);
}

std::string disassemble(const LuaChunk& chunk) {
    std::vector<std::string> out;
    for (auto& [path, f] : chunk.functions()) {
        std::string src = f->source ? utf8_replace_invalid(f->source->data(), f->source->size()) : "";
        out.push_back("");
        out.push_back(fmt("%s  <%s:%d,%d>  %zu instructions, %d param%s, %d registers, %zu upvalues, %zu constants, %zu functions", path.c_str(),
                          src.c_str(), f->linedefined, f->lastlinedefined, f->code.size(), f->numparams, f->is_vararg ? "+" : "",
                          f->maxstack, f->upvals.size(), f->consts.size(), f->protos.size()));
        for (size_t pc = 0; pc < f->code.size(); pc++) {
            uint32_t ins = f->code[pc];
            int op = int(ins & 0x3F);
            std::string name = op < NUM_OPCODES ? OPNAMES[op] : fmt("OP%d", op);
            int A = int((ins >> 6) & 0xFF), B = int((ins >> 23) & 0x1FF), C = int((ins >> 14) & 0x1FF);
            int Bx = int((ins >> 14) & 0x3FFFF), sBx = Bx - MAXARG_sBx;
            Fmt fm = op < NUM_OPCODES ? std_format(op) : iABC;
            std::string args, note;
            if (fm == iABx) {
                args = fmt("%d %d", A, Bx);
                if (op == LOADK && size_t(Bx) < f->consts.size()) note = short_const(f->consts[size_t(Bx)]);
                else if (op == CLOSURE) note = path + "/" + std::to_string(Bx);
            } else if (fm == iAsBx) {
                args = fmt("%d %d", A, sBx);
                note = fmt("-> %d", int(pc) + 1 + sBx);
            } else if (fm == iAx) {
                args = std::to_string((ins >> 6) & 0x3FFFFFF);
            } else {
                args = fmt("%d %d %d", A, B, C);
                std::vector<std::string> parts;
                if (is_rk_b(op)) parts.push_back(rk_text(B, f->consts));
                if (is_rk_c(op)) parts.push_back(rk_text(C, f->consts));
                note = join(parts, " ");
            }
            std::string line = fmt("  %5zu  [%2d] ", pc + 1, op) + pad_right(name, 10) + " " + pad_right(args, 14) + " " +
                               (note.empty() ? "" : "; " + note);
            while (!line.empty() && line.back() == ' ') line.pop_back();
            out.push_back(line);
        }
    }
    while (!out.empty() && out.front().empty()) out.erase(out.begin());
    return join(out, "\n");
}

}
}
