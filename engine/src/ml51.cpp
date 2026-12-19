// ShizukaProtect - Lua 5.1.5 backend.
// The whole Lua 5.1 core and the safe standard libraries are compiled into this translation unit
// inside a private namespace, so its symbols never meet the 5.3 or 5.4 interpreters.

// Every header the Lua sources include is included here first, outside the namespace; their
// include guards then make the inner #includes no-ops.
#include <chrono>
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "multilua.hpp"

namespace shz {
namespace ml {
namespace l51 {

#include "../third_party/lua51/lapi.c"
#include "../third_party/lua51/lcode.c"
#include "../third_party/lua51/ldebug.c"
#include "../third_party/lua51/ldo.c"
#include "../third_party/lua51/ldump.c"
#include "../third_party/lua51/lfunc.c"
#include "../third_party/lua51/lgc.c"
#include "../third_party/lua51/llex.c"
#include "../third_party/lua51/lmem.c"
#include "../third_party/lua51/lobject.c"
#include "../third_party/lua51/lopcodes.c"
#include "../third_party/lua51/lparser.c"
#include "../third_party/lua51/lstate.c"
#include "../third_party/lua51/lstring.c"
#include "../third_party/lua51/ltable.c"
#include "../third_party/lua51/ltm.c"
#include "../third_party/lua51/lundump.c"
#include "../third_party/lua51/lvm.c"
#include "../third_party/lua51/lzio.c"
#include "../third_party/lua51/lauxlib.c"
#include "../third_party/lua51/lbaselib.c"
#include "../third_party/lua51/lmathlib.c"
#include "../third_party/lua51/lstrlib.c"
#include "../third_party/lua51/ltablib.c"

#include "ml_common.inc"
#include "ml_list.inc"

static int ml_dump(lua_State* L, std::string& out, bool strip) {
    return luaU_dump(L, clvalue(L->top - 1)->l.p, ml_write, &out, strip ? 1 : 0);
}

static void ml_const(MlOut& o, const Proto* f, int i) {
    if (i < 0 || i >= f->sizek) { o.put("?"); return; }
    const TValue* k = &f->k[i];
    switch (ttype(k)) {
        case LUA_TNIL: o.put("nil"); break;
        case LUA_TBOOLEAN: o.put(bvalue(k) ? "true" : "false"); break;
        case LUA_TNUMBER: o.put(LUA_NUMBER_FMT, nvalue(k)); break;
        case LUA_TSTRING: o.quoted(svalue(k), tsvalue(k)->len); break;
        default: o.put("?");
    }
}

static void ml_rk(MlOut& o, const Proto* f, int x) {
    if (ISK(x)) ml_const(o, f, INDEXK(x));
    else o.put("-");
}

static const char* ml_upname(const Proto* f, int i) {
    return (f->upvalues && i >= 0 && i < f->sizeupvalues && f->upvalues[i]) ? getstr(f->upvalues[i]) : "-";
}

static void ml_function(MlOut& o, const Proto* f, bool main) {
    const Instruction* code = f->code;
    int n = f->sizecode;
    o.put("\n%s <%s:%d,%d> (%d instruction%s)\n", main ? "main" : "function", ml_srcname(f->source ? getstr(f->source) : nullptr),
          f->linedefined, f->lastlinedefined, n, n == 1 ? "" : "s");
    o.put("%d%s param%s, %d slot%s, %d upvalue%s, %d local%s, %d constant%s, %d function%s\n",
          f->numparams, f->is_vararg ? "+" : "", f->numparams == 1 ? "" : "s", f->maxstacksize, f->maxstacksize == 1 ? "" : "s",
          f->nups, f->nups == 1 ? "" : "s", f->sizelocvars, f->sizelocvars == 1 ? "" : "s",
          f->sizek, f->sizek == 1 ? "" : "s", f->sizep, f->sizep == 1 ? "" : "s");
    for (int pc = 0; pc < n && !o.cut; pc++) {
        Instruction i = code[pc];
        OpCode op = GET_OPCODE(i);
        int a = GETARG_A(i), b = GETARG_B(i), c = GETARG_C(i), bx = GETARG_Bx(i), sbx = GETARG_sBx(i);
        int line = (f->lineinfo && pc < f->sizelineinfo) ? f->lineinfo[pc] : 0;
        o.put("\t%d\t", pc + 1);
        if (line > 0) o.put("[%d]\t", line); else o.put("[-]\t");
        if (op >= NUM_OPCODES) { o.put("?(%d)\n", (int)op); continue; }
        o.put("%-9s\t", luaP_opnames[op]);
        switch (getOpMode(op)) {
            case iABC:
                o.put("%d", a);
                if (getBMode(op) != OpArgN) o.put(" %d", ISK(b) ? (-1 - INDEXK(b)) : b);
                if (getCMode(op) != OpArgN) o.put(" %d", ISK(c) ? (-1 - INDEXK(c)) : c);
                break;
            case iABx:
                if (getBMode(op) == OpArgK) o.put("%d %d", a, -1 - bx); else o.put("%d %d", a, bx);
                break;
            case iAsBx:
                if (op == OP_JMP) o.put("%d", sbx); else o.put("%d %d", a, sbx);
                break;
        }
        switch (op) {
            case OP_LOADK: o.put("\t; "); ml_const(o, f, bx); break;
            case OP_GETUPVAL: case OP_SETUPVAL: o.put("\t; %s", ml_upname(f, b)); break;
            case OP_GETGLOBAL: case OP_SETGLOBAL: o.put("\t; "); ml_const(o, f, bx); break;
            case OP_GETTABLE: case OP_SELF: if (ISK(c)) { o.put("\t; "); ml_const(o, f, INDEXK(c)); } break;
            case OP_SETTABLE: case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_POW:
            case OP_EQ: case OP_LT: case OP_LE:
                if (ISK(b) || ISK(c)) { o.put("\t; "); ml_rk(o, f, b); o.put(" "); ml_rk(o, f, c); }
                break;
            case OP_JMP: case OP_FORLOOP: case OP_FORPREP: o.put("\t; to %d", sbx + pc + 2); break;
            case OP_CLOSURE: o.put("\t; function %d", bx); break;
            case OP_SETLIST:
                if (c == 0 && pc + 1 < n) o.put("\t; %d", (int)code[++pc]); else o.put("\t; %d", c);
                break;
            default: break;
        }
        o.put("\n");
    }
    o.put("constants (%d):\n", f->sizek);
    for (int k = 0; k < f->sizek && !o.cut; k++) { o.put("\t%d\t", k + 1); ml_const(o, f, k); o.put("\n"); }
    o.put("locals (%d):\n", f->sizelocvars);
    for (int k = 0; k < f->sizelocvars && !o.cut; k++)
        o.put("\t%d\t%s\t%d\t%d\n", k, f->locvars[k].varname ? getstr(f->locvars[k].varname) : "?",
              f->locvars[k].startpc + 1, f->locvars[k].endpc + 1);
    o.put("upvalues (%d):\n", f->sizeupvalues);
    for (int k = 0; k < f->sizeupvalues && !o.cut; k++) o.put("\t%d\t%s\n", k, ml_upname(f, k));
    for (int k = 0; k < f->sizep && !o.cut; k++) ml_function(o, f->p[k], false);
}

static bool ml_list(const std::string& bc, const std::string& chunk, size_t maxOut, std::string& out, bool& truncated, std::string& err) {
    if (bc.compare(0, 4, "\033Lua") != 0) { err = "not a Lua bytecode chunk"; return false; }
    MlMem mem;
    lua_State* L = lua_newstate(ml_alloc, &mem);
    if (!L) { err = "could not create Lua state"; return false; }
    bool ok = luaL_loadbuffer(L, bc.data(), bc.size(), chunk.c_str()) == 0;
    if (!ok) err = ml_errstr(L);
    else {
        out.clear();
        MlOut o(out, maxOut);
        ml_function(o, clvalue(L->top - 1)->l.p, true);
        truncated = o.cut;
        while (!out.empty() && out[0] == '\n') out.erase(0, 1);
    }
    lua_close(L);
    return ok;
}

}  // namespace l51

const Backend kLua51 = {"5.1", "Lua 5.1.5", 0x51, l51::ml_compile, l51::ml_check, l51::ml_list, l51::ml_run};

}  // namespace ml
}  // namespace shz
