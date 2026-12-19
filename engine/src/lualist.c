#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"
#include "ldebug.h"
#include "lobject.h"
#include "lopcodes.h"
#include "lstate.h"

#include "lualist.h"

typedef struct {
    char* p;
    size_t n, cap;
    size_t limit;   /* 0 = unlimited; writing stops when exceeded (huge listings must not exhaust memory) */
    int full;       /* limit reached or out of memory */
} Buf;

static int grow(Buf* b, size_t need) {
    if (b->full) return 0;
    if (b->limit && b->n + need > b->limit) { b->full = 1; return 0; }
    if (b->n + need + 1 <= b->cap) return 1;
    size_t nc = b->cap * 2 + need + 64;
    char* np = (char*)realloc(b->p, nc);
    if (!np) { b->full = 1; return 0; }
    b->p = np;
    b->cap = nc;
    return 1;
}

/* Single character: avoids calling vsnprintf per byte for large string constants. */
static void putch(Buf* b, char c) {
    if (!grow(b, 1)) return;
    b->p[b->n++] = c;
    b->p[b->n] = 0;
}

static void put(Buf* b, const char* fmt, ...) {
    va_list ap;
    if (b->full) return;
    for (;;) {
        size_t room = b->cap - b->n;
        va_start(ap, fmt);
        int w = vsnprintf(b->p + b->n, room, fmt, ap);
        va_end(ap);
        if (w < 0) return;
        if ((size_t)w < room) {
            if (b->limit && b->n + (size_t)w > b->limit) {
                b->p[b->n] = 0;  /* drop the part that exceeds the limit */
                b->full = 1;
                return;
            }
            b->n += (size_t)w;
            return;
        }
        if (!grow(b, (size_t)w)) {
            b->p[b->n] = 0;
            return;
        }
    }
}

#define SS(x) ((x) == 1 ? "" : "s")
#define S(x) (int)(x), SS(x)
#define MYK(x) (-1 - (x))
/* Corrupt bytecode must not crash: every index is bounds-checked. */
#define UPVALNAME(f, x) (((x) >= 0 && (x) < (f)->sizeupvalues && (f)->upvalues[x].name) ? getstr((f)->upvalues[x].name) : "-")
#define MAX_DEPTH 200
#define ADDR(p) ((unsigned long long)(uintptr_t)(p))

static void printString(Buf* b, const TString* ts) {
    if (!ts) { put(b, "nil"); return; }
    const char* s = getstr(ts);
    size_t i, n = tsslen(ts);
    put(b, "\"");
    for (i = 0; i < n; i++) {
        int c = (int)(unsigned char)s[i];
        switch (c) {
            case '"': put(b, "\\\""); break;
            case '\\': put(b, "\\\\"); break;
            case '\a': put(b, "\\a"); break;
            case '\b': put(b, "\\b"); break;
            case '\f': put(b, "\\f"); break;
            case '\n': put(b, "\\n"); break;
            case '\r': put(b, "\\r"); break;
            case '\t': put(b, "\\t"); break;
            case '\v': put(b, "\\v"); break;
            default:
                if (c >= 0x80 || isprint(c)) putch(b, (char)c);
                else put(b, "\\%03d", c);
        }
    }
    put(b, "\"");
}

static void printConstant(Buf* b, const Proto* f, int i) {
    if (i < 0 || i >= f->sizek || !f->k) { put(b, "?k%d", i); return; }
    const TValue* o = &f->k[i];
    switch (ttype(o)) {
        case LUA_TNIL: put(b, "nil"); break;
        case LUA_TBOOLEAN: put(b, bvalue(o) ? "true" : "false"); break;
        case LUA_TNUMFLT: {
            char buff[100];
            snprintf(buff, sizeof buff, LUA_NUMBER_FMT, fltvalue(o));
            put(b, "%s", buff);
            if (buff[strspn(buff, "-0123456789")] == '\0') put(b, ".0");
            break;
        }
        case LUA_TNUMINT: put(b, LUA_INTEGER_FMT, (LUAI_UACINT)ivalue(o)); break;
        case LUA_TSHRSTR:
        case LUA_TLNGSTR: printString(b, tsvalue(o)); break;
        default: put(b, "? type=%d", ttype(o)); break;
    }
}

static void printCode(Buf* b, const Proto* f) {
    const Instruction* code = f->code;
    int pc, n = f->sizecode;
    for (pc = 0; pc < n; pc++) {
        Instruction i = code[pc];
        OpCode o = GET_OPCODE(i);
        int a = GETARG_A(i), bb = GETARG_B(i), c = GETARG_C(i);
        int ax = GETARG_Ax(i), bx = GETARG_Bx(i), sbx = GETARG_sBx(i);
        int line = (f->lineinfo && pc < f->sizelineinfo) ? f->lineinfo[pc] : -1;
        put(b, "\t%d\t", pc + 1);
        if (line > 0) put(b, "[%d]\t", line);
        else put(b, "[-]\t");
        if ((int)o >= NUM_OPCODES) {
            put(b, "?op%-6d\t0x%08x\n", (int)o, (unsigned)i);
            continue;
        }
        put(b, "%-9s\t", luaP_opnames[o]);
        switch (getOpMode(o)) {
            case iABC:
                put(b, "%d", a);
                if (getBMode(o) != OpArgN) put(b, " %d", ISK(bb) ? MYK(INDEXK(bb)) : bb);
                if (getCMode(o) != OpArgN) put(b, " %d", ISK(c) ? MYK(INDEXK(c)) : c);
                break;
            case iABx:
                put(b, "%d", a);
                if (getBMode(o) == OpArgK) put(b, " %d", MYK(bx));
                if (getBMode(o) == OpArgU) put(b, " %d", bx);
                break;
            case iAsBx:
                put(b, "%d %d", a, sbx);
                break;
            case iAx:
                put(b, "%d", MYK(ax));
                break;
        }
        switch (o) {
            case OP_LOADK:
                put(b, "\t; ");
                printConstant(b, f, bx);
                break;
            case OP_GETUPVAL:
            case OP_SETUPVAL:
                put(b, "\t; %s", UPVALNAME(f, bb));
                break;
            case OP_GETTABUP:
                put(b, "\t; %s", UPVALNAME(f, bb));
                if (ISK(c)) { put(b, " "); printConstant(b, f, INDEXK(c)); }
                break;
            case OP_SETTABUP:
                put(b, "\t; %s", UPVALNAME(f, a));
                if (ISK(bb)) { put(b, " "); printConstant(b, f, INDEXK(bb)); }
                if (ISK(c)) { put(b, " "); printConstant(b, f, INDEXK(c)); }
                break;
            case OP_GETTABLE:
            case OP_SELF:
                if (ISK(c)) { put(b, "\t; "); printConstant(b, f, INDEXK(c)); }
                break;
            case OP_SETTABLE: case OP_ADD: case OP_SUB: case OP_MUL: case OP_MOD: case OP_POW:
            case OP_DIV: case OP_IDIV: case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL:
            case OP_SHR: case OP_EQ: case OP_LT: case OP_LE:
                if (ISK(bb) || ISK(c)) {
                    put(b, "\t; ");
                    if (ISK(bb)) printConstant(b, f, INDEXK(bb)); else put(b, "-");
                    put(b, " ");
                    if (ISK(c)) printConstant(b, f, INDEXK(c)); else put(b, "-");
                }
                break;
            case OP_JMP:
            case OP_FORLOOP:
            case OP_FORPREP:
            case OP_TFORLOOP:
                put(b, "\t; to %d", sbx + pc + 2);
                break;
            case OP_CLOSURE:
                if (bx < f->sizep && f->p) put(b, "\t; 0x%llx", ADDR(f->p[bx]));
                else put(b, "\t; ?");
                break;
            case OP_SETLIST:
                if (c == 0 && pc + 1 < n) put(b, "\t; %d", (int)code[++pc]);
                else put(b, "\t; %d", c);
                break;
            case OP_EXTRAARG:
                put(b, "\t; ");
                printConstant(b, f, ax);
                break;
            default:
                break;
        }
        put(b, "\n");
    }
}

static void printHeader(Buf* b, const Proto* f) {
    const char* s = f->source ? getstr(f->source) : "=?";
    if (!*s) s = "=?";
    if (*s == '@' || *s == '=') s++;
    else if (*s == LUA_SIGNATURE[0]) s = "(bstring)";
    else s = "(string)";
    put(b, "\n%s <%s:%d,%d> (%d instruction%s at 0x%llx)\n", f->linedefined == 0 ? "main" : "function", s,
        f->linedefined, f->lastlinedefined, S(f->sizecode), ADDR(f));
    put(b, "%d%s param%s, %d slot%s, %d upvalue%s, ", (int)f->numparams, f->is_vararg ? "+" : "",
        SS(f->numparams), S(f->maxstacksize), S(f->sizeupvalues));
    put(b, "%d local%s, %d constant%s, %d function%s\n", S(f->sizelocvars), S(f->sizek), S(f->sizep));
}

static void printDebug(Buf* b, const Proto* f) {
    int i, n = f->sizek;
    put(b, "constants (%d) for 0x%llx:\n", n, ADDR(f));
    for (i = 0; i < n; i++) {
        put(b, "\t%d\t", i + 1);
        printConstant(b, f, i);
        put(b, "\n");
    }
    n = f->sizelocvars;
    put(b, "locals (%d) for 0x%llx:\n", n, ADDR(f));
    for (i = 0; i < n; i++)
        put(b, "\t%d\t%s\t%lld\t%lld\n", i, f->locvars[i].varname ? getstr(f->locvars[i].varname) : "?",
            (long long)f->locvars[i].startpc + 1, (long long)f->locvars[i].endpc + 1);
    n = f->sizeupvalues;
    put(b, "upvalues (%d) for 0x%llx:\n", n, ADDR(f));
    for (i = 0; i < n; i++)
        put(b, "\t%d\t%s\t%d\t%d\n", i, UPVALNAME(f, i), f->upvalues[i].instack, f->upvalues[i].idx);
}

static void printFunction(Buf* b, const Proto* f, int depth) {
    int i, n = f->sizep;
    if (depth > MAX_DEPTH) { put(b, "\n(nested function depth exceeds the limit of %d; the rest is not shown)\n", MAX_DEPTH); return; }
    printHeader(b, f);
    printCode(b, f);
    printDebug(b, f);
    for (i = 0; i < n && !b->full; i++)
        if (f->p && f->p[i]) printFunction(b, f->p[i], depth + 1);
}

char* shz_list_top_max(lua_State* L, size_t* len, size_t limit, int* truncated) {
    Buf b = {NULL, 0, 0, 0, 0};
    b.cap = 4096;
    b.limit = limit;
    b.p = (char*)malloc(b.cap);
    if (!b.p) return NULL;
    b.p[0] = 0;
    if (lua_gettop(L) < 1 || !lua_isfunction(L, -1) || lua_iscfunction(L, -1)) {
        *len = 0;
        if (truncated) *truncated = 0;
        return b.p;
    }
    const Proto* f = getproto(L->top - 1);
    printFunction(&b, f, 0);
    if (b.full) {
        /* Do not leave a half line: cut the listing at the last complete line. */
        while (b.n > 0 && b.p[b.n - 1] != '\n') b.n--;
        b.p[b.n] = 0;
    }
    *len = b.n;
    if (truncated) *truncated = b.full;
    return b.p;
}

char* shz_list_top(lua_State* L, size_t* len) {
    return shz_list_top_max(L, len, 0, NULL);
}
