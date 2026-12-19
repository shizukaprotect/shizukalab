// ShizukaProtect - standard Lua 5.3 chunk model (parse / serialize / edit).
//
// Parses a STANDARD Lua 5.3 precompiled chunk (output of luac5.3 / lua_dump) into a Proto tree,
// and serializes it back byte-for-byte. Constants can be edited and the chunk re-emitted. No game
// opcode remap, no XOR, no nibble-swap.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "lua_format.hpp"

namespace shzx {
namespace lua {

enum ConstType { T_NIL = 0, T_BOOL = 1, T_FLOAT = 3, T_STR = 4, T_INT = 19, T_LSTR = 20 };
constexpr size_t SHORT_STR_MAX = 40;

struct Const {
    int type = T_NIL;
    int boolean = 0;
    Bytes raw8;
    int64_t integer = 0;
    Bytes str;
};

struct LocVar {
    LStr name;
    int32_t startpc = 0, endpc = 0;
};

struct Proto {
    LStr source;
    int32_t linedefined = 0, lastlinedefined = 0;
    uint8_t numparams = 0, is_vararg = 0, maxstack = 0;
    std::vector<uint32_t> code;
    std::vector<Const> consts;
    std::vector<std::pair<uint8_t, uint8_t>> upvals;
    std::vector<std::unique_ptr<Proto>> protos;
    std::vector<int32_t> lineinfo;  // standard Lua 5.3: one int per instruction
    std::vector<LocVar> locvars;
    std::vector<LStr> upnames;
};

class LuaChunk {
public:
    static LuaChunk parse(const Bytes& data);
    Bytes serialize() const;
    std::vector<std::pair<std::string, Proto*>> functions() const;
    Proto* find(const std::string& path) const;

    Bytes header;       // the 33-byte standard header, copied verbatim
    int sizet = 8;      // sizeof(size_t) from the header, governs string length prefixes
    uint8_t nupvals = 0;
    std::shared_ptr<Proto> main;
};

struct ConstRef {
    std::string path;
    size_t index;
    int type;
    std::string text;
    std::string type_name() const;
};

std::string escape_bytes(const Bytes& b);
Bytes unescape_text(const std::string& s);
std::string format_const(const Const& c);
std::vector<ConstRef> list_constants(const LuaChunk& chunk);
void set_constant(LuaChunk& chunk, const std::string& path, size_t index, const std::string& text);
std::string disassemble(const LuaChunk& chunk);

}
}
