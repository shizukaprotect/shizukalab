// ShizukaProtect - Lua 5.3.6 backend (the bundled lua53 C library, plus the hardened lister).
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "multilua.hpp"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
#include "lualist.h"

namespace shz {
namespace ml {
namespace l53 {

#include "ml_common.inc"

static int ml_dump(lua_State* L, std::string& out, bool strip) {
    return lua_dump(L, ml_write, &out, strip ? 1 : 0);
}

static bool ml_list(const std::string& bc, const std::string& chunk, size_t maxOut, std::string& out, bool& truncated, std::string& err) {
    MlMem mem;
    lua_State* L = lua_newstate(ml_alloc, &mem);
    if (!L) { err = "could not create Lua state"; return false; }
    bool ok = luaL_loadbufferx(L, bc.data(), bc.size(), chunk.c_str(), "b") == LUA_OK;
    if (!ok) err = ml_errstr(L);
    else {
        size_t n = 0;
        int cut = 0;
        char* p = shz_list_top_max(L, &n, maxOut, &cut);
        if (!p) { ok = false; err = "out of memory"; }
        else {
            out.assign(p, n);
            std::free(p);
            truncated = cut != 0;
            while (!out.empty() && out[0] == '\n') out.erase(0, 1);
        }
    }
    lua_close(L);
    return ok;
}

}  // namespace l53

const Backend kLua53 = {"5.3", LUA_RELEASE, 0x53, l53::ml_compile, l53::ml_check, l53::ml_list, l53::ml_run};

}  // namespace ml
}  // namespace shz
