// ShizukaProtect - standard Lua 5.3 bytecode primitives.
//
// This operates on STANDARD Lua 5.3 precompiled chunks (the output of stock luac5.3 / lua_dump):
// identity opcode numbering, no XOR, no nibble-swap, int32-per-instruction line info. There is no
// game-specific opcode remapping here; opcodes are the stock Lua 5.3 numbering.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "common.hpp"

namespace shzx {
namespace lua {

extern const char* VERSION;
// Standard Lua 5.3 header is 33 bytes (lua_Integer and lua_Number are always 8 bytes); the byte at
// HEADER_SIZET_OFFSET is sizeof(size_t), which governs the long-string length prefix.
constexpr int HEADER_SIZE = 33;
constexpr int HEADER_SIZET_OFFSET = 13;
constexpr int NUM_OPCODES = 47;
constexpr int MAXARG_sBx = 131071;
constexpr int BITRK = 0x100;

enum Fmt { iABC, iABx, iAsBx, iAx };
enum Op {
    MOVE, LOADK, LOADKX, LOADBOOL, LOADNIL, GETUPVAL, GETTABUP, GETTABLE, SETTABUP, SETUPVAL, SETTABLE, NEWTABLE, SELF,
    ADD, SUB, MUL, MOD, POW, DIV, IDIV, BAND, BOR, BXOR, SHL, SHR, UNM, BNOT, NOT, LEN, CONCAT, JMP, EQ, LT, LE, TEST,
    TESTSET, CALL, TAILCALL, RETURN, FORLOOP, FORPREP, TFORCALL, TFORLOOP, SETLIST, CLOSURE, VARARG, EXTRAARG
};

extern const char* OPNAMES[NUM_OPCODES];
int op_by_name(const std::string& upper);
Fmt std_format(int op);
bool is_rk_b(int op);
bool is_rk_c(int op);
bool is_jump(int op);

bool is_lua_chunk(const Bytes& b);
uint32_t encode_inst(int op, int A = 0, int B = 0, int C = 0, int Bx = 0, int sBx = 0, int Ax = 0, Fmt fmt = iABC);

using LStr = std::optional<Bytes>;

class BinaryReader {
public:
    explicit BinaryReader(const Bytes& data) : d_(data) {}
    size_t pos = 0;
    uint8_t byte();
    int32_t int32();
    uint32_t uint32();
    int64_t int64();
    double dbl();
    Bytes bytes(size_t n);
    int32_t count(const char* what, int64_t limit = 1 << 24);
    // Standard Lua 5.3 string: 1-byte size (= len+1), or 0xFF followed by a size_t-wide length.
    LStr lua_string(int sizet);
    size_t size() const { return d_.size(); }

private:
    const uint8_t* take(size_t n);
    const Bytes& d_;
};

// Encode a standard Lua 5.3 string (length prefix sized by 'sizet').
void put_lua_string(Bytes& out, const LStr& s, int sizet);

bool have_embedded_lua();
Bytes compile_lua(const Bytes& source, const std::string& chunkname);
// BOM / UTF-16 / leading "#!" cleanup so any Lua source becomes compilable.
Bytes normalize_source(const Bytes& source);
std::pair<bool, std::string> verify_chunk(const Bytes& chunk);
Bytes set_main_source(const Bytes& chunk, const Bytes& source);

std::string decode_text(const Bytes& raw);
std::pair<bool, std::string> cleanup_source(const std::string& inp, std::string outp);

}
}
