// ShizukaProtect - test suite. Needs nothing but the engine itself.
//
//   shizuka_tests [part of a test's name]
//
// Each TEST registers itself; a failed CHECK is printed and the suite goes on.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

#include "capsule.hpp"
#include "json.hpp"
#include "lua_chunk.hpp"
#include "lua_decompile.hpp"
#include "program.hpp"

using check::call;
using check::forLua;
using check::Json;
using check::program;

namespace {

struct Case {
    const char* name;
    void (*run)();
};
std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}
struct Register {
    Register(const char* name, void (*run)()) { cases().push_back({name, run}); }
};
int g_checks = 0, g_failed = 0;

void checkThat(bool ok, int line, const std::string& what) {
    g_checks++;
    if (ok) return;
    g_failed++;
    std::printf("  tests.cpp:%d: %s\n", line, what.c_str());
}
void checkSame(const std::string& got, const std::string& want, int line, const std::string& what) {
    checkThat(got == want, line, what + "\n    got:  " + shz::jsonString(got) + "\n    want: " + shz::jsonString(want));
}
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

#define TEST(name) void name(); const Register reg_##name(#name, name); void name()
#define CHECK(cond, what) checkThat((cond), __LINE__, std::string(what) + ": " #cond)
#define SAME(got, want, what) checkSame((got), (want), __LINE__, (what))

const std::vector<std::string> kVersions = {"5.1", "5.3", "5.4"};

std::string withOpts(const std::string& version, const std::string& more) {
    return "{\"lua\":\"" + version + "\"," + more + "}";
}
bool ok(const Json& r) { return r.get_bool("ok"); }
std::string message(const Json& r) { return r.get_str("message"); }
std::string output(const Json& r) { return ok(r) ? r.get("run").get_str("output") : "failed: " + message(r); }
std::string run(const std::string& source, const std::string& version) { return output(call("run", source, forLua(version))); }

// The file an op returned under this kind: "Compiled", "Bytecode", "Decompiled".
std::string file(const Json& r, const std::string& kind) {
    if (r.has("outputs"))
        for (const Json& o : r.get("outputs").items())
            if (o.get_str("sub") == kind) return check::unbase64(o.get_str("data"));
    return "";
}

// Prints the same in every version, and touches what a transformation could break.
const std::string kProgram = R"LUA(
local Stack = {}
Stack.__index = Stack
function Stack.new() return setmetatable({ n = 0 }, Stack) end
function Stack:push(...)
  for _, v in ipairs({ ... }) do
    self.n = self.n + 1
    self[self.n] = v
  end
  return self
end
local s = Stack.new():push("a", "b\n", 'c"')
local out = {}
for i = s.n, 1, -1 do out[#out + 1] = string.format("%d=%q", i, s[i]) end
print(table.concat(out, ","))
local function fib(n) if n < 2 then return n else return fib(n - 1) + fib(n - 2) end end
local total, k = 0, 0
while true do
  k = k + 1
  if k % 3 ~= 0 then total = total + fib(k) end
  if k >= 12 then break end
end
print(total, #"\0\1\255", select("#", nil, nil), not nil and "yes" or "no")
print(pcall(function() error("stop", 0) end))
local count = 0
repeat local done = count == 4; count = count + 1 until done
return count, s.n
)LUA";
const std::string kProgramOutput = "3=\"c\\\"\",2=\"b\\\n\",1=\"a\"\n188\t3\t2\tyes\nfalse\tstop\n";

// ------------------------------------------------------------------------------- crypto

// The expected values come from OpenSSL, over inputs made up for this file.
TEST(crypto_known_answers) {
    using namespace shz;
    SAME(toHex(sha256("")), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "empty");
    SAME(toHex(sha256("shizuka lab")), "818f3eb343ed61e8fabfc01881b7be17fa53e5454dd750e6f6e1bb9110cc36de", "one block");
    SAME(toHex(sha256(Bytes(1000, 'q'))), "2e6bba1f3cf48fe45fa1c56e25b47fb622dde50eba1e17e0a72464e32bf4ab41", "many blocks");
    SAME(toHex(hmacSha256("key", "message in a capsule")), "b71560e4a6bb6a51136c5debc229e7dc0f95e0697574facc59229378964c755a", "hmac");
    SAME(toHex(hmacSha256(Bytes(100, 'k'), "long key")), "5903eedefe0bba3f15b658715e41d71f1848739bddf19e497e968df5723dcd56", "hmac, long key");
    SAME(toHex(pbkdf2Sha256("passphrase", "0123456789abcdef", 1000, 40)),
         "79fb009af2209905f16f041902cbeb904a639320ff0965fd3c787458e830c7790496ead3bbf1bddb", "pbkdf2");

    Bytes key, nonce;
    for (int i = 0; i < 32; i++) key += char(i);
    for (int i = 100; i < 112; i++) nonce += char(i);
    struct { Bytes plain, aad; const char* sealed; } gcm[] = {
        {"", "", "609bd50f6ad76df665f048ba8c5fd706"},
        {"local answer = 42 print(answer)", "header",
         "2474bd0715c937f04d153a9afa584ac970e27678e202875ac6bfdf3f9ed18c355980b6cb3467bc759103bfdddbc6a9"},
        {Bytes(64, 'x'), Bytes(20, 'a'),
         "3063a61e01912ee6461a2790a21d12853aba7e72f3148b0adfa9d43083dbdd30ec9138b8346ae37c858b0047853ab2b7"
         "6323e09f583239508289d4ae97f9ddf29e14347702d39fc6d61f693fc9df2fae"},
    };
    for (const auto& c : gcm) {
        Bytes sealed = gcmSeal(key, nonce, c.plain, c.aad), plain;
        SAME(toHex(sealed), c.sealed, "seal");
        CHECK(gcmOpen(key, nonce, sealed, c.aad, plain) && plain == c.plain, "open");
        CHECK(!gcmOpen(key, nonce, sealed, c.aad + "x", plain), "other header");
        sealed[0] ^= 1;
        CHECK(!gcmOpen(key, nonce, sealed, c.aad, plain), "changed byte");
    }
}

// ------------------------------------------------------------------------------- basic ops

TEST(status_and_unknown_op) {
    Json s = Json::parse(shz::engineCall("status", "", "", "{}"));
    CHECK(s.get("luaVersions").size() == kVersions.size(), "versions");
    for (size_t i = 0; i < kVersions.size(); i++)
        SAME(s.get("luaVersions")[i].get_str("version"), kVersions[i], "version");
    CHECK(!ok(call("no-such-op", "x = 1")), "unknown op");
    for (const char* op : {"compile", "run", "check", "format"})
        CHECK(!ok(call(op, "local x = 1", forLua("5.2"))), op);
}

TEST(run_op) {
    for (const std::string& v : kVersions) {
        Json r = call("run", kProgram, forLua(v));
        SAME(output(r), kProgramOutput, v);
        SAME(r.get("run").get_str("returns"), "5\t3", v);
        SAME(run("print(_VERSION)", v), "Lua " + v + "\n", v);
        SAME(run("print(io, os, require, dofile, debug)", v), "nil\tnil\tnil\tnil\tnil\n", v);

        Json bad = call("run", "print('before')\nerror('boom')", forLua(v));
        CHECK(!ok(bad) && contains(message(bad), "test.lua:2: boom"), v);
        SAME(bad.get("run").get_str("output"), "before\n", v);
        Json endless = call("run", "while true do end", withOpts(v, "\"steps\":100000"));
        CHECK(!ok(endless) && endless.get("run").get_bool("stepLimit"), v);
        Json hungry = call("run", "local s = 'x' while true do s = s .. s end", forLua(v));
        CHECK(!ok(hungry) && hungry.get("run").get_bool("memLimit"), v);
    }
    SAME(run("print(10 / 2, 7 // 2)", "5.3"), "5.0\t3\n", "integers");
    SAME(run("print(10 / 2)", "5.1"), "5\n", "floats only");
}

TEST(check_op) {
    for (const std::string& v : kVersions) {
        CHECK(ok(call("check", kProgram, forLua(v))), v);
        CHECK(ok(call("check", "#!/usr/bin/env lua\nprint(1)", forLua(v))), v);
        CHECK(ok(call("check", "\xEF\xBB\xBFprint(1)", forLua(v))), v);
        CHECK(ok(call("check", std::string("\xFF\xFE" "x\0=\0" "1\0", 8), forLua(v))), v);
        Json bad = call("check", "local a = 1\nlocal b = = 2\n", forLua(v));
        CHECK(!ok(bad) && contains(message(bad), "test.lua:2:"), v);
    }
    struct { const char* source; bool in51, in53, in54; } rows[] = {
        {"goto out ::out::", false, true, true},
        {"print(7 // 2, 1 << 3)", false, true, true},
        {"local x <const> = 1", false, false, true},
        {"local goto = 1", true, false, false},
    };
    for (const auto& r : rows) {
        const bool want[] = {r.in51, r.in53, r.in54};
        Json compat = call("compat", r.source).get("compat");
        for (size_t i = 0; i < kVersions.size(); i++) {
            CHECK(ok(call("check", r.source, forLua(kVersions[i]))) == want[i], r.source + (" in " + kVersions[i]));
            CHECK(compat.get("versions")[i].get_bool("ok") == want[i], r.source);
        }
    }
}

TEST(inspect_op) {
    for (const std::string& v : kVersions) {
        Json r = call("inspect", "local answer = 'forty-two'\nprint(answer)\n", withOpts(v, "\"bytecode\":true"));
        CHECK(ok(r), v);
        SAME(r.get_str("lua"), v, v);
        for (const char* part : {"main <test.lua:0,0>", "LOADK", "CALL", "\"forty-two\"", "answer"})
            CHECK(contains(r.get_str("disasm"), part), v + " " + part);
        // the bytecode alone gives the same listing
        Json again = call("inspect", check::unbase64(r.get_str("bytecode")));
        SAME(again.get_str("lua"), v, v);
        CHECK(contains(again.get_str("disasm"), "\"forty-two\""), v);
        CHECK(!ok(call("inspect", "local = 1", forLua(v))), v);
    }
}

TEST(repl_diff_and_benchmark) {
    for (const std::string& v : kVersions) {
        Json r = call("repl", "n * 2", withOpts(v, "\"history\":\"local n = 21 print('old')\"")).get("repl");
        SAME(r.get_str("value"), "42", v);
        SAME(r.get_str("output"), "", v);
        CHECK(call("diff", "return 1 + x", withOpts(v, "\"other\":\"return  1+x -- same\"")).get("diff").get_bool("identical"), v);
        Json d = call("diff", "return 1 + x", withOpts(v, "\"other\":\"return 2 * x\"")).get("diff");
        CHECK(!d.get_bool("identical") && d.get_int("added") > 0 && d.get_int("removed") > 0, v);
        CHECK(call("benchmark", "local x = 1", withOpts(v, "\"runs\":3")).get("bench").get_int("okRuns") == 3, v);
    }
}

// ------------------------------------------------------------------------------- source tools

// Formatted and minified code must be the program it was, in every version that accepts it.
void checkSourceTools(const std::string& name, const std::string& source) {
    int accepted = 0;
    for (const shz::ml::Backend* lua : shz::ml::backends()) {
        std::string before = program(*lua, source), at = name + " in " + lua->version;
        if (before.empty()) continue;
        accepted++;
        Json f = call("format", source, forLua(lua->version)), m = call("minify", source, forLua(lua->version));
        CHECK(ok(f), at + ", format: " + message(f));
        CHECK(ok(m), at + ", minify: " + message(m));
        if (!ok(f) || !ok(m)) continue;
        CHECK(program(*lua, f.get_str("formatted")) == before, at + ", format");
        CHECK(program(*lua, m.get_str("minified")) == before, at + ", minify");
        CHECK(m.get_str("minified").size() <= source.size(), at);
        SAME(message(call("format", f.get_str("formatted"), forLua(lua->version))), "already formatted", at);
    }
    CHECK(accepted > 0, name);
    for (const char* op : {"lint", "metrics", "strings"}) {
        Json r = call(op, source);
        CHECK(ok(r), name + ", " + op + ": " + message(r));
    }
}

std::string replaced(std::string s, const std::string& from, const std::string& to) {
    for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += to.size()) s.replace(p, from.size(), to);
    return s;
}

std::vector<std::pair<std::string, std::string>> corpus(const std::string& folder) {
    std::vector<std::pair<std::string, std::string>> files;
    for (const auto& entry : std::filesystem::directory_iterator(SHIZUKA_TEST_CORPUS + folder)) {
        if (entry.path().extension() != ".lua") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        std::string source((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        files.emplace_back(entry.path().filename().string(), replaced(source, "\r\n", "\n"));
    }
    return files;
}

// Every file in tests/lua_corpus. Add one there for source that a tool got wrong.
TEST(source_tools_on_the_corpus) {
    for (const char* folder : {"", "/clean"}) {
        auto files = corpus(folder);
        CHECK(!files.empty(), "corpus files");
        for (const auto& f : files) {
            checkSourceTools(f.first, f.second);
            checkSourceTools(f.first + " with CRLF", replaced(f.second, "\n", "\r\n"));
        }
    }
    checkSourceTools("the program of this file", kProgram);
}

TEST(format_op) {
    const std::string messy = "\n\nif a then\nb(  1)   \n\n\n\nelseif c then\n        d {\n1,\n}\nelse\ne()\nend -- done\n\n";
    SAME(call("format", messy).get_str("formatted"),
         "if a then\n  b(  1)\n\nelseif c then\n  d {\n    1,\n  }\nelse\n  e()\nend -- done\n", "two spaces");
    CHECK(contains(call("format", messy, "{\"indent\":4}").get_str("formatted"), "\n    b("), "four spaces");
    CHECK(contains(call("format", messy, "{\"tabs\":true}").get_str("formatted"), "\n\t\t1,"), "tabs");
    CHECK(!ok(call("format", "local = 1")), "syntax error");
}

TEST(minify_op) {
    SAME(call("minify", "-- note\nlocal a = 1 --[[ x ]] + 2\nlocal b = a - -1 .. ' - '\nreturn a, b\n").get_str("minified"),
         "local a=1+2 local b=a- -1 ..' - 'return a,b", "spacing");
    CHECK(!ok(call("minify", "x = = 1")), "syntax error");
}

TEST(metrics_and_strings_ops) {
    Json m = call("metrics", "-- note\n\nlocal function f(x)\n  if x and x > 1 then return x end\nend\n").get("metrics");
    CHECK(m.get_int("comment") == 1 && m.get_int("code") == 3 && m.get_int("functions") == 1, m.dump());
    CHECK(m.get_int("complexity") == 3, m.dump());
    Json s = call("strings", "a = 'x' -- 'no'\nb = [[y\nz]] c = \"\\\"\"").get("strings");
    CHECK(s.size() == 3, s.dump());
    if (s.size() != 3) return;
    SAME(s[0].get_str("text"), "'x'", "short");
    SAME(s[1].get_str("text") + s[1].get_str("kind"), "[[y\nz]]long", "long");
    CHECK(s[2].get_int("line") == 3 && s[2].get_int("len") == 4, s.dump());
}

TEST(lint_reports_each_code) {
    struct { const char* code; int line; const char* source; } rows[] = {
        {"implicit-global", 2, "local a = 1\nresult = a\n"},
        {"unknown-global", 1, "print(undefinedName)\n"},
        {"unused-local", 2, "do\n  local spare = 1\nend\n"},
        {"unreachable-code", 3, "local function f()\n  while true do end\n  print(2)\nend\nf()\n"},
        {"duplicate-condition", 3, "local a = ...\nif a == 1 then print(1)\nelseif a == 1 then print(2) end\n"},
        {"identical-operands", 2, "local a = ...\nif a < a then print(a) end\n"},
        {"not-precedence", 2, "local a, b = ...\nif not a == b then print(a) end\n"},
        {"and-or-falsy", 2, "local a = ...\nprint(a and nil or 1)\n"},
        {"duplicate-key", 3, "print({\n  k = 1,\n  k = 2,\n})\n"},
        {"redeclared-local", 2, "local a = 1\nlocal a = 2\nprint(a)\n"},
        {"duplicate-param", 1, "local function f(x, x) return x end\nf()\n"},
        {"type-mismatch", 2, "local t = ...\nif #t == nil then print(t) end\n"},
        {"unknown-type-name", 2, "local t = ...\nif type(t) == 'int' then print(t) end\n"},
        {"format-string", 1, "print(string.format('%d %d', 1))\n"},
        {"loop-range", 2, "local t = ...\nfor i = #t, 1 do print(i) end\n"},
        {"missing-value", 1, "local a, b = 1\nprint(a, b)\n"},
    };
    for (const auto& r : rows) {
        CHECK(ok(call("check", r.source, forLua("5.1"))), r.code);
        Json found = call("lint", r.source).get("lint");
        int hits = 0;
        for (const Json& f : found.items())
            if (f.get_str("code") == r.code && f.get_int("line") == r.line) hits++;
        CHECK(hits == 1, std::string(r.code) + " in " + found.dump());
        // Whatever else is said about such a small sample would be a false alarm.
        CHECK(found.size() == 1, std::string(r.code) + " in " + found.dump());
    }
}

// Nothing is to be said about the files in tests/lua_corpus/clean. Add one there for a false alarm.
TEST(lint_accepts_clean_code) {
    for (const auto& f : corpus("/clean")) SAME(call("lint", f.second).get("lint").dump(), "[]", f.first);
    // source that does not parse is for the check op, not a reason to fail
    CHECK(ok(call("lint", "local = 1")), "syntax error");
}

// ------------------------------------------------------------------------------- convert

TEST(convert_rewrites) {
    struct { const char* luau; const char* prints; } rows[] = {
        {"type Point = { x: number }\nlocal p: Point = { x = 1 }\nlocal function f<T>(a: T, ...: any): T return a end\nprint(f(p.x) :: number)", "1\n"},
        {"local n = 1 n += 2 n *= 5 n -= 1 n //= 3 n ^= 2 print(n == 16)\nlocal s = 'a' s ..= 'b' print(s)", "true\nab\n"},
        {"local t = { k = { v = 7 } } t.k.v %= 4 print(t.k.v)", "3\n"},
        {"for i = 1, 5 do if i % 2 == 0 then continue end print(i) end", "1\n3\n5\n"},
        {"local i = 0 while i < 3 do i += 1 if i == 2 then continue end print(i) end", "1\n3\n"},
        {"local i = 0 repeat i += 1 if i == 1 then continue end print(i) until i == 2", "2\n"},
        {"local function f(n) return if n < 0 then 'neg' elseif n == 0 then 'zero' else 'pos' end print(f(-1), f(0), f(1), if nil then 1 else false)", "neg\tzero\tpos\tfalse\n"},
        {"local n, t = 3, { a = 'b' } print(`{n} and {t.a}: {`in {n + 1}`} \\{x}`)", "3 and b: in 4 {x}\n"},
        {"for _, v in { 10, 20 } do print(v) end", "10\n20\n"},
        {"print(0b1010, 1_000_000, 0xFF_FF)", "10\t1000000\t65535\n"},
        {"const limit = 4 print(limit)", "4\n"},
        {"@native local function f() return 'attribute' end print(f())", "attribute\n"},
    };
    for (const std::string v : {"5.3", "5.4"}) {
        for (const auto& r : rows) {
            Json c = call("convert", r.luau, forLua(v));
            CHECK(ok(c), std::string(r.luau) + ": " + message(c));
            SAME(run(c.get_str("converted"), v), r.prints, r.luau);
        }
        // plain Lua comes out as it went in
        Json plain = call("convert", kProgram, forLua(v));
        SAME(plain.get_str("converted"), kProgram, "plain Lua");
        SAME(message(plain), "already standard Lua", "plain Lua");
        // lines keep their numbers
        Json moved = call("convert", "local n: number = 1\nn += 1 -- kept\nlocal t = table.create(1, n)\nerror(`line {4}`)\n", forLua(v));
        CHECK(contains(moved.get_str("converted"), "-- kept\n"), "comment");
        CHECK(contains(message(call("run", moved.get_str("converted"), forLua(v))), "test.lua:4: line 4"), "line numbers");
    }
}

TEST(convert_library) {
    const std::string source =
        "local t = table.create(3, 'x')\n"
        "print(#t, table.find({ 5, 6 }, 6), #table.clone(t), math.clamp(9, 1, 5), math.sign(-3), math.round(2.5) == 3)\n"
        "print(table.concat(string.split('a,b,c', ','), '|'), bit32.band(12, 10), bit32.lshift(1, 4), typeof(t))\n";
    const std::string prints = "3\t2\t3\t5\t-1\ttrue\na|b|c\t8\t16\ttable\n";
    for (const std::string v : {"5.3", "5.4"}) {
        Json added = call("convert", source, withOpts(v, "\"library\":true"));
        CHECK(ok(added), message(added));
        SAME(run(added.get_str("converted"), v), prints, v);
        CHECK(added.get("added").size() == 10 && added.get("held").size() == 0, added.get("added").dump());

        // on its own: only with a sign that this is Luau
        Json held = call("convert", source, forLua(v));
        SAME(held.get_str("converted"), source, v);
        CHECK(held.get("added").size() == 0 && held.get("held").size() == 10, held.get("held").dump());
        SAME(run(call("convert", "local _: any\n" + source, forLua(v)).get_str("converted"), v), prints, v);
        CHECK(call("convert", "local _: any\n" + source, withOpts(v, "\"library\":false")).get("added").size() == 0, v);

        // a function of that name in the source stays in charge
        Json own = call("convert", "local n: number = 1\nlocal math = { clamp = function() return 'own' end }\nprint(math.clamp(n))", forLua(v));
        SAME(run(own.get_str("converted"), v), "own\n", v);
    }
}

TEST(convert_refusals) {
    struct { const char* source; const char* says; } rows[] = {
        {"class Point end", "'class'"},
        {"if local x = f() then end", "'local' in the condition"},
        {"export const x = 1", "'export' of a value"},
        {"continue", "outside a loop"},
        {"repeat if a then continue end local done = true until done", "'continue' may skip"},
        {"print(`{{1}}`)", "'{{' is not allowed"},
        {"print(0b12)", "malformed binary number"},
        {"local x: = 1", ""},
        {"print(`open", "unfinished"},
        {"x = 'open", "unfinished string"},
    };
    for (const auto& r : rows) {
        Json c = call("convert", r.source);
        CHECK(!ok(c) && contains(message(c), r.says) && !c.has("converted"), std::string(r.source) + ": " + message(c));
    }
    CHECK(!ok(call("convert", "local x: number = 1", forLua("5.1"))), "no Lua 5.1");
}

// ------------------------------------------------------------------------------- capsules

TEST(capsule_round_trip) {
    for (const std::string& v : kVersions) {
        Json c = call("compile", kProgram, withOpts(v, "\"raw\":true"));
        CHECK(ok(c), v + ": " + message(c));
        std::string capsule = file(c, "Compiled"), bytecode = file(c, "Bytecode");
        CHECK(shz::isCapsule(capsule), v);
        SAME(file(call("restore", capsule), "Decompiled"), kProgram, v);
        Json x = call("extract", capsule);
        CHECK(file(x, "Bytecode") == bytecode && !bytecode.empty(), v);
        SAME(x.get_str("lua"), v, v);
        SAME(call("info", capsule).get("header").get_str("lua"), v, v);
        SAME(message(call("info", capsule)), "integrity verified", v);
        CHECK(contains(call("inspect", capsule).get_str("disasm"), "CLOSURE"), v);
        CHECK(!ok(call("compile", capsule, forLua(v))), v);
        CHECK(!ok(call("compile", "local = 1", forLua(v))), v);

        std::string bare = file(call("compile", kProgram, withOpts(v, "\"keepSource\":false,\"compress\":false")), "Compiled");
        CHECK(!ok(call("restore", bare)), v);
        CHECK(file(call("extract", bare), "Bytecode") == bytecode, v);
        CHECK(!contains(bare, "Stack"), v + ", constants are readable");
    }
}

TEST(capsule_password) {
    // One version is enough: the key derivation is slow on purpose.
    std::string capsule = file(call("compile", kProgram, "{\"password\":\"right one\"}"), "Compiled");
    SAME(file(call("restore", capsule, "{\"password\":\"right one\"}"), "Decompiled"), kProgram, "right password");
    Json wrong = call("restore", capsule, "{\"password\":\"right One\"}");
    CHECK(!ok(wrong) && contains(message(wrong), "wrong password") && !wrong.has("outputs"), "wrong password");
    for (const char* op : {"restore", "extract", "inspect"}) {
        Json none = call(op, capsule);
        CHECK(!ok(none) && contains(message(none), "password-protected"), op);
        CHECK(!none.has("outputs") && !none.has("source"), op);
    }
    CHECK(ok(call("info", capsule)) && contains(message(call("info", capsule)), "enter the password"), "header only");
    capsule[capsule.size() - 1] ^= 1;
    CHECK(!ok(call("restore", capsule, "{\"password\":\"right one\"}")), "damaged");
}

TEST(capsule_damage) {
    const std::string capsule = file(call("compile", "print('small')"), "Compiled");
    CHECK(ok(call("restore", capsule)), "intact");
    int opened = 0;
    for (size_t i = 0; i < capsule.size(); i++) {
        std::string bad = capsule;
        bad[i] ^= 1;
        if (ok(call("restore", bad)) || ok(call("extract", capsule.substr(0, i)))) opened++;
    }
    CHECK(opened == 0, std::to_string(opened) + " damaged capsules were opened");
    CHECK(!ok(call("restore", capsule + "x")), "a byte too many");
    CHECK(!ok(call("info", "")), "nothing");
}

// ------------------------------------------------------------------------------- decompiler

TEST(decompile_round_trip) {
    std::vector<std::string> sources = {
        kProgram,
        "print('plain')",
        "local a, b = 1, 2\na, b = b, a\nprint(a, b, a < b and 'less' or 'more')",
        "local t = { 1, 2, x = { y = 3 } }\nfor k = 1, #t do print(k, t[k]) end\nprint(t.x.y)",
        "local n = 0\nwhile n < 3 do n = n + 1 if n == 2 then print('two') else print(n) end end",
        "local n = 0\nrepeat n = n + 1 until n > 4\nprint(n)",
        "local function outer(x) local c = 0 return function(d) c = c + d * x return c end end\nlocal f = outer(3)\nf(1) print(f(2))",
        "local function v(...) local a, b = ... return select('#', ...), b, a end\nprint(v(1, 2, 3))",
        "print(7 // 2, 7 % 4, 1 << 4 | 3, ~5 & 0xFF, 2 ^ 3, #'abc', 'a' .. 1 .. 2)",
        "for i = 1, 4 do for j = 1, 4 do if j == 3 then break end if i ~= j then print(i, j) end end end",
        "local o = { n = 2 }\nfunction o:twice() return self.n * 2 end\nprint(o:twice(), (o.twice(o)))",
    };
    for (const std::string& source : sources) {
        std::string want = run(source, "5.3");
        CHECK(!contains(want, "failed"), source);
        for (bool strip : {false, true}) {
            std::string chunk = file(call("compile", source, strip ? "{\"raw\":true}" : "{\"raw\":true,\"strip\":false}"), "Bytecode");
            shzx::Bytes bytes(chunk.begin(), chunk.end());
            shzx::lua::LuaChunk parsed = shzx::lua::LuaChunk::parse(bytes);
            CHECK(parsed.serialize() == bytes, "a chunk is written as it was read");
            shzx::lua::DecompileResult d = shzx::lua::decompile(parsed);
            CHECK(d.compiles && d.failed == 0, source + "\n" + d.source + d.compile_error);
            SAME(run(d.source, "5.3"), want, d.source);
        }
    }
}

// Compiles for 5.3, decompiles, and compares what both programs print, with and without names.
// Returns how many functions of the chunk with names came out as gotos over registers instead of
// structured code.
int decompileAndRun(const std::string& source) {
    const std::string want = run(source, "5.3");
    int flat = 0;
    for (bool strip : {false, true}) {
        std::string chunk = file(call("compile", source, strip ? "{\"raw\":true}" : "{\"raw\":true,\"strip\":false}"), "Bytecode");
        shzx::lua::DecompileResult d = shzx::lua::decompile(shzx::lua::LuaChunk::parse(shzx::Bytes(chunk.begin(), chunk.end())));
        CHECK(d.compiles && d.failed == 0, source + "\n" + d.source + d.compile_error);
        SAME(run(d.source, "5.3"), want, source + "\n--- decompiled\n" + d.source);
        if (!strip) flat = d.flat;
    }
    return flat;
}

TEST(decompile_structure) {
    const std::string f = "local a, b, t = 1, false, { x = 1 }\nlocal function f(x) print('f', x) return x, a, 7 end\n";
    for (const std::string& body : {
             // the label of a "goto" belongs to the block around the "if" it follows
             "for i = 1, 6 do if i % 2 == 0 then if i > 3 then goto next end print('even', i) else print('odd', i) end ::next:: end",
             "for i = 1, 4 do if i == 1 or i == 3 then if b then goto skip end print(i) elseif i == 2 then goto skip else print('last') end ::skip:: end",
             // several results of one call go to several places
             "a, b = f(5) print(a, b)",
             "t.x, a, t[2] = f(6) print(t.x, a, t[2])",
             "g1, g2 = f(true) print(g1, g2)",
             "local function v(...) local p p, a = ... return p end print(v(5, 6), a)",
         })
        CHECK(decompileAndRun(f + body) == 0, body);
    for (const std::string& body : {
             // a loop without a body kept its condition only in part
             "local n = 0 local function up() n = n + 1 return n > 3 end repeat until up() or n > 9 print(n)",
             // the jump of a test at the end of a block is not an "else"
             "if f(b) or f(b or true) then do local c, d = f(3) print(c, d) end end",
             // the order of calls, and a variable that a call changes
             "repeat local z = f(not a) if f(t.y) then break end until z or f(f(true))",
             "local u = 0 local function up() u = u + 1 return u end t.x, t.y = u, up() print(t.x, t.y, u)",
             // a block at the end of a loop body hides its locals from the "until"
             "repeat do local a = f(b) if a then print(a) end end until a == 1",
             // a scope that seemed to end between a test and its jump
             "repeat if f(t.x) then for i = 1, 3 do do local c, d = f(true) if not f(true) and b then break end end end end until a or f(3)",
             "for i = 1, 2 do local c, d = f(b or true) repeat local z = (true or f(t.x)) and ((true or 4) == (t == t)) until z or not f(f(c)) end",
         })
        decompileAndRun(f + body);
}

// Random programs of nested blocks, jumps and calls with side effects. Every one ends: loops call
// tick(), which stops the program after a while.
class RandomProgram {
public:
    static std::string make(uint32_t seed) {
        RandomProgram r(seed);
        return "local a, b, c = 1, 2, nil\nlocal t = { x = 1 }\nlocal u, left = 0, 40\n"
               "local function tick() left = left - 1 if left < 0 then error('enough', 0) end end\n"
               "local function f(x) u = (u or 0) == 0 and 1 or 0 print('f', x) return x, a, 7 end\n"
               "local function main(...)\n" + r.block(0, false, "") + "print(a, b, c, u, t.x)\nend\n"
               "print(pcall(main, 1, 2))\nprint(pcall(function()\n" + r.block(1, false, "") + "end))\nprint(a, b, c)\n";
    }

private:
    explicit RandomProgram(uint32_t seed) : state_(seed * 2654435761u + 1) {}
    uint32_t state_;
    int labels_ = 0;

    int below(int n) {
        state_ = state_ * 1664525u + 1013904223u;
        return int((state_ >> 12) % uint32_t(n));
    }
    std::string place() {
        static const char* kPlaces[] = {"a", "b", "c", "t.x", "t[a or 0]", "u"};
        return kPlaces[below(6)];
    }
    std::string value(int depth) {
        switch (below(depth > 2 ? 4 : 10)) {
        case 0: return std::to_string(below(5));
        case 1: case 2: return place();
        case 3: return "true";
        case 4: return "(" + value(depth + 1) + " == " + value(depth + 1) + ")";
        case 5: return "(" + value(depth + 1) + " and " + value(depth + 1) + ")";
        case 6: return "(" + value(depth + 1) + " or " + value(depth + 1) + ")";
        case 7: return "not " + value(depth + 1);
        default: return "(f(" + value(depth + 1) + "))";
        }
    }
    // next is the label a "goto" in this place may use, or "".
    std::string statement(int depth, bool loop, const std::string& next) {
        const std::string v = value(0);
        const std::string label = "l" + std::to_string(labels_++);
        switch (below(depth > 3 ? 6 : 13)) {
        case 0: return "print(" + v + ")\n";
        case 1: return place() + " = " + v + "\n";
        case 2: return place() + ", " + place() + " = f(" + v + ")\n";
        case 3: return place() + ", " + place() + " = " + v + ", " + value(0) + "\n";
        case 4: return loop ? "if " + v + " then break end\n" : place() + ", " + place() + ", " + place() + " = f(" + v + ")\n";
        case 5: return next.empty() ? "print(a, b)\n" : "if " + v + " then goto " + next + " end\n";
        case 6: return "if " + v + " then\n" + block(depth + 1, loop, next) + "end\n";
        case 7: return "if " + v + " then\n" + block(depth + 1, loop, next) + "else\n" + block(depth + 1, loop, next) + "end\n";
        case 8: return "for i = 1, 3 do\ntick()\n" + block(depth + 1, true, label) + "::" + label + "::\nend\n";
        case 9: return "while " + v + " do\ntick()\n" + block(depth + 1, true, label) + "::" + label + "::\nend\n";
        case 10: return "repeat\ntick()\nlocal z = " + value(0) + "\n" + block(depth + 1, true, "") + "until z or " + v + "\n";
        case 11: return "do\n" + block(depth + 1, loop, label) + "if " + v + " then goto " + label + " end\n" + block(depth + 1, loop, label) + "::" + label + "::\nend\n";
        default: return "do local c, a = f(" + v + ")\n" + block(depth + 1, loop, next) + "end\n";
        }
    }
    std::string block(int depth, bool loop, const std::string& next) {
        std::string s;
        for (int i = below(4); i >= 0; i--) s += statement(depth, loop, next);
        return s;
    }
};

TEST(decompile_random_programs) {
    for (uint32_t seed = 1; seed <= 400; seed++) decompileAndRun(RandomProgram::make(seed));
}

// ------------------------------------------------------------------------------- protection

TEST(protection_keeps_behaviour) {
    for (const std::string& v : kVersions) {
        for (int level = 1; level <= 4; level++) {
            std::string at = v + " level " + std::to_string(level);
            Json c = call("compile", kProgram, withOpts(v, "\"obfuscate\":true,\"level\":" + std::to_string(level)));
            CHECK(ok(c), at + ": " + message(c));
            // the virtual machine is for 5.3; other versions get the strongest source tier
            int applied = level == 4 && v != "5.3" ? 3 : level;
            CHECK(contains(message(c), applied == 4 ? "virtualized (VM, level 4)" : "obfuscated (level " + std::to_string(applied) + ")"), at + ": " + message(c));
            CHECK(!contains(message(c), "unverified"), at);
            std::string source = file(call("restore", file(c, "Compiled")), "Decompiled");
            CHECK(source != kProgram && !contains(source, "\"stop\""), at);
            Json r = call("run", source, forLua(v));
            SAME(output(r), kProgramOutput, at);
            SAME(r.get("run").get_str("returns"), "5\t3", at);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    int ran = 0;
    for (const Case& c : cases()) {
        if (!contains(c.name, only)) continue;
        ran++;
        int before = g_failed;
        try {
            c.run();
        } catch (const std::exception& e) {
            checkThat(false, 0, std::string("exception: ") + e.what());
        }
        std::printf("%s %s\n", g_failed == before ? "ok  " : "FAIL", c.name);
        std::fflush(stdout);
    }
    std::printf("%d tests, %d checks, %d failed\n", ran, g_checks, g_failed);
    return g_failed || !ran ? 1 : 0;
}
