// ShizukaProtect - engine facade implementation.
#include "engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <regex>
#include <stdexcept>
#include <vector>

#include "capsule.hpp"
#include "crypto.hpp"
#include "json.hpp"
#include "luau.hpp"
#include "multilua.hpp"
#include "obfuscate.hpp"
#include "tools.hpp"
#include "virtualize.hpp"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
#include "lualist.h"

namespace shz {

namespace {

// Input cap: callers do not send more than 32 MB, but the engine stays protected regardless.
constexpr size_t kMaxInput = 64u << 20;
// Listing cap: a disassembly of huge bytecode could be hundreds of MB and kill the process.
constexpr size_t kMaxListing = 16u << 20;

struct Output {
    std::string sub, name;
    Bytes data;
};

struct Result {
    std::string name, message;
    bool ok = true;
    std::vector<Output> outputs;
    std::string headerJson;
    bool hasSource = false;
    Bytes source, bytecode;
    std::string disasm, disasmErr;
    bool disasmTruncated = false;
    long long size = 0;
    std::string lua;      // Lua version the result refers to ("5.1"/"5.3"/"5.4")
    std::string runJson;  // filled by the run op
    bool hasFormatted = false;
    std::string formatted;  // filled by the format op (re-indented source)
    std::string lintJson;   // filled by the lint op (JSON array of findings)
    std::string diffJson;   // filled by the diff op (JSON object)
    std::string benchJson;  // filled by the benchmark op (JSON object)
    bool hasMinified = false;
    std::string minified;    // filled by the minify op
    bool hasConverted = false;
    std::string converted;   // filled by the convert op (Luau source as standard Lua)
    std::string notesJson;   // filled by the convert op (JSON array of {line, msg})
    std::string addedJson, heldJson;  // filled by the convert op (JSON arrays of library names)
    std::string metricsJson; // filled by the metrics op (JSON object)
    std::string compatJson;  // filled by the compat op (JSON object)
    std::string replJson;    // filled by the repl op (JSON object)
    std::string stringsJson; // filled by the strings op (JSON array)

    std::string json() const {
        JsonWriter w;
        w.str("name", name).boolean("ok", ok);
        if (!message.empty()) w.str("message", message);
        if (size) w.num("size", size);
        if (!outputs.empty()) {
            std::string arr = "[";
            for (size_t i = 0; i < outputs.size(); i++) {
                if (i) arr += ',';
                arr += JsonWriter().str("sub", outputs[i].sub).str("name", outputs[i].name)
                           .num("size", (long long)outputs[i].data.size()).str("data", base64(outputs[i].data)).done();
            }
            w.raw("outputs", arr + "]");
        }
        if (!headerJson.empty()) w.raw("header", headerJson);
        if (hasSource) w.str("source", source);
        if (!bytecode.empty()) w.str("bytecode", base64(bytecode));
        if (!disasm.empty()) w.str("disasm", disasm);
        if (disasmTruncated) w.boolean("disasmTruncated", true);
        if (!disasmErr.empty()) w.str("disasmErr", disasmErr);
        if (!lua.empty()) w.str("lua", lua);
        if (!runJson.empty()) w.raw("run", runJson);
        if (hasFormatted) w.str("formatted", formatted);
        if (!lintJson.empty()) w.raw("lint", lintJson);
        if (!diffJson.empty()) w.raw("diff", diffJson);
        if (!benchJson.empty()) w.raw("bench", benchJson);
        if (hasMinified) w.str("minified", minified);
        if (hasConverted) w.str("converted", converted);
        if (!notesJson.empty()) w.raw("notes", notesJson);
        if (!addedJson.empty()) w.raw("added", addedJson).raw("held", heldJson);
        if (!metricsJson.empty()) w.raw("metrics", metricsJson);
        if (!compatJson.empty()) w.raw("compat", compatJson);
        if (!replJson.empty()) w.raw("repl", replJson);
        if (!stringsJson.empty()) w.raw("strings", stringsJson);
        return w.done();
    }
};

Result fail(const std::string& name, const std::string& msg) {
    Result r;
    r.name = name;
    r.ok = false;
    r.message = msg;
    return r;
}

std::string cleanRel(const std::string& name) {
    std::string out, part;
    auto flush = [&]() {
        if (!part.empty() && part != "." && part != ".." && part.find(':') == std::string::npos) {
            if (!out.empty()) out += '/';
            out += part;
        }
        part.clear();
    };
    for (char c : name) {
        if (c == '/' || c == '\\') flush();
        else part += c;
    }
    flush();
    return out.empty() ? "file" : out;
}

std::string baseName(const std::string& name) {
    std::string r = cleanRel(name);
    size_t p = r.rfind('/');
    return p == std::string::npos ? r : r.substr(p + 1);
}

std::string withExt(const std::string& name, const std::string& ext) {
    std::string r = cleanRel(name);
    size_t slash = r.rfind('/'), dot = r.rfind('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) r.resize(dot);
    return r + ext;
}

std::string human(size_t n) {
    char b[32];
    if (n < 1024) snprintf(b, sizeof b, "%zu B", n);
    else if (n < (1u << 20)) snprintf(b, sizeof b, "%.1f KB", n / 1024.0);
    else snprintf(b, sizeof b, "%.1f MB", n / 1048576.0);
    return b;
}

bool isBytecode(const Bytes& b) { return b.compare(0, 4, "\x1bLua") == 0; }

struct Lua {
    lua_State* L = luaL_newstate();
    ~Lua() { if (L) lua_close(L); }
};

int writer(lua_State*, const void* p, size_t sz, void* ud) {
    static_cast<Bytes*>(ud)->append(static_cast<const char*>(p), sz);
    return 0;
}

Bytes normalizeSource(const Bytes& in) {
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
    return s;
}

bool load(Lua& lua, const Bytes& data, const std::string& name, const char* mode, std::string& err) {
    if (!lua.L) { err = "could not create Lua state"; return false; }
    std::string chunk = "@" + baseName(name);
    Bytes text;
    const Bytes* buf = &data;
    if (mode[0] == 't' && !isBytecode(data)) {
        text = normalizeSource(data);
        buf = &text;
    }
    if (luaL_loadbufferx(lua.L, buf->data(), buf->size(), chunk.c_str(), mode) != LUA_OK) {
        const char* m = lua_tostring(lua.L, -1);
        err = m ? m : "load error";
        return false;
    }
    return true;
}

bool compileLua(const Bytes& src, const std::string& name, bool strip, Bytes& out, std::string& err) {
    Lua lua;
    if (!load(lua, src, name, "t", err)) return false;
    out.clear();
    if (lua_dump(lua.L, writer, &out, strip ? 1 : 0) != 0) { err = "could not write bytecode"; return false; }
    return true;
}

bool listBytecode(const Bytes& bc, const std::string& name, std::string& out, bool& truncated, std::string& err) {
    Lua lua;
    if (!load(lua, bc, name, "b", err)) return false;
    size_t n = 0;
    int cut = 0;
    char* p = shz_list_top_max(lua.L, &n, kMaxListing, &cut);
    if (!p) { err = "out of memory"; return false; }
    out.assign(p, n);
    free(p);
    truncated = cut != 0;
    while (!out.empty() && out[0] == '\n') out.erase(0, 1);
    return true;
}

// ---- Lua version selection --------------------------------------------------------------------
// 5.3 keeps its original code path (it is also what the virtualizer targets); 5.1 and 5.4 go
// through their own embedded interpreters. Unknown versions are an error, never a silent fallback.
const ml::Backend& luaFor(const JObject& o) {
    std::string v = getStr(o, "lua");
    if (v.empty()) return ml::kLua53;
    const ml::Backend* b = ml::backend(v);
    if (!b) throw std::runtime_error("unsupported Lua version: " + v + " (supported: 5.1, 5.3, 5.4)");
    return *b;
}

bool is53(const ml::Backend& b) { return &b == &ml::kLua53; }
std::string chunkName(const std::string& name) { return "@" + baseName(name); }

bool compileWith(const ml::Backend& b, const Bytes& src, const std::string& name, bool strip, Bytes& out, std::string& err) {
    if (is53(b)) return compileLua(src, name, strip, out, err);
    if (isBytecode(src)) { err = "attempt to load a binary chunk"; return false; }
    return b.compile(normalizeSource(src), chunkName(name), strip, out, err);
}

bool listWith(const Bytes& bc, const std::string& name, std::string& out, bool& truncated, std::string& err) {
    const ml::Backend* b = ml::backendForBytecode(bc);
    if (!b) { err = "unsupported bytecode (ShizukaProtect reads Lua 5.1, 5.3 and 5.4 chunks)"; return false; }
    if (is53(*b)) return listBytecode(bc, name, out, truncated, err);
    if (!b->list(bc, chunkName(name), kMaxListing, out, truncated, err)) return false;
    while (!out.empty() && out[0] == '\n') out.erase(0, 1);
    return true;
}

std::string runJsonOf(const ml::RunResult& rr) {
    JsonWriter w;
    w.boolean("ok", rr.ok).str("output", rr.output).num("steps", rr.steps).num("micros", rr.micros);
    if (!rr.returns.empty()) w.str("returns", rr.returns);
    if (!rr.error.empty()) w.str("error", rr.error);
    if (rr.outputCut) w.boolean("outputCut", true);
    if (rr.stepLimit) w.boolean("stepLimit", true);
    if (rr.memLimit) w.boolean("memLimit", true);
    return w.done();
}

// Behavioural check for source hardening: runs original and transformed source in the sandbox and
// reports a difference only when BOTH finish cleanly and disagree. Scripts that need host APIs
// (and so fail in the sandbox) are inconclusive and keep the transform, as before.
bool hardenedDiffers(const ml::Backend& b, const Bytes& orig, const Bytes& hard, const std::string& name) {
    ml::RunLimits lim;
    lim.instructions = 20LL * 1000 * 1000;
    lim.memory = 32u << 20;
    ml::RunResult a = b.run(orig, chunkName(name), lim);
    if (!a.ok || a.outputCut) return false;
    ml::RunResult h = b.run(hard, chunkName(name), lim);
    if (!h.ok) return !h.stepLimit && !h.memLimit;  // hardened code errors where the original did not
    return a.output != h.output || a.returns != h.returns;
}

// The header is always rebuilt from parsed fields: the raw header comes from the file (in a password-less
// capsule nobody authenticates it) and, embedded verbatim, could inject fake fields or break the JSON.
std::string headerOf(const Header& h) { return h.json(); }

// ---- build-time equivalence verification for the virtualizer ----------------------------------
// Runs a compiled chunk in a tightly sandboxed Lua state (base/string/table/math/coroutine only --
// no io/os/network, so executing the user's own code here has no external side effects) and returns
// a normalized transcript of its print output + return values + any error, plus whether it finished
// within the instruction budget. Used ONLY to compare the original vs the virtualized program at
// build time; a definitive mismatch forces a fallback to a lower tier.
std::string g_vcap;
bool g_vover = false;
int vcapturePrint(lua_State* L) {
    int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        g_vcap += (i > 1 ? "\t" : "") + std::string(s, len);
        lua_pop(L, 1);
    }
    g_vcap += "\n";
    return 0;
}
void vbudgetHook(lua_State* L, lua_Debug*) { g_vover = true; luaL_error(L, "verify budget exceeded"); }

std::string vnormalize(const std::string& s) {
    std::string r = std::regex_replace(s, std::regex("0x[0-9a-f]+"), "ADDR");
    // Lua annotates runtime type errors with the operand's origin (e.g. "(constant 's')",
    // "(field 'x')", "(local 'y')"). That hint reflects the bytecode's register/constant layout,
    // which the VM re-encodes, so it is cosmetic and not part of program semantics -- strip it.
    r = std::regex_replace(r, std::regex(" \\((constant|field|local|global|upvalue|temporary|method)[^)]*\\)"), "");
    return r;
}

// Returns {transcript, finishedWithinBudget}.
std::pair<std::string, bool> runSandbox(const Bytes& chunk, int budget) {
    g_vcap.clear();
    g_vover = false;
    lua_State* L = luaL_newstate();
    if (!L) return {"", false};
    luaL_requiref(L, "_G", luaopen_base, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1); lua_pop(L, 1);
    lua_pushcfunction(L, vcapturePrint);
    lua_setglobal(L, "print");
    luaL_dostring(L, "math.randomseed(1)");  // determinism across the two runs
    lua_sethook(L, vbudgetHook, LUA_MASKCOUNT, budget);
    int rc = luaL_loadbufferx(L, chunk.data(), chunk.size(), "=v", "b");
    if (rc == 0) rc = lua_pcall(L, 0, LUA_MULTRET, 0);
    if (rc == 0) {
        for (int i = 1, n = lua_gettop(L); i <= n; i++) {
            size_t len = 0;
            const char* s = luaL_tolstring(L, i, &len);
            g_vcap += "ret:" + std::string(s, len) + "\n";
            lua_pop(L, 1);
        }
        g_vcap += "OK";
    } else {
        const char* m = lua_tostring(L, -1);
        g_vcap += std::string("err:") + (m ? m : "?") + "\nERROR";
    }
    bool over = g_vover;
    lua_close(L);
    return {vnormalize(g_vcap), !over};
}

// True only when BOTH programs finish within budget and their transcripts differ. If either run
// is inconclusive (hits the budget), returns false: we never downgrade a structurally-valid build
// on an unprovable timing, only on demonstrated incorrectness.
bool virtualizedDiffers(const Bytes& origBc, const Bytes& virtBc) {
    constexpr int kOrigBudget = 16 * 1000 * 1000;
    constexpr int kVirtBudget = 48 * kOrigBudget;  // the interpreter runs many ops per user op
    auto o = runSandbox(origBc, kOrigBudget);
    if (!o.second) return false;  // original inconclusive
    auto v = runSandbox(virtBc, kVirtBudget);
    if (!v.second) return false;  // virtualized inconclusive
    return o.first != v.first;
}

Result opCompile(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "this is already a compiled file");
    const ml::Backend& lua = luaFor(o);

    bool obfuscate = getBool(o, "obfuscate", false);
    bool virtualizeFlag = getBool(o, "virtualize", false);
    int level = (int)getInt(o, "level", 2);
    if (level < 1) level = 1;
    if (level > 4) level = 4;
    // Requested protection tier: 4 = VM-virtualize (strongest), 1..3 = source hardening, 0 = none.
    // `virtualize:true` means tier 4 regardless of level; `obfuscate:true,level:4` is the same tier.
    int want = 0;
    if (virtualizeFlag || (obfuscate && level >= 4)) want = 4;
    else if (obfuscate) want = level;
    // When hardening, a full debug strip is forced: leaving names/line info in would undo much of
    // the protection and the transformed line numbers are meaningless.
    bool strip = getBool(o, "strip", true) || (want >= 1);

    // `sourceForCompile` is what we compile to bytecode; `sourceForStore` is what the capsule keeps
    // (and `restore` yields). When hardening we use the transformed source for BOTH, so the plaintext
    // is never retained in the capsule. On ANY failure we fall back (tier 4 -> tier 3 -> original)
    // so a valid script always yields a working capsule and we never emit broken output.
    const Bytes* sourceForCompile = &data;
    const Bytes* sourceForStore = &data;
    Bytes transformed;
    int applied = 0;
    bool virtUnverified = false;  // tier 4 shipped but equivalence could not be verified (inconclusive)
    bool virtSkipped = false;     // tier 4 asked for a Lua version the VM does not target
    const Bytes norm = normalizeSource(data);
    // The VM virtualizer emits Lua 5.3 code; other versions get the strongest source tier instead.
    if (want == 4 && !is53(lua)) { want = 3; virtSkipped = true; }

    // Tier 4: virtualize, then verify the virtualized program runs identically to the original.
    if (want == 4) {
        Bytes h = sha256(norm);
        unsigned seed = ((unsigned char)h[0] << 24) | ((unsigned char)h[1] << 16) |
                        ((unsigned char)h[2] << 8) | (unsigned char)h[3];
        std::string vsrc, verr;
        if (virtualizeLua(norm, seed, vsrc, verr) && !vsrc.empty()) {
            Bytes vbc, origBc;
            std::string cerr, e2;
            if (compileLua(vsrc, name, true, vbc, cerr)) {
                bool verified = true;
                bool couldVerify = compileLua(norm, name, true, origBc, e2);
                if (couldVerify && virtualizedDiffers(origBc, vbc)) verified = false;
                if (verified) {
                    transformed = vsrc;
                    applied = 4;
                    virtUnverified = !couldVerify;  // shipped, but original would not compile to verify
                }
            }
        }
        if (applied != 4) want = 3;  // fall back to the strongest source-hardening tier
    }

    // Tier 1..3: source obfuscation (also the fallback target from tier 4).
    if (applied == 0 && want >= 1 && want <= 3) {
        std::string osrc, oerr;
        if (obfuscateLua(norm, want, lua.version, osrc, oerr) && !osrc.empty()) {
            Bytes probe;
            std::string perr;
            // Keep the transform only if it compiles for the chosen version and behaves the same.
            if (compileWith(lua, osrc, name, true, probe, perr) && !hardenedDiffers(lua, norm, osrc, name)) {
                transformed = osrc;
                applied = want;
            }
        }
    }

    if (applied >= 1) {
        sourceForCompile = &transformed;
        sourceForStore = &transformed;
    }

    Bytes bc;
    std::string err;
    if (!compileWith(lua, *sourceForCompile, name, strip, bc, err)) {
        // If the transformed source somehow failed to compile, retry with the original so a valid
        // script always produces a working capsule.
        if (applied >= 1) {
            sourceForCompile = &data;
            sourceForStore = &data;
            applied = 0;
            if (!compileWith(lua, data, name, strip, bc, err)) return fail(name, err);
        } else {
            return fail(name, err);
        }
    }
    PackOptions po;
    po.name = cleanRel(name);
    po.luaVersion = lua.version;
    po.password = getStr(o, "password");
    po.keepSource = getBool(o, "keepSource", true);
    po.compress = getBool(o, "compress", true);
    Bytes blob = pack(*sourceForStore, bc, po);
    Result r;
    r.name = name;
    r.size = (long long)data.size();
    r.lua = lua.version;
    r.outputs.push_back({"Compiled", withExt(name, ".lhc"), blob});
    if (getBool(o, "raw", false)) r.outputs.push_back({"Bytecode", withExt(name, ".luac"), bc});
    r.message = human(data.size()) + " → " + human(blob.size()) + " - " + lua.release;
    if (applied == 4) r.message += virtUnverified ? " - virtualized (VM, level 4, unverified)"
                                                   : " - virtualized (VM, level 4)";
    else if (applied >= 1) r.message += " - obfuscated (level " + std::to_string(applied) + ")";
    else if (want >= 1 || obfuscate || virtualizeFlag)
        r.message += " - hardening unavailable, compiled as-is";
    if (virtSkipped) r.message += " (VM tier targets Lua 5.3; strongest source tier used)";
    if (!po.password.empty()) r.message += " - AES-256 password-protected";
    if (!po.keepSource) r.message += " - source not stored";
    return r;
}

Result opRestore(const std::string& name, const Bytes& data, const JObject& o) {
    Capsule c = unpack(data, getStr(o, "password"));
    if (!c.hasSource) return fail(name, "this capsule does not store the source");
    Result r;
    r.name = name;
    r.headerJson = headerOf(c.header);
    std::string target = c.header.name.empty() ? name : c.header.name;
    r.outputs.push_back({"Decompiled", withExt(target, ".lua"), c.source});
    r.message = "source restored exactly (" + human(c.source.size()) + ")";
    return r;
}

Result opExtract(const std::string& name, const Bytes& data, const JObject& o) {
    Capsule c = unpack(data, getStr(o, "password"));
    if (c.bytecode.empty()) return fail(name, "capsule has no bytecode");
    Result r;
    r.name = name;
    r.outputs.push_back({"Bytecode", withExt(name, ".luac"), c.bytecode});
    const ml::Backend* b = ml::backendForBytecode(c.bytecode);
    r.lua = b ? b->version : c.header.lua;
    r.message = "runnable directly with lua (Lua " + r.lua + ")";
    return r;
}

Result opInfo(const std::string& name, const Bytes& data, const JObject& o) {
    Header h = readHeader(data);
    Result r;
    r.name = name;
    r.size = (long long)data.size();
    r.headerJson = headerOf(h);
    std::string pw = getStr(o, "password");
    if ((h.flags & FlagPassword) && pw.empty()) {
        r.message = "header read - enter the password to verify integrity";
        return r;
    }
    try {
        unpack(data, pw);
        r.message = "integrity verified";
    } catch (const CapsuleError& e) {
        r.ok = false;
        r.message = e.what();
    }
    return r;
}

Result opCheck(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "this is not a source file");
    const ml::Backend& lua = luaFor(o);
    std::string err;
    bool ok;
    if (is53(lua)) {
        Lua st;
        ok = load(st, data, name, "t", err);
    } else {
        ok = lua.check(normalizeSource(data), chunkName(name), err);
    }
    Result r = ok ? Result() : fail(name, err);
    r.name = name;
    r.lua = lua.version;
    if (ok) r.message = std::string("syntax is clean (") + lua.release + ")";
    return r;
}

// Runs source text in the chosen interpreter's sandbox (no io/os/require/binary load, instruction
// and memory limits). Meant for trying out pure logic in the Lab, not for running host scripts.
Result opRun(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be run");
    const ml::Backend& lua = luaFor(o);
    ml::RunLimits lim;
    long long steps = getInt(o, "steps", 0);
    if (steps > 0 && steps < lim.instructions) lim.instructions = steps;
    ml::RunResult rr = lua.run(normalizeSource(data), chunkName(name), lim);
    Result r;
    r.name = name;
    r.ok = rr.ok;
    r.lua = lua.version;
    r.runJson = runJsonOf(rr);
    if (rr.ok) r.message = "finished";
    else if (rr.stepLimit) r.message = "stopped: instruction limit reached";
    else if (rr.memLimit) r.message = "stopped: memory limit reached";
    else r.message = rr.error;
    return r;
}

// Interactive console (Immediate window). Replays the accepted history as one combined chunk so
// that `local`s declared earlier stay in scope, suppressing the history's own print() output, then
// evaluates the new line. The new line is first tried as an expression (`return (<line>)`, the
// standard Lua REPL trick) to capture a value; otherwise it runs as a statement. `canReplay` tells
// the caller whether the new line is itself a valid statement and may be appended to the history.
Result opRepl(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be evaluated");
    const ml::Backend& lua = luaFor(o);
    std::string history = getStr(o, "history");
    std::string chunk = normalizeSource(data);

    // History runs with print() silenced; the chunk keeps the capturing print().
    std::string prelude = "local __shz_rp=print; print=function() end;\n";
    if (!history.empty()) prelude += history + "\n";
    prelude += "print=__shz_rp;\n";

    std::string exprSrc = prelude + "return " + chunk + "\n";  // lua.c trick: no parens, keep 0/many returns
    std::string stmtSrc = prelude + chunk + "\n";
    Bytes bc; std::string cerr;
    bool isExpr = compileWith(lua, exprSrc, name, false, bc, cerr);
    bool canReplay = compileWith(lua, chunk, name, false, bc, cerr);  // valid standalone statement?

    ml::RunLimits lim;
    long long steps = getInt(o, "steps", 0);
    if (steps > 0 && steps < lim.instructions) lim.instructions = steps;
    ml::RunResult rr = lua.run(isExpr ? exprSrc : stmtSrc, chunkName(name), lim);

    JsonWriter w;
    w.boolean("ok", rr.ok).boolean("expr", isExpr).boolean("canReplay", canReplay)
        .str("output", rr.output).num("steps", rr.steps);
    if (isExpr && rr.ok && !rr.returns.empty()) w.str("value", rr.returns);
    if (!rr.error.empty()) w.str("error", rr.error);
    if (rr.outputCut) w.boolean("outputCut", true);
    if (rr.stepLimit) w.boolean("stepLimit", true);
    if (rr.memLimit) w.boolean("memLimit", true);

    Result r;
    r.name = name;
    r.ok = rr.ok;
    r.lua = lua.version;
    r.replJson = w.done();
    if (rr.ok) r.message = "evaluated";
    else if (rr.stepLimit) r.message = "stopped: instruction limit reached";
    else if (rr.memLimit) r.message = "stopped: memory limit reached";
    else r.message = rr.error;
    return r;
}

// Times repeated sandboxed runs of a script and reports a timing distribution. Uses the same
// locked-down interpreter as the run op; no io/os/require, instruction and memory limits apply.
Result opBenchmark(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be benchmarked");
    const ml::Backend& lua = luaFor(o);
    std::string src = normalizeSource(data);
    std::string chunk = chunkName(name);

    long long runs = getInt(o, "runs", 20);
    if (runs < 1) runs = 1;
    if (runs > 200) runs = 200;
    long long warmup = getInt(o, "warmup", 2);
    if (warmup < 0) warmup = 0;
    if (warmup > 20) warmup = 20;

    ml::RunLimits lim;
    long long steps = getInt(o, "steps", 0);
    if (steps > 0 && steps < lim.instructions) lim.instructions = steps;

    // A warmup run also tells us whether the script runs at all before we time it.
    ml::RunResult probe = lua.run(src, chunk, lim);
    if (!probe.ok) {
        Result r;
        r.name = name;
        r.ok = false;
        r.lua = lua.version;
        if (probe.stepLimit) r.message = "stopped: instruction limit reached";
        else if (probe.memLimit) r.message = "stopped: memory limit reached";
        else r.message = probe.error;
        return r;
    }
    for (long long i = 1; i < warmup; i++) lua.run(src, chunk, lim);

    std::vector<long long> us;
    us.reserve((size_t)runs);
    long long okRuns = 0, stepsExec = probe.steps;
    for (long long i = 0; i < runs; i++) {
        ml::RunResult rr = lua.run(src, chunk, lim);
        if (rr.ok) {
            okRuns++;
            us.push_back(rr.micros);
            stepsExec = rr.steps;
        }
    }

    JsonWriter w;
    w.str("name", name).num("runs", runs).num("warmup", warmup).num("okRuns", okRuns)
        .num("steps", stepsExec);
    if (!us.empty()) {
        std::sort(us.begin(), us.end());
        long long mn = us.front(), mx = us.back();
        long long sum = 0;
        for (long long v : us) sum += v;
        double mean = (double)sum / (double)us.size();
        auto pct = [&](double p) -> long long {
            if (us.size() == 1) return us[0];
            double idx = p * (double)(us.size() - 1);
            size_t lo = (size_t)idx;
            double frac = idx - (double)lo;
            if (lo + 1 >= us.size()) return us.back();
            return (long long)(us[lo] + frac * (double)(us[lo + 1] - us[lo]) + 0.5);
        };
        double var = 0;
        for (long long v : us) { double d = (double)v - mean; var += d * d; }
        var /= (double)us.size();
        long long median = pct(0.5), p95 = pct(0.95);
        w.num("minUs", mn).num("maxUs", mx).num("medianUs", median).num("p95Us", p95)
            .num("meanUs", (long long)(mean + 0.5)).num("stddevUs", (long long)(std::sqrt(var) + 0.5));
    }
    Result r;
    r.name = name;
    r.ok = true;
    r.lua = lua.version;
    r.benchJson = w.done();
    r.message = okRuns > 0 ? "benchmarked" : "no successful runs";
    if (okRuns == 0) r.ok = false;
    return r;
}

Result opInspect(const std::string& name, const Bytes& data, const JObject& o) {
    Result r;
    r.name = name;
    r.size = (long long)data.size();
    Bytes bc;
    if (isCapsule(data)) {
        Capsule c = unpack(data, getStr(o, "password"));
        r.headerJson = headerOf(c.header);
        if (c.hasSource) { r.hasSource = true; r.source = c.source; }
        bc = c.bytecode;
    } else if (isBytecode(data)) {
        bc = data;
    } else {
        r.hasSource = true;
        r.source = data;
        std::string err;
        if (!compileWith(luaFor(o), data, name, false, bc, err)) {
            r.ok = false;
            r.message = err;
        }
    }
    if (!bc.empty()) {
        // Base64 bytecode is not sent by default (UIs do not use it and it grows the payload ~33%);
        // set opts.bytecode = true when needed.
        if (getBool(o, "bytecode", false)) r.bytecode = bc;
        std::string err;
        if (const ml::Backend* b = ml::backendForBytecode(bc)) r.lua = b->version;
        if (!listWith(bc, name, r.disasm, r.disasmTruncated, err)) r.disasmErr = err;
    } else if (r.ok) {
        r.disasmErr = "no bytecode";
    }
    if (r.ok) r.message = "ready for inspection";
    return r;
}

Result opFormat(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be formatted");
    Result r;
    r.name = name;
    int indent = (int)getInt(o, "indent", 2);
    bool tabs = getBool(o, "tabs", false);
    std::string out, err;
    if (!formatLua(normalizeSource(data), indent, tabs, out, err)) {
        return fail(name, err);
    }
    // Safety net: the formatter must not change the token stream. If the engine can still
    // compile the result, accept it; otherwise refuse and keep the original untouched.
    Bytes bc; std::string cerr;
    if (!compileWith(luaFor(o), out, name, false, bc, cerr)) {
        return fail(name, "formatter produced non-compiling output (left unchanged): " + cerr);
    }
    r.hasFormatted = true;
    r.formatted = out;
    bool changed = (out != std::string(data.begin(), data.end()));
    r.message = changed ? "formatted" : "already formatted";
    return r;
}

// Minifies source (drops comments + non-significant whitespace) and re-compiles the result
// as a safety net; if the minified form would not compile, the original is kept.
Result opMinify(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be minified");
    Result r;
    r.name = name;
    std::string in = normalizeSource(data), out, err;
    if (!minifyLua(in, out, err)) return fail(name, err);
    Bytes bc; std::string cerr;
    if (!compileWith(luaFor(o), out, name, false, bc, cerr)) {
        return fail(name, "minifier produced non-compiling output (left unchanged): " + cerr);
    }
    r.hasMinified = true;
    r.minified = out;
    long long before = (long long)in.size(), after = (long long)out.size();
    long long pct = before > 0 ? (long long)((before - after) * 100.0 / before + 0.5) : 0;
    r.message = "minified: " + std::to_string(before) + " -> " + std::to_string(after) + " bytes (-" + std::to_string(pct) + "%)";
    return r;
}

// Ports the user's own Luau source to standard Lua.
Result opConvert(const std::string& name, const Bytes& data, const JObject& o) {
    const ml::Backend& lua = luaFor(o);
    std::string out, err;
    std::vector<PortNote> notes;
    LibraryUse use;
    Library library = !o.count("library") ? Library::Auto : getBool(o, "library", true) ? Library::Add : Library::Keep;
    if (!convertLuau(name, data, lua.version, out, notes, err, library, &use)) return fail(name, err);
    Result r;
    r.name = name;
    r.lua = lua.version;
    r.hasConverted = true;
    r.converted = out;
    r.notesJson = "[";
    for (const PortNote& n : notes) {
        if (r.notesJson.size() > 1) r.notesJson += ',';
        r.notesJson += JsonWriter().num("line", n.line).str("msg", n.message).done();
    }
    r.notesJson += "]";
    auto list = [](const std::vector<std::string>& names) {
        std::string json = "[";
        for (const std::string& n : names) json += (json.size() > 1 ? "," : "") + jsonString(n);
        return json + "]";
    };
    r.addedJson = list(use.added);
    r.heldJson = list(use.held);
    r.message = out == data || out == normalizeSource(data) ? "already standard Lua" : "converted to Lua " + r.lua;
    return r;
}

// Source-level code metrics (no execution).
Result opMetrics(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be measured");
    (void)o;
    Result r;
    r.name = name;
    std::string out, err;
    if (!metricsLua(normalizeSource(data), out, err)) return fail(name, err);
    r.metricsJson = out;
    r.message = "measured";
    return r;
}

// Extracts every string literal (short and long) from the source, with line and kind.
Result opStrings(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be scanned for strings");
    (void)o;
    Result r;
    r.name = name;
    std::string out, err;
    if (!stringsLua(normalizeSource(data), out, err)) return fail(name, err);
    r.stringsJson = out;
    // Count entries (number of objects) for a human message without parsing JSON fully.
    long long count = 0;
    for (size_t i = 0; i + 7 <= out.size(); i++) if (out.compare(i, 7, "{\"line\"") == 0) count++;
    r.message = std::to_string(count) + (count == 1 ? " string literal" : " string literals");
    return r;
}

// Compiles the source against each embedded Lua version and reports which ones accept it.
Result opCompat(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be checked");
    (void)o;
    Result r;
    r.name = name;
    std::string src = normalizeSource(data);
    std::string arr = "[";
    int okCount = 0, total = 0;
    for (const ml::Backend* b : ml::backends()) {
        if (!b) continue;
        total++;
        Bytes bc; std::string err;
        bool ok = compileWith(*b, src, name, true, bc, err);
        if (ok) okCount++;
        if (arr.size() > 1) arr += ',';
        arr += JsonWriter().str("v", b->version).str("release", b->release).boolean("ok", ok)
                   .str("err", ok ? "" : err).done();
    }
    arr += "]";
    r.compatJson = JsonWriter().raw("versions", arr).num("ok", okCount).num("total", total).done();
    r.message = (okCount == total) ? "compatible with all embedded Lua versions"
                                   : (std::to_string(okCount) + "/" + std::to_string(total) + " versions accept this source");
    return r;
}

// Remove volatile "0x…" addresses from a disassembly so two builds compare cleanly.
std::string stripAddrs(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
            o += "0x";
            i += 2;
            while (i < s.size() && isxdigit((unsigned char)s[i])) i++;
        } else {
            o += s[i++];
        }
    }
    return o;
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : s) {
        if (c == '\n') { v.push_back(cur); cur.clear(); }
        else if (c != '\r') cur += c;
    }
    if (!cur.empty()) v.push_back(cur);
    return v;
}

// Bytecode diff between the main input (A) and opts.other source (B). Produces a JSON
// object with a structural summary and a unified line diff of the (address-normalized)
// disassembly. Neither side is executed.
Result opDiff(const std::string& name, const Bytes& data, const JObject& o) {
    Result r;
    r.name = name;
    std::string other = getStr(o, "other");
    if (other.empty()) return fail(name, "diff needs a second file (opts.other = its source)");

    const ml::Backend& lua = luaFor(o);
    Bytes abc, bbc, err;
    std::string e;
    if (isCapsule(data)) {
        Capsule c = unpack(data, getStr(o, "password"));
        abc = c.bytecode;
    } else if (isBytecode(data)) {
        abc = data;
    } else if (!compileWith(lua, data, name, true, abc, e)) {
        return fail(name, "left side did not compile: " + e);
    }
    if (!compileWith(lua, other, "other", true, bbc, e)) {
        return fail(name, "right side did not compile: " + e);
    }

    bool identical = (abc == bbc);
    std::string da, db;
    bool t1 = false, t2 = false;
    std::string e1, e2;
    listWith(abc, baseName(name), da, t1, e1);
    listWith(bbc, "other", db, t2, e2);
    std::vector<std::string> A = splitLines(stripAddrs(da)), B = splitLines(stripAddrs(db));

    JsonWriter w;
    w.str("name", name).boolean("ok", true).boolean("identical", identical)
        .num("aLines", (long long)A.size()).num("bLines", (long long)B.size());

    // LCS line diff, bounded so a huge pair can't blow up memory/time.
    const size_t kCap = 1500;
    std::string lines = "[";
    long long added = 0, removed = 0;
    bool diffTruncated = false;
    if (A.size() > kCap || B.size() > kCap) {
        diffTruncated = true;
        // summary only: count is a coarse size delta
        added = (long long)(B.size() > A.size() ? B.size() - A.size() : 0);
        removed = (long long)(A.size() > B.size() ? A.size() - B.size() : 0);
    } else {
        size_t n = A.size(), m = B.size();
        std::vector<std::vector<unsigned short>> dp(n + 1, std::vector<unsigned short>(m + 1, 0));
        for (size_t i = n; i-- > 0;)
            for (size_t j = m; j-- > 0;)
                dp[i][j] = (A[i] == B[j]) ? (unsigned short)(dp[i + 1][j + 1] + 1)
                                          : std::max(dp[i + 1][j], dp[i][j + 1]);
        auto esc = [](const std::string& s) { return jsonString(s); };
        size_t i = 0, j = 0;
        bool first = true;
        long long emitted = 0;
        const long long kMaxEmit = 4000;
        auto emit = [&](char tag, const std::string& s) {
            if (emitted >= kMaxEmit) { diffTruncated = true; return; }
            if (!first) lines += ',';
            first = false;
            lines += "{\"t\":\"";
            lines += tag;
            lines += "\",\"s\":";
            lines += esc(s);
            lines += "}";
            emitted++;
        };
        while (i < n && j < m) {
            if (A[i] == B[j]) { emit(' ', A[i]); i++; j++; }
            else if (dp[i + 1][j] >= dp[i][j + 1]) { emit('-', A[i]); removed++; i++; }
            else { emit('+', B[j]); added++; j++; }
        }
        while (i < n) { emit('-', A[i]); removed++; i++; }
        while (j < m) { emit('+', B[j]); added++; j++; }
    }
    lines += "]";
    w.num("added", added).num("removed", removed).boolean("truncated", diffTruncated).raw("lines", lines);
    r.diffJson = w.done();
    r.lua = lua.version;
    r.message = identical ? "identical bytecode" : "differences found";
    return r;
}

Result opLint(const std::string& name, const Bytes& data, const JObject& o) {
    if (isCapsule(data) || isBytecode(data)) return fail(name, "only source text can be analyzed");
    (void)o;
    Result r;
    r.name = name;
    std::string out, err;
    if (!lintLua(normalizeSource(data), out, err)) {
        return fail(name, err);
    }
    r.lintJson = out;
    r.message = "analyzed";
    return r;
}

}

bool convertLuau(const std::string& name, const std::string& data, const std::string& version,
                 std::string& out, std::vector<PortNote>& notes, std::string& err,
                 Library library, LibraryUse* use) {
    const ml::Backend* lua = ml::backend(version);
    if (library == Library::Auto && name.size() > 5 && name.compare(name.size() - 5, 5, ".luau") == 0) library = Library::Add;
    if (isCapsule(data) || isBytecode(data)) err = "only source text can be converted";
    else if (!lua || lua == &ml::kLua51) err = "Luau can only be converted to Lua 5.3 or 5.4 (5.1 has no goto and no // operator)";
    else if (portLuau(normalizeSource(data), out, notes, err, library, use)) {
        // Safety net: what does not compile is not handed out.
        Bytes bc; std::string cerr;
        if (compileWith(*lua, out, name, false, bc, cerr)) {
            // normalizeSource blanks a "#!" line, which the compiler skips but the file needs.
            if (!data.empty() && data[0] == '#') out.insert(0, data, 0, data.find('\n'));
            return true;
        }
        err = "the converted code does not compile (left unchanged): " + cerr;
    }
    return false;
}

static std::string engineCallUnsafe(const std::string& op, const std::string& name, const std::string& data, const std::string& optsJson) {
    JObject o;
    parseFlatObject(optsJson.empty() ? "{}" : optsJson, o);
    if (op == "status") {
        std::string vers = "[";
        for (const ml::Backend* b : ml::backends()) {
            if (vers.size() > 1) vers += ',';
            vers += JsonWriter().str("version", b->version).str("release", b->release).done();
        }
        vers += "]";
        return JsonWriter().str("app", kAppName).str("version", kAppVersion)
            .str("lua", std::string(LUA_RELEASE)).str("luaShort", "5.3").raw("luaVersions", vers)
            .str("summary", "ShizukaProtect - Lua development & analysis toolkit").done();
    }
    if (data.size() > kMaxInput) return fail(name, "file too large (" + human(data.size()) + ", limit " + human(kMaxInput) + ")").json();
    Result r;
    if (op == "compile") r = opCompile(name, data, o);
    else if (op == "restore") r = opRestore(name, data, o);
    else if (op == "extract") r = opExtract(name, data, o);
    else if (op == "info") r = opInfo(name, data, o);
    else if (op == "check") r = opCheck(name, data, o);
    else if (op == "inspect") r = opInspect(name, data, o);
    else if (op == "run") r = opRun(name, data, o);
    else if (op == "repl") r = opRepl(name, data, o);
    else if (op == "format") r = opFormat(name, data, o);
    else if (op == "lint") r = opLint(name, data, o);
    else if (op == "diff") r = opDiff(name, data, o);
    else if (op == "benchmark") r = opBenchmark(name, data, o);
    else if (op == "minify") r = opMinify(name, data, o);
    else if (op == "convert") r = opConvert(name, data, o);
    else if (op == "metrics") r = opMetrics(name, data, o);
    else if (op == "strings") r = opStrings(name, data, o);
    else if (op == "compat") r = opCompat(name, data, o);
    else r = fail(name, "unknown operation: " + op);
    return r.json();
}

std::string engineCall(const std::string& op, const std::string& name, const std::string& data, const std::string& optsJson) {
    // No C++ exception may cross the JNI boundary (it would std::terminate the process).
    try {
        return engineCallUnsafe(op, name, data, optsJson);
    } catch (const std::bad_alloc&) {
        return fail(name, "out of memory: file is too large for this device").json();
    } catch (const std::exception& e) {
        return fail(name, e.what()).json();
    } catch (...) {
        return fail(name, "unexpected engine error").json();
    }
}

}
