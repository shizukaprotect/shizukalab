// ShizukaProtect - backend code shared by the three Lua versions.
//
// Included by ml51.cpp / ml53.cpp / ml54.cpp after that version's Lua headers, so every Lua API
// name below resolves to that version. Only the public C API is used here; version differences
// are switched on LUA_VERSION_NUM. All local names carry an ml_ prefix because the included Lua
// sources define many short static names and macros (check, writer, cast, G, tostring, ...).

#if LUA_VERSION_NUM < 502
#define ML_OK 0
#else
#define ML_OK LUA_OK
#endif

struct MlMem {
    size_t used = 0, limit = 0;
    bool hit = false;
};

static void* ml_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    MlMem* m = static_cast<MlMem*>(ud);
    size_t old = ptr ? osize : 0;  // 5.2+: osize encodes a type tag when ptr is NULL
    if (nsize == 0) {
        m->used -= old;
        std::free(ptr);
        return nullptr;
    }
    if (m->limit && nsize > old && m->used - old + nsize > m->limit) {
        m->hit = true;
        return nullptr;
    }
    void* p = std::realloc(ptr, nsize);
    if (!p) return nullptr;
    m->used = m->used - old + nsize;
    return p;
}

static int ml_write(lua_State*, const void* p, size_t sz, void* ud) {
    static_cast<std::string*>(ud)->append(static_cast<const char*>(p), sz);
    return 0;
}

static std::string ml_errstr(lua_State* L) {
    const char* m = lua_tostring(L, -1);
    return m ? m : "error object is not a string";
}

static int ml_loadtext(lua_State* L, const char* s, size_t n, const char* chunk) {
    if (n && s[0] == '\033') {
        lua_pushstring(L, "binary chunks are not accepted here");
        return LUA_ERRSYNTAX;
    }
#if LUA_VERSION_NUM < 502
    return luaL_loadbuffer(L, s, n, chunk);
#else
    return luaL_loadbufferx(L, s, n, chunk, "t");
#endif
}

// dump the function on top of the stack; 5.1 has no strip flag in its public API, so each
// translation unit provides ml_dump (5.1 calls luaU_dump directly).
static int ml_dump(lua_State* L, std::string& out, bool strip);

static bool ml_compile(const std::string& src, const std::string& chunk, bool strip, std::string& out, std::string& err) {
    MlMem mem;
    lua_State* L = lua_newstate(ml_alloc, &mem);
    if (!L) { err = "could not create Lua state"; return false; }
    bool ok = ml_loadtext(L, src.data(), src.size(), chunk.c_str()) == ML_OK;
    if (!ok) err = ml_errstr(L);
    else {
        out.clear();
        if (ml_dump(L, out, strip) != 0) { ok = false; err = "could not write bytecode"; }
    }
    lua_close(L);
    return ok;
}

static bool ml_check(const std::string& src, const std::string& chunk, std::string& err) {
    MlMem mem;
    lua_State* L = lua_newstate(ml_alloc, &mem);
    if (!L) { err = "could not create Lua state"; return false; }
    bool ok = ml_loadtext(L, src.data(), src.size(), chunk.c_str()) == ML_OK;
    if (!ok) err = ml_errstr(L);
    lua_close(L);
    return ok;
}

// ---- sandboxed run --------------------------------------------------------------------------------

struct MlRun {
    RunResult* res;
    const RunLimits* lim;
    MlMem* mem;
};
static thread_local MlRun* ml_cur = nullptr;
static const int kMlHookEvery = 1000;

static void ml_hook(lua_State* L, lua_Debug*) {
    MlRun* r = ml_cur;
    if (!r) return;
    r->res->steps += kMlHookEvery;
    if (r->res->steps > r->lim->instructions) {
        r->res->stepLimit = true;
        luaL_error(L, "instruction limit reached (%d million) - possible infinite loop",
                   (int)(r->lim->instructions / 1000000));
    }
}

static void ml_tolstring(lua_State* L, int i, std::string& out) {
    size_t len = 0;
#if LUA_VERSION_NUM < 502
    lua_getfield(L, LUA_GLOBALSINDEX, "tostring");
    lua_pushvalue(L, i);
    lua_call(L, 1, 1);
    const char* s = lua_tolstring(L, -1, &len);
    if (!s) luaL_error(L, "'tostring' must return a string");
#else
    const char* s = luaL_tolstring(L, i, &len);
#endif
    out.append(s, len);
    lua_pop(L, 1);
}

static void ml_emit(MlRun* r, const std::string& s) {
    std::string& o = r->res->output;
    if (o.size() >= r->lim->output) { r->res->outputCut = true; return; }
    size_t room = r->lim->output - o.size();
    if (s.size() > room) { o.append(s, 0, room); r->res->outputCut = true; }
    else o += s;
}

static int ml_print(lua_State* L) {
    MlRun* r = ml_cur;
    int n = lua_gettop(L);
    std::string line;
    for (int i = 1; i <= n; i++) {
        if (i > 1) line += '\t';
        ml_tolstring(L, i, line);
    }
    line += '\n';
    if (r) ml_emit(r, line);
    return 0;
}

// load(s [, chunkname [, mode [, env]]]) / loadstring(s [, chunkname]) restricted to source text
static int ml_sandbox_load(lua_State* L) {
    size_t n = 0;
    if (lua_type(L, 1) != LUA_TSTRING) {
        lua_pushnil(L);
        lua_pushstring(L, "only string chunks can be loaded in the sandbox");
        return 2;
    }
    const char* s = lua_tolstring(L, 1, &n);
    const char* name = luaL_optstring(L, 2, s);
    if (ml_loadtext(L, s, n, name) != ML_OK) {
        lua_pushnil(L);
        lua_insert(L, -2);
        return 2;
    }
#if LUA_VERSION_NUM >= 502
    if (!lua_isnone(L, 4)) {
        lua_pushvalue(L, 4);
        if (!lua_setupvalue(L, -2, 1)) lua_pop(L, 1);
    }
#endif
    return 1;
}

static int ml_collect(lua_State* L) {
    MlRun* r = ml_cur;
    std::string s;
    for (int i = 1, n = lua_gettop(L); i <= n; i++) {
        if (i > 1) s += '\t';
        ml_tolstring(L, i, s);
    }
    if (r) r->res->returns = s;
    return 0;
}

static void ml_openlib(lua_State* L, const char* name, lua_CFunction f) {
#if LUA_VERSION_NUM < 502
    lua_pushcfunction(L, f);
    lua_pushstring(L, name);
    lua_call(L, 1, 0);
#else
    luaL_requiref(L, name, f, 1);
    lua_pop(L, 1);
#endif
}

static int ml_setup(lua_State* L) {
#if LUA_VERSION_NUM < 502
    ml_openlib(L, "", luaopen_base);  // 5.1: also opens coroutine
#else
    ml_openlib(L, "_G", luaopen_base);
    ml_openlib(L, LUA_COLIBNAME, luaopen_coroutine);
#endif
    ml_openlib(L, LUA_STRLIBNAME, luaopen_string);
    ml_openlib(L, LUA_TABLIBNAME, luaopen_table);
    ml_openlib(L, LUA_MATHLIBNAME, luaopen_math);
#if LUA_VERSION_NUM >= 503
    ml_openlib(L, LUA_UTF8LIBNAME, luaopen_utf8);
#endif
    static const char* const removed[] = {"dofile", "loadfile", "require", "module", nullptr};
    for (int i = 0; removed[i]; i++) {
        lua_pushnil(L);
        lua_setglobal(L, removed[i]);
    }
    lua_pushcfunction(L, ml_sandbox_load);
    lua_setglobal(L, "load");
#if LUA_VERSION_NUM < 502
    lua_pushcfunction(L, ml_sandbox_load);
    lua_setglobal(L, "loadstring");
#endif
    lua_pushcfunction(L, ml_print);
    lua_setglobal(L, "print");
    return 0;
}

static RunResult ml_run(const std::string& src, const std::string& chunk, const RunLimits& lim) {
    RunResult res;
    const auto ml_t0 = std::chrono::steady_clock::now();
    MlMem mem;
    lua_State* L = lua_newstate(ml_alloc, &mem);
    if (!L) { res.error = "could not create Lua state"; return res; }
    MlRun ctx{&res, &lim, &mem};
    MlRun* prev = ml_cur;
    ml_cur = &ctx;
    lua_pushcfunction(L, ml_setup);
    if (lua_pcall(L, 0, 0, 0) != ML_OK) {
        res.error = ml_errstr(L);
    } else {
        mem.limit = mem.used + lim.memory;
        lua_sethook(L, ml_hook, LUA_MASKCOUNT, kMlHookEvery);
        if (ml_loadtext(L, src.data(), src.size(), chunk.c_str()) != ML_OK) {
            res.error = ml_errstr(L);
        } else {
            int base = lua_gettop(L) - 1;
            if (lua_pcall(L, 0, LUA_MULTRET, 0) != ML_OK) {
                res.error = mem.hit ? std::string("memory limit reached (") + std::to_string(lim.memory >> 20) + " MB)"
                                    : ml_errstr(L);
                res.memLimit = mem.hit;
            } else {
                // results are converted in protected mode: a __tostring metamethod may raise
                int n = lua_gettop(L) - base;
                lua_pushcfunction(L, ml_collect);
                lua_insert(L, base + 1);
                if (lua_pcall(L, n, 0, 0) != ML_OK) res.returns = "(return values could not be converted: " + ml_errstr(L) + ")";
                res.ok = true;
            }
        }
    }
    lua_close(L);
    ml_cur = prev;
    res.micros = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - ml_t0).count();
    return res;
}

#undef ML_OK
