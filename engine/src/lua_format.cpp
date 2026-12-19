// ShizukaProtect - standard Lua 5.3 bytecode primitives.
#include "lua_format.hpp"

#include <cstdio>
#include <regex>

#if defined(_WIN32)
#define popen _popen
#define pclose _pclose
#endif

#include "fsutil.hpp"
#include "strutil.hpp"

#if defined(SHIZUKA_EMBED_LUA)
extern "C" {
#include "lauxlib.h"
#include "lua.h"
}
#endif

namespace shzx {
namespace lua {

const char* VERSION = "1.0.0";

const char* OPNAMES[NUM_OPCODES] = {
    "MOVE", "LOADK", "LOADKX", "LOADBOOL", "LOADNIL", "GETUPVAL", "GETTABUP", "GETTABLE", "SETTABUP", "SETUPVAL",
    "SETTABLE", "NEWTABLE", "SELF", "ADD", "SUB", "MUL", "MOD", "POW", "DIV", "IDIV", "BAND", "BOR", "BXOR", "SHL",
    "SHR", "UNM", "BNOT", "NOT", "LEN", "CONCAT", "JMP", "EQ", "LT", "LE", "TEST", "TESTSET", "CALL", "TAILCALL",
    "RETURN", "FORLOOP", "FORPREP", "TFORCALL", "TFORLOOP", "SETLIST", "CLOSURE", "VARARG", "EXTRAARG"};

int op_by_name(const std::string& upper) {
    for (int i = 0; i < NUM_OPCODES; i++)
        if (upper == OPNAMES[i]) return i;
    return -1;
}

Fmt std_format(int op) {
    switch (op) {
    case LOADK: case LOADKX: case CLOSURE: return iABx;
    case JMP: case FORLOOP: case FORPREP: case TFORLOOP: return iAsBx;
    case EXTRAARG: return iAx;
    default: return iABC;
    }
}

bool is_rk_b(int op) { return op == SETTABUP || op == SETTABLE || op == EQ || op == LT || op == LE || (op >= ADD && op <= SHR); }
bool is_rk_c(int op) { return is_rk_b(op) || op == GETTABUP || op == GETTABLE || op == SELF; }
bool is_jump(int op) { return op == JMP || op == FORLOOP || op == FORPREP || op == TFORLOOP; }

bool is_lua_chunk(const Bytes& b) { return b.size() >= 4 && b[0] == 0x1B && b[1] == 'L' && b[2] == 'u' && b[3] == 'a'; }

uint32_t encode_inst(int op, int A, int B, int C, int Bx, int sBx, int Ax, Fmt fmt) {
    uint32_t o = uint32_t(op) & 0x3F;
    switch (fmt) {
    case iABC: return o | ((uint32_t(A) & 0xFF) << 6) | ((uint32_t(C) & 0x1FF) << 14) | ((uint32_t(B) & 0x1FF) << 23);
    case iABx: return o | ((uint32_t(A) & 0xFF) << 6) | ((uint32_t(Bx) & 0x3FFFF) << 14);
    case iAsBx: return o | ((uint32_t(A) & 0xFF) << 6) | ((uint32_t(sBx + MAXARG_sBx) & 0x3FFFF) << 14);
    default: return o | ((uint32_t(Ax) & 0x3FFFFFF) << 6);
    }
}

const uint8_t* BinaryReader::take(size_t n) {
    if (pos + n > d_.size() || pos + n < pos)
        throw FormatError(fmt("unexpected end of data at offset %zu (need %zu bytes, file is %zu)", pos, n, d_.size()));
    const uint8_t* p = d_.data() + pos;
    pos += n;
    return p;
}

uint8_t BinaryReader::byte() { return *take(1); }
int32_t BinaryReader::int32() { return int32_t(rd32(take(4))); }
uint32_t BinaryReader::uint32() { return rd32(take(4)); }
int64_t BinaryReader::int64() { return int64_t(rd64(take(8))); }
double BinaryReader::dbl() {
    uint64_t u = rd64(take(8));
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}
Bytes BinaryReader::bytes(size_t n) {
    const uint8_t* p = take(n);
    return Bytes(p, p + n);
}

int32_t BinaryReader::count(const char* what, int64_t limit) {
    size_t at = pos;
    int32_t n = int32();
    if (n < 0 || n > limit || size_t(n) > d_.size())
        throw FormatError(fmt("implausible %s count %d at offset %zu", what, n, at));
    return n;
}

LStr BinaryReader::lua_string(int sizet) {
    uint64_t sz = byte();
    if (sz == 0xFF) sz = sizet == 8 ? rd64(take(8)) : uint64_t(rd32(take(4)));
    if (sz == 0) return std::nullopt;
    if (sz - 1 > d_.size()) throw FormatError(fmt("unexpected end of data at offset %zu (need %llu bytes, file is %zu)", pos,
                                                  (unsigned long long)(sz - 1), d_.size()));
    return bytes(size_t(sz - 1));
}

void put_lua_string(Bytes& out, const LStr& s, int sizet) {
    if (!s) {
        out.push_back(0);
        return;
    }
    uint64_t sz = s->size() + 1;
    if (sz < 0xFF) {
        out.push_back(uint8_t(sz));
    } else {
        out.push_back(0xFF);
        if (sizet == 8) put64(out, sz);
        else put32(out, uint32_t(sz));
    }
    append(out, *s);
}

bool have_embedded_lua() {
#if defined(SHIZUKA_EMBED_LUA)
    return true;
#else
    return false;
#endif
}

#if defined(SHIZUKA_EMBED_LUA)
static int dump_writer(lua_State*, const void* p, size_t sz, void* ud) {
    auto* out = static_cast<Bytes*>(ud);
    const uint8_t* b = static_cast<const uint8_t*>(p);
    out->insert(out->end(), b, b + sz);
    return 0;
}
#endif

Bytes set_main_source(const Bytes& chunk, const Bytes& source) {
    if (chunk.size() <= size_t(HEADER_SIZE + 1) || !is_lua_chunk(chunk)) return chunk;
    int sizet = chunk[HEADER_SIZET_OFFSET];
    BinaryReader r(chunk);
    r.pos = HEADER_SIZE + 1;
    try {
        r.lua_string(sizet);
    } catch (const FormatError&) {
        return chunk;
    }
    Bytes out(chunk.begin(), chunk.begin() + HEADER_SIZE + 1);
    put_lua_string(out, source, sizet);
    out.insert(out.end(), chunk.begin() + long(r.pos), chunk.end());
    return out;
}

#if !defined(SHIZUKA_EMBED_LUA)
static std::string find_luac53() {
#if defined(_WIN32)
    return {};
#else
    for (const char* name : {"luac5.3", "luac53", "luac"}) {
        std::string cmd = std::string("command -v ") + name + " 2>/dev/null";
        FILE* p = popen(cmd.c_str(), "r");
        if (!p) continue;
        char buf[512] = {0};
        std::string path = fgets(buf, sizeof buf, p) ? trim(buf) : "";
        pclose(p);
        if (path.empty()) continue;
        FILE* v = popen(("'" + path + "' -v 2>&1").c_str(), "r");
        if (!v) continue;
        std::string ver = fgets(buf, sizeof buf, v) ? buf : "";
        pclose(v);
        if (ver.find("5.3") != std::string::npos) return path;
    }
    return {};
#endif
}
#endif

Bytes normalize_source(const Bytes& in) {
    // UTF-16 (with BOM) -> UTF-8, strip a UTF-8 BOM, and blank a leading "#!" / "#" line
    // (as luaL_loadfile does; line numbers are preserved).
    std::string s(reinterpret_cast<const char*>(in.data()), in.size());
    auto u = [&](size_t i) { return (unsigned char)s[i]; };
    if (s.size() >= 2 && ((u(0) == 0xFF && u(1) == 0xFE) || (u(0) == 0xFE && u(1) == 0xFF))) {
        bool le = u(0) == 0xFF;
        std::string o;
        o.reserve(s.size());
        auto put = [&](uint32_t cp) {
            if (cp < 0x80) o += char(cp);
            else if (cp < 0x800) { o += char(0xC0 | (cp >> 6)); o += char(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000) { o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
            else { o += char(0xF0 | (cp >> 18)); o += char(0x80 | ((cp >> 12) & 0x3F)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
        };
        auto at = [&](size_t i) -> uint32_t { return le ? (u(i) | (u(i + 1) << 8)) : ((u(i) << 8) | u(i + 1)); };
        for (size_t i = 2; i + 1 < s.size(); i += 2) {
            uint32_t c = at(i);
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.size()) {
                uint32_t d = at(i + 2);
                if (d >= 0xDC00 && d < 0xE000) { put(0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00)); i += 2; continue; }
            }
            put(c >= 0xD800 && c < 0xE000 ? 0xFFFD : c);
        }
        s.swap(o);
    } else if (s.size() >= 3 && u(0) == 0xEF && u(1) == 0xBB && u(2) == 0xBF) {
        s.erase(0, 3);
    }
    if (!s.empty() && s[0] == '#') {
        size_t nl = s.find('\n');
        s.erase(0, nl == std::string::npos ? s.size() : nl);
    }
    return to_bytes(s);
}

Bytes compile_lua(const Bytes& raw_source, const std::string& chunkname) {
    const Bytes source = normalize_source(raw_source);
#if defined(SHIZUKA_EMBED_LUA)
    lua_State* L = luaL_newstate();
    if (!L) throw CompileError("could not start Lua (out of memory)");
    int rc = luaL_loadbufferx(L, reinterpret_cast<const char*>(source.data()), source.size(), chunkname.c_str(), "t");
    if (rc != LUA_OK) {
        std::string msg = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
        lua_close(L);
        throw CompileError(msg);
    }
    Bytes out;
    lua_dump(L, dump_writer, &out, 0);
    lua_close(L);
    return out;
#else
    std::string luac = find_luac53();
    if (luac.empty()) throw CompileError("no Lua 5.3 compiler: this build has no embedded Lua; install luac5.3.");
    namespace fsx = ::shzx::fs;
    fsx::path dir = fsx::temp_directory_path() / ("shizuka_" + std::to_string(std::rand()));
    fsx::create_directories(dir);
    fsx::path in = dir / "in.lua", outp = dir / "out.luac";
    write_file(in, source);
    std::string cmd = "'" + luac + "' -o '" + path_str(outp) + "' '" + path_str(in) + "' 2>&1";
    FILE* p = popen(cmd.c_str(), "r");
    std::string err;
    char buf[512];
    while (p && fgets(buf, sizeof buf, p)) err += buf;
    int rc = p ? pclose(p) : -1;
    if (rc != 0) {
        std::error_code ec;
        fsx::remove_all(dir, ec);
        std::string cn = chunkname;
        if (!cn.empty() && (cn[0] == '@' || cn[0] == '=')) cn = cn.substr(1);
        throw CompileError(replace_all(trim(err), path_str(in), cn));
    }
    Bytes chunk = read_file(outp);
    std::error_code ec;
    fsx::remove_all(dir, ec);
    return set_main_source(chunk, to_bytes(chunkname));
#endif
}

std::pair<bool, std::string> verify_chunk(const Bytes& chunk) {
#if defined(SHIZUKA_EMBED_LUA)
    lua_State* L = luaL_newstate();
    if (!L) return {false, "could not start Lua"};
    int rc = luaL_loadbufferx(L, reinterpret_cast<const char*>(chunk.data()), chunk.size(), "=chunk", "b");
    std::string msg = rc == LUA_OK ? "ok" : (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
    lua_close(L);
    return {rc == LUA_OK, msg};
#else
    (void)chunk;
    return {true, "no verification (built without embedded Lua)"};
#endif
}

std::string decode_text(const Bytes& raw) {
    if (raw.size() >= 2 && ((raw[0] == 0xFF && raw[1] == 0xFE) || (raw[0] == 0xFE && raw[1] == 0xFF))) {
        bool le = raw[0] == 0xFF;
        std::u16string u;
        for (size_t i = 2; i + 1 < raw.size(); i += 2) u += le ? char16_t(raw[i] | (raw[i + 1] << 8)) : char16_t((raw[i] << 8) | raw[i + 1]);
        return utf16_to_utf8(u);
    }
    size_t start = raw.size() >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF ? 3 : 0;
    std::string s(raw.begin() + long(start), raw.end());
    if (valid_utf8(s)) return s;
    return latin1_to_utf8(raw.data(), raw.size());
}

// Returns the open long-bracket level ([[ ]], [==[ ]==], --[[ ]]) left at end of line, or -1 if none.
// Used so cleanup does not touch the inside of long strings and comments.
static int long_bracket_state(const std::string& l, int lvl) {
    size_t i = 0, n = l.size();
    auto open_at = [&](size_t j) -> int {
        size_t k = j + 1;
        int e = 0;
        while (k < n && l[k] == '=') e++, k++;
        return (k < n && l[k] == '[') ? e : -1;
    };
    while (i < n) {
        if (lvl >= 0) {
            size_t c = l.find(']', i);
            if (c == std::string::npos) return lvl;
            size_t k = c + 1;
            int e = 0;
            while (k < n && l[k] == '=') e++, k++;
            if (e == lvl && k < n && l[k] == ']') {
                lvl = -1;
                i = k + 1;
            } else {
                i = c + 1;
            }
            continue;
        }
        char ch = l[i];
        if (ch == '-' && i + 1 < n && l[i + 1] == '-') {
            if (i + 2 < n && l[i + 2] == '[') {
                int e = open_at(i + 2);
                if (e >= 0) {
                    lvl = e;
                    i += 2 + size_t(e) + 2;
                    continue;
                }
            }
            return -1;
        }
        if (ch == '"' || ch == '\'') {
            size_t k = i + 1;
            while (k < n && l[k] != ch) k += (l[k] == '\\') ? 2 : 1;
            i = k + 1;
            continue;
        }
        if (ch == '[') {
            int e = open_at(i);
            if (e >= 0) {
                lvl = e;
                i += size_t(e) + 2;
                continue;
            }
        }
        i++;
    }
    return lvl;
}

std::pair<bool, std::string> cleanup_source(const std::string& inp, std::string outp) {
    if (outp.empty()) {
        fs::path p = u8path(inp);
        std::string ext = path_str(p.extension());
        fs::path base = p;
        base.replace_extension();
        outp = path_str(base) + "_clean" + (ext.empty() ? ".lua" : ext);
    }
    try {
        std::string content = decode_text(read_file(u8path(inp)));
        static const std::regex self_assign(R"(^\s*(\w+)\s*=\s*\1\s*;?\s*$)");
        static const std::regex pair_assign(R"(^\s*local\s+(\w+)\s*,\s*(\w+)\s*=\s*\1\s*,\s*\2\s*;?\s*$)");
        const char* invisible[] = {"\xEF\xBB\xBF", "\xE2\x80\x8B", "\xE2\x80\x8C", "\xE2\x80\x8D", "\xE2\x81\xA0"};
        std::vector<std::string> lines, cleaned;
        std::string cur;
        for (size_t i = 0; i < content.size(); i++) {
            char c = content[i];
            if (c == '\r' || c == '\n') {
                lines.push_back(cur);
                cur.clear();
                if (c == '\r' && i + 1 < content.size() && content[i + 1] == '\n') i++;
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) lines.push_back(cur);
        int removed = 0, lvl = -1;
        for (auto line : lines) {
            int before = lvl;
            lvl = long_bracket_state(line, lvl);
            if (before >= 0) {  // a line inside a long string/comment: kept as-is
                cleaned.push_back(line);
                continue;
            }
            for (auto inv : invisible) line = replace_all(line, inv, "");
            if (lvl < 0)
                while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
            // libstdc++ regex is recursive: very long lines overflow the stack. Assignment lines are short.
            if (lvl < 0 && line.size() < 256 && (std::regex_match(line, self_assign) || std::regex_match(line, pair_assign))) {
                removed++;
                continue;
            }
            if (line.empty() && (cleaned.empty() || cleaned.back().empty())) continue;
            cleaned.push_back(line);
        }
        std::string text = join(cleaned, "\n");
        while (!text.empty() && text.back() == '\n') text.pop_back();
        write_text(u8path(outp), text + "\n");
        return {true, fmt("%s (%d redundant lines removed)", outp.c_str(), removed)};
    } catch (const std::exception& e) {
        return {false, e.what()};
    }
}

}
}
