// ShizukaProtect - stand-ins for Luau library functions. See luau_library.hpp.
//
// Each one gives the results of the original for the same arguments, edge cases included, and
// fails where it fails; the text of an error is worded like Lua's own. Counts, rounded numbers
// and bit patterns are Lua integers, so that they print as they do in Luau; a product is taken
// as a float (* 1.0), because integers would wrap around. Where that is out of reach there is no
// stand-in, or libraryNote says what differs.
#include "luau_library.hpp"

#include <cstring>
#include <set>

namespace shz {

namespace {

struct Piece {
    const char* name;
    const char* needs;  // names of shared pieces, separated by spaces
    const char* code;   // for a stand-in, $ is the name of its local
};

// Used by the stand-ins only, inside a block of their own. A piece may need those above it.
const Piece kShared[] = {
    {"error", "", "local error = error"},
    {"type", "", "local type = type"},
    {"next", "", "local next = next"},
    {"rawget", "", "local rawget = rawget"},
    {"rawlen", "", "local rawlen = rawlen"},
    {"meta", "", "local getmetatable, setmetatable, pcall = getmetatable, setmetatable, pcall"},
    {"tonumber", "", "local tonumber = tonumber"},
    {"tostring", "", "local tostring = tostring"},
    {"select", "", "local select = select"},
    {"find", "", "local find, sub = string.find, string.sub"},
    {"floor", "", "local floor, ceil = math.floor, math.ceil"},
    {"abs", "", "local abs = math.abs"},
    {"log", "", "local log = math.log"},
    {"atan", "", "local atan = math.atan"},
    {"kind", "", "local kind = math.type"},
    // Level 4 is the caller of a stand-in whose argument is checked by one of the functions below.
    {"bad", "error", "local function bad(why, i, f, level) error(\"bad argument #\" .. i .. \" to '\" .. f .. \"' (\" .. why .. \")\", level or 4) end"},
    {"num", "bad type tonumber", "local function num(v, i, f) return tonumber(v) or bad(\"number expected, got \" .. type(v), i, f) end"},
    // Cut towards zero, as a C int; what does not fit becomes the smallest one.
    {"int", "bad type tonumber floor",
     "local function int(v, i, f) local n = tonumber(v) or bad(\"number expected, got \" .. type(v), i, f); "
     "n = n >= 0 and floor(n) or ceil(n); return n >= -0x80000000 and n < 0x80000000 and n or -0x80000000 end"},
    {"u32", "bad type tonumber floor kind",
     "local function u32(v, i, f) local n = tonumber(v) or bad(\"number expected, got \" .. type(v), i, f); "
     "if kind(n) == \"float\" then n = n >= 0 and floor(n) or ceil(n); if kind(n) == \"float\" then return 0 end end return n & 0xFFFFFFFF end"},
    {"tab", "bad type", "local function tab(v, i, f) if type(v) ~= \"table\" then bad(\"table expected, got \" .. type(v), i, f) end end"},
    {"fun", "bad type", "local function fun(v, i, f) if type(v) ~= \"function\" then bad(\"function expected, got \" .. type(v), i, f) end end"},
    {"str", "bad type tostring",
     "local function str(v, i, f) return type(v) == \"string\" and v or type(v) == \"number\" and tostring(v) or bad(\"string expected, got \" .. type(v), i, f) end"},
    // Setting the metatable a table already has changes nothing, and fails if it is protected.
    {"open", "bad meta", "local function open(t, f) if not pcall(setmetatable, t, getmetatable(t)) then bad(\"table has a protected metatable\", 1, f) end end"},
    {"frozen", "meta", "local frozen = setmetatable({}, {__mode = \"k\"})"},
    {"field", "bad int",
     "local function field(p, w, i, f) p, w = int(p, i, f), w == nil and 1 or int(w, i + 1, f); "
     "if p < 0 then bad(\"field cannot be negative\", i, f) elseif w < 1 then bad(\"width must be positive\", i + 1, f) "
     "elseif p + w > 32 then bad(\"field reaches past bit 31\", i, f) end return p, (1 << w) - 1 end"},
};

const Piece kStandIns[] = {
    {"unpack", "", "$ = table.unpack"},
    {"typeof", "", "$ = type"},

    {"table.create", "bad int",
     "function $(n, v) n = int(n, 1, \"create\"); if n < 0 or n > 0x4000000 then bad(\"size out of range\", 1, \"create\", 3) end "
     "local t = {}; if v ~= nil then for i = 1, n do t[i] = v end end return t end"},
    {"table.find", "bad int tab rawget",
     "function $(t, v, i) tab(t, 1, \"find\"); i = i == nil and 1 or int(i, 3, \"find\"); if i < 1 then bad(\"index out of range\", 3, \"find\", 3) end "
     "local x = rawget(t, i); while x ~= nil do if x == v then return i end i = i + 1; x = rawget(t, i) end return nil end"},
    {"table.clone", "tab open meta next",
     "function $(t) tab(t, 1, \"clone\"); open(t, \"clone\"); local c = {}; for k, v in next, t do c[k] = v end return setmetatable(c, getmetatable(t)) end"},
    {"table.clear", "tab next", "function $(t) tab(t, 1, \"clear\"); for k in next, t do t[k] = nil end end"},
    {"table.freeze", "bad tab open frozen",
     "function $(t) tab(t, 1, \"freeze\"); if frozen[t] then bad(\"table is already frozen\", 1, \"freeze\", 3) end open(t, \"freeze\"); frozen[t] = true; return t end"},
    {"table.isfrozen", "tab frozen", "function $(t) tab(t, 1, \"isfrozen\"); return frozen[t] or false end"},
    {"table.getn", "tab rawlen", "function $(t) tab(t, 1, \"getn\"); return rawlen(t) end"},
    {"table.maxn", "tab next type",
     "function $(t) tab(t, 1, \"maxn\"); local m = 0; for k in next, t do if type(k) == \"number\" and k > m then m = k end end return m end"},
    {"table.foreach", "tab fun next",
     "function $(t, f) tab(t, 1, \"foreach\"); fun(f, 2, \"foreach\"); for k, v in next, t do local r = f(k, v); if r ~= nil then return r end end end"},
    {"table.foreachi", "tab fun rawget rawlen",
     "function $(t, f) tab(t, 1, \"foreachi\"); fun(f, 2, \"foreachi\"); for i = 1, rawlen(t) do local r = f(i, rawget(t, i)); if r ~= nil then return r end end end"},

    {"string.split", "str find",
     "function $(s, by) s, by = str(s, 1, \"split\"), by == nil and \",\" or str(by, 2, \"split\"); local t, n, from = {}, 0, 1; "
     "if by == \"\" then for i = 1, #s do t[i] = sub(s, i, i) end return t end "
     "while true do local a, b = find(s, by, from, true); n = n + 1; t[n] = sub(s, from, (a or 0) - 1); if not a then return t end from = b + 1 end end"},

    {"math.clamp", "bad num",
     "function $(x, lo, hi) x, lo, hi = num(x, 1, \"clamp\"), num(lo, 2, \"clamp\"), num(hi, 3, \"clamp\"); "
     "if not (lo <= hi) then bad(\"max is below min\", 3, \"clamp\", 3) end return x < lo and lo or x > hi and hi or x end"},
    {"math.sign", "num", "function $(x) x = num(x, 1, \"sign\"); return x > 0 and 1 or x < 0 and -1 or 0 end"},
    // Halves go away from zero, and the sign of a zero stays.
    {"math.round", "num floor abs",
     "function $(x) x = num(x, 1, \"round\"); local a = abs(x); local r = floor(a); if a - r >= 0.5 then r = r + 1 end "
     "if r == 0 then return (x < 0 or 1 / x < 0) and -0.0 or 0 end return x < 0 and -r or r end"},
    {"math.lerp", "num",
     "function $(a, b, t) a, b, t = num(a, 1, \"lerp\"), num(b, 2, \"lerp\"), num(t, 3, \"lerp\"); return t == 1 and b or a + (b - a) * (t * 1.0) end"},
    {"math.map", "num",
     "function $(x, a, b, c, d) x, a, b, c, d = num(x, 1, \"map\"), num(a, 2, \"map\"), num(b, 3, \"map\"), num(c, 4, \"map\"), num(d, 5, \"map\"); "
     "return c + (x - a) * 1.0 * (d - c) / (b - a) end"},
    {"math.isnan", "num", "function $(x) x = num(x, 1, \"isnan\"); return x ~= x end"},
    {"math.isinf", "num", "function $(x) x = num(x, 1, \"isinf\"); return x == 1 / 0 or x == -1 / 0 end"},
    {"math.isfinite", "num", "function $(x) x = num(x, 1, \"isfinite\"); return x > -1 / 0 and x < 1 / 0 end"},
    {"math.pow", "num", "function $(x, y) return num(x, 1, \"pow\") ^ num(y, 2, \"pow\") end"},
    {"math.log10", "num log", "function $(x) x = num(x, 1, \"log10\"); return (log(x, 10)) end"},
    {"math.atan2", "num atan", "function $(y, x) y, x = num(y, 1, \"atan2\"), num(x, 2, \"atan2\"); return (atan(y, x)) end"},
    // Every step but the last is exact, so a tiny result is rounded once.
    {"math.ldexp", "num int",
     "function $(x, e) x, e = num(x, 1, \"ldexp\") * 1.0, int(e, 2, \"ldexp\"); if x == 0 or x ~= x or x - x ~= 0 then return x end "
     "while e > 1023 and x - x == 0 do x = x * 2.0 ^ 1023; e = e - 1023 end "
     "while e < -1074 and (x >= 1 or x <= -1) do x = x * 2.0 ^ -1000; e = e + 1000 end "
     "return e > 1023 and x or x * 2.0 ^ e end"},
    {"math.frexp", "num floor abs log",
     "function $(x) x = num(x, 1, \"frexp\") * 1.0; if x == 0 or x - x ~= 0 then return x, 0 end "
     "local e = 0; if abs(x) < 2.0 ^ -1022 then x = x * 2.0 ^ 54; e = -54 end "
     "local n = floor(log(abs(x), 2)) + 1; x = x * 2.0 ^ -n; if abs(x) >= 1 then x = x / 2; n = n + 1 elseif abs(x) < 0.5 then x = x * 2; n = n - 1 end "
     "return x, n + e end"},
    {"math.e", "", "$ = 2.718281828459045"},
    {"math.phi", "", "$ = 1.618033988749895"},
    {"math.sqrt2", "", "$ = 1.4142135623730951"},
    {"math.tau", "", "$ = 6.283185307179586"},
    {"math.nan", "", "$ = -(0 / 0)"},

    {"bit32.band", "u32 select",
     "function $(...) local r = 0xFFFFFFFF; for i = 1, select(\"#\", ...) do r = r & u32((select(i, ...)), i, \"band\") end return r end"},
    {"bit32.bor", "u32 select",
     "function $(...) local r = 0; for i = 1, select(\"#\", ...) do r = r | u32((select(i, ...)), i, \"bor\") end return r end"},
    {"bit32.bxor", "u32 select",
     "function $(...) local r = 0; for i = 1, select(\"#\", ...) do r = r ~ u32((select(i, ...)), i, \"bxor\") end return r end"},
    {"bit32.btest", "u32 select",
     "function $(...) local r = 0xFFFFFFFF; for i = 1, select(\"#\", ...) do r = r & u32((select(i, ...)), i, \"btest\") end return r ~= 0 end"},
    {"bit32.bnot", "u32", "function $(x) return u32(x, 1, \"bnot\") ~ 0xFFFFFFFF end"},
    // Lua's own shifts already turn round for a negative count and give 0 past bit 63.
    {"bit32.lshift", "u32 int", "function $(x, n) return u32(x, 1, \"lshift\") << int(n, 2, \"lshift\") & 0xFFFFFFFF end"},
    {"bit32.rshift", "u32 int", "function $(x, n) return u32(x, 1, \"rshift\") >> int(n, 2, \"rshift\") & 0xFFFFFFFF end"},
    {"bit32.arshift", "u32 int",
     "function $(x, n) x, n = u32(x, 1, \"arshift\"), int(n, 2, \"arshift\"); if n < 0 then return x << -n & 0xFFFFFFFF end "
     "return ((x ~ 0x80000000) - 0x80000000) // (1 << (n > 31 and 31 or n)) & 0xFFFFFFFF end"},
    {"bit32.lrotate", "u32 int",
     "function $(x, n) x, n = u32(x, 1, \"lrotate\"), int(n, 2, \"lrotate\") % 32; return (x << n | x >> (32 - n)) & 0xFFFFFFFF end"},
    {"bit32.rrotate", "u32 int",
     "function $(x, n) x, n = u32(x, 1, \"rrotate\"), int(n, 2, \"rrotate\") % 32; return (x >> n | x << (32 - n)) & 0xFFFFFFFF end"},
    {"bit32.extract", "u32 field",
     "function $(x, p, w) x = u32(x, 1, \"extract\"); local m; p, m = field(p, w, 2, \"extract\"); return x >> p & m end"},
    {"bit32.replace", "u32 field",
     "function $(x, v, p, w) x, v = u32(x, 1, \"replace\"), u32(v, 2, \"replace\"); local m; p, m = field(p, w, 3, \"replace\"); "
     "return x & ~(m << p) | (v & m) << p end"},
    {"bit32.countlz", "u32", "function $(x) x = u32(x, 1, \"countlz\"); local n = 32; while x > 0 do x = x >> 1; n = n - 1 end return n end"},
    {"bit32.countrz", "u32",
     "function $(x) x = u32(x, 1, \"countrz\"); if x == 0 then return 32 end local n = 0; while x & 1 == 0 do x = x >> 1; n = n + 1 end return n end"},
    {"bit32.byteswap", "u32",
     "function $(x) x = u32(x, 1, \"byteswap\"); return x << 24 & 0xFF000000 | x << 8 & 0xFF0000 | x >> 8 & 0xFF00 | x >> 24 end"},
};

// General-purpose names that are not worth, or not open to, a faithful stand-in.
const std::set<std::string> kMissing = {
    "math.noise", "math.sinh", "math.cosh", "math.tanh", "debug.info", "coroutine.finally",
    "buffer.create", "buffer.fromstring", "vector.create", "vector.zero", "vector.one"};

const Piece* standIn(const std::string& name) {
    static const std::map<std::string, const Piece*> index = [] {
        std::map<std::string, const Piece*> m;
        for (const Piece& p : kStandIns) m[p.name] = &p;
        return m;
    }();
    auto it = index.find(name);
    return it == index.end() ? nullptr : it->second;
}

void addNeeds(const char* needs, std::set<std::string>& out) {
    for (const char* p = needs; *p;) {
        size_t n = std::strcspn(p, " ");
        out.insert(std::string(p, n));
        p += n + (p[n] == ' ');
    }
}

}  // namespace

bool hasStandIn(const std::string& name) { return standIn(name) != nullptr; }

std::string libraryNote(const std::string& name) {
    if (name == "table.freeze") return "Lua cannot lock a table: the table.freeze added here only marks it, and later writes to it succeed";
    if (name == "table.isfrozen") return "the table.isfrozen added here knows only the tables that this file froze";
    if (name == "bit32") return "the bit32 table is used as a value here, and Lua 5.3 and 5.4 have no such table";
    if (kMissing.count(name)) return name + " is not in Lua 5.3 or 5.4, and nothing was added for it";
    return "";
}

std::string standInCode(const std::map<std::string, std::string>& locals) {
    std::set<std::string> needed;
    std::string names, code;
    for (const auto& l : locals) {
        const Piece* p = standIn(l.first);
        if (!p) continue;
        addNeeds(p->needs, needed);
        names += (names.empty() ? "" : ", ") + l.second;
        code += "; ";
        for (const char* c = p->code; *c; c++) {
            if (*c == '$') code += l.second;
            else code += *c;
        }
    }
    if (names.empty()) return "";
    std::string shared;
    for (size_t i = sizeof kShared / sizeof *kShared; i-- > 0;) {
        if (!needed.count(kShared[i].name)) continue;
        addNeeds(kShared[i].needs, needed);
        shared = std::string("; ") + kShared[i].code + shared;
    }
    return "local " + names + "; do " + (shared + code).substr(2) + " end";
}

}  // namespace shz
