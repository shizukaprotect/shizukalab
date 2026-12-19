// ShizukaProtect - Lua 5.4.8 backend.
// Built like Lua's own onelua.c (internal functions static), but inside a private namespace so
// its symbols never meet the 5.1 or 5.3 interpreters.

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
namespace l54 {

#define LUA_CORE
#define LUA_LIB
#define ltable_c
#define lvm_c
#include "../third_party/lua54/luaconf.h"
#undef LUAI_FUNC
#undef LUAI_DDEC
#undef LUAI_DDEF
#define LUAI_FUNC static
#define LUAI_DDEC(def) /* empty */
#define LUAI_DDEF static

#include "../third_party/lua54/lzio.c"
#include "../third_party/lua54/lctype.c"
#include "../third_party/lua54/lopcodes.c"
#include "../third_party/lua54/lmem.c"
#include "../third_party/lua54/lundump.c"
#include "../third_party/lua54/ldump.c"
#include "../third_party/lua54/lstate.c"
#include "../third_party/lua54/lgc.c"
#include "../third_party/lua54/llex.c"
#include "../third_party/lua54/lcode.c"
#include "../third_party/lua54/lparser.c"
#include "../third_party/lua54/ldebug.c"
#include "../third_party/lua54/lfunc.c"
#include "../third_party/lua54/lobject.c"
#include "../third_party/lua54/ltm.c"
#include "../third_party/lua54/lstring.c"
#include "../third_party/lua54/ltable.c"
#include "../third_party/lua54/ldo.c"
#include "../third_party/lua54/lvm.c"
#include "../third_party/lua54/lapi.c"
#include "../third_party/lua54/lauxlib.c"
#include "../third_party/lua54/lbaselib.c"
#include "../third_party/lua54/lcorolib.c"
#include "../third_party/lua54/lmathlib.c"
#include "../third_party/lua54/lstrlib.c"
#include "../third_party/lua54/ltablib.c"
#include "../third_party/lua54/lutf8lib.c"
#include "../third_party/lua54/lopnames.h"

#include "ml_common.inc"
#include "ml_list.inc"

static int ml_dump(lua_State* L, std::string& out, bool strip) {
    return lua_dump(L, ml_write, &out, strip ? 1 : 0);
}

static void ml_const(MlOut& o, const Proto* f, int i) {
    if (i < 0 || i >= f->sizek) { o.put("?"); return; }
    const TValue* k = &f->k[i];
    switch (ttypetag(k)) {
        case LUA_VNIL: o.put("nil"); break;
        case LUA_VFALSE: o.put("false"); break;
        case LUA_VTRUE: o.put("true"); break;
        case LUA_VNUMINT: o.put(LUA_INTEGER_FMT, (LUAI_UACINT)ivalue(k)); break;
        case LUA_VNUMFLT: {
            char buf[64];
            std::snprintf(buf, sizeof buf, LUA_NUMBER_FMT, (LUAI_UACNUMBER)fltvalue(k));
            o.put("%s", buf);
            if (buf[strspn(buf, "-0123456789")] == '\0') o.put(".0");  // looks like an int
            break;
        }
        case LUA_VSHRSTR: case LUA_VLNGSTR: o.quoted(getstr(tsvalue(k)), tsslen(tsvalue(k))); break;
        default: o.put("?");
    }
}

static const char* ml_upname(const Proto* f, int i) {
    return (f->upvalues && i >= 0 && i < f->sizeupvalues && f->upvalues[i].name) ? getstr(f->upvalues[i].name) : "-";
}

static void ml_function(MlOut& o, const Proto* f, bool main) {
    const Instruction* code = f->code;
    int n = f->sizecode;
    o.put("\n%s <%s:%d,%d> (%d instruction%s)\n", main ? "main" : "function", ml_srcname(f->source ? getstr(f->source) : nullptr),
          f->linedefined, f->lastlinedefined, n, n == 1 ? "" : "s");
    o.put("%d%s param%s, %d slot%s, %d upvalue%s, %d local%s, %d constant%s, %d function%s\n",
          (int)f->numparams, f->is_vararg ? "+" : "", f->numparams == 1 ? "" : "s", (int)f->maxstacksize, f->maxstacksize == 1 ? "" : "s",
          f->sizeupvalues, f->sizeupvalues == 1 ? "" : "s", f->sizelocvars, f->sizelocvars == 1 ? "" : "s",
          f->sizek, f->sizek == 1 ? "" : "s", f->sizep, f->sizep == 1 ? "" : "s");
    for (int pc = 0; pc < n && !o.cut; pc++) {
        Instruction i = code[pc];
        OpCode op = GET_OPCODE(i);
        int a = GETARG_A(i), b = GETARG_B(i), c = GETARG_C(i), k = GETARG_k(i);
        int line = f->lineinfo ? luaG_getfuncline(f, pc) : -1;
        o.put("\t%d\t", pc + 1);
        if (line > 0) o.put("[%d]\t", line); else o.put("[-]\t");
        if (op >= NUM_OPCODES) { o.put("?(%d)\n", (int)op); continue; }
        o.put("%-9s\t", opnames[op]);
        switch (getOpMode(op)) {
            case iABC: o.put("%d %d %d%s", a, b, c, k ? "k" : ""); break;
            case iABx: o.put("%d %d", a, GETARG_Bx(i)); break;
            case iAsBx: o.put("%d %d", a, GETARG_sBx(i)); break;
            case iAx: o.put("%d", GETARG_Ax(i)); break;
            case isJ: o.put("%d", GETARG_sJ(i)); break;
        }
        switch (op) {
            case OP_LOADK: o.put("\t; "); ml_const(o, f, GETARG_Bx(i)); break;
            case OP_GETUPVAL: case OP_SETUPVAL: o.put("\t; %s", ml_upname(f, b)); break;
            case OP_GETTABUP: o.put("\t; %s ", ml_upname(f, b)); ml_const(o, f, c); break;
            case OP_SETTABUP: o.put("\t; %s ", ml_upname(f, a)); ml_const(o, f, b); if (k) { o.put(" "); ml_const(o, f, c); } break;
            case OP_GETFIELD: o.put("\t; "); ml_const(o, f, c); break;
            case OP_SETFIELD: o.put("\t; "); ml_const(o, f, b); if (k) { o.put(" "); ml_const(o, f, c); } break;
            case OP_SELF: if (k) { o.put("\t; "); ml_const(o, f, c); } break;
            case OP_EQK: o.put("\t; "); ml_const(o, f, b); break;
            case OP_ADDK: case OP_SUBK: case OP_MULK: case OP_MODK: case OP_POWK: case OP_DIVK: case OP_IDIVK:
            case OP_BANDK: case OP_BORK: case OP_BXORK:
                o.put("\t; "); ml_const(o, f, c); break;
            case OP_JMP: o.put("\t; to %d", GETARG_sJ(i) + pc + 2); break;
            case OP_FORLOOP: case OP_TFORLOOP: o.put("\t; to %d", pc - GETARG_Bx(i) + 2); break;
            case OP_FORPREP: o.put("\t; exit to %d", pc + GETARG_Bx(i) + 3); break;
            case OP_TFORPREP: o.put("\t; to %d", pc + GETARG_Bx(i) + 2); break;
            case OP_CLOSURE: o.put("\t; function %d", GETARG_Bx(i)); break;
            default: break;
        }
        o.put("\n");
    }
    o.put("constants (%d):\n", f->sizek);
    for (int x = 0; x < f->sizek && !o.cut; x++) { o.put("\t%d\t", x); ml_const(o, f, x); o.put("\n"); }
    o.put("locals (%d):\n", f->sizelocvars);
    for (int x = 0; x < f->sizelocvars && !o.cut; x++)
        o.put("\t%d\t%s\t%d\t%d\n", x, f->locvars[x].varname ? getstr(f->locvars[x].varname) : "?",
              f->locvars[x].startpc + 1, f->locvars[x].endpc + 1);
    o.put("upvalues (%d):\n", f->sizeupvalues);
    for (int x = 0; x < f->sizeupvalues && !o.cut; x++)
        o.put("\t%d\t%s\t%d\t%d\n", x, ml_upname(f, x), (int)f->upvalues[x].instack, (int)f->upvalues[x].idx);
    for (int x = 0; x < f->sizep && !o.cut; x++) ml_function(o, f->p[x], false);
}

static bool ml_list(const std::string& bc, const std::string& chunk, size_t maxOut, std::string& out, bool& truncated, std::string& err) {
    MlMem mem;
    lua_State* L = lua_newstate(ml_alloc, &mem);
    if (!L) { err = "could not create Lua state"; return false; }
    bool ok = luaL_loadbufferx(L, bc.data(), bc.size(), chunk.c_str(), "b") == LUA_OK;
    if (!ok) err = ml_errstr(L);
    else {
        out.clear();
        MlOut o(out, maxOut);
        ml_function(o, getproto(s2v(L->top.p - 1)), true);
        truncated = o.cut;
        while (!out.empty() && out[0] == '\n') out.erase(0, 1);
    }
    lua_close(L);
    return ok;
}

}  // namespace l54

const Backend kLua54 = {"5.4", "Lua 5.4.8", 0x54, l54::ml_compile, l54::ml_check, l54::ml_list, l54::ml_run};

}  // namespace ml
}  // namespace shz
