// ShizukaProtect - a small, bounded fuzzer for everything that parses input.
//
//   shizuka_fuzz [rounds] [first round]      default: 3000 rounds from 1
//
// Each round damages one sample and gives it to the engine. Refusing it is fine; crashing, hanging
// or handing out code that is another program is not. "shizuka_fuzz 1 N" repeats the round N that
// a failure names: the damage depends on this number only (a capsule also has a random salt).
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "json.hpp"
#include "lua_chunk.hpp"
#include "lua_decompile.hpp"
#include "program.hpp"

using check::call;
using check::forLua;
using check::Json;

namespace {

volatile std::sig_atomic_t g_round = 0;

void crashed(int signal) {
    std::fprintf(stderr, "round %d: signal %d\n", (int)g_round, signal);
    std::_Exit(2);
}

const char* const kLua[] = {
    "local t = { 1, x = 'a', [3] = [[long]] }\nfor k, v in pairs(t) do print(k, v) end\nreturn #t, ...\n",
    "local function f(a, ...)\n  if a > 1 and not (a == 3) then return f(a - 1, ...) else return select('#', ...) end\nend\nprint(f(5, nil, 2))\n",
    "--[[ note ]] local s = \"q\\\"\\065\\n\" .. 'x' .. 0x1F -- end\nwhile #s < 9 do s = s .. s if #s > 5 then break end end\nrepeat local n = 1. until n\n",
    "local o = {}\nfunction o.a.b:c() self.n = (self.n or 0) + 1; return self end\no:c() [1] = - - 2 ^ 3 // 1\ngoto l ::l::\n",
};
const char* const kLuau[] = {
    "type P<T> = { x: number, [string]: T? }\nlocal function f<T>(a: T, ...: any): (T, number) return a, 1 end\nlocal n: number = 0b11 n += 1_0\n",
    "for i = 1, 3 do if i == 2 then continue end print(`{i} {if i > 1 then `a{i}` else \"b\"}`) end\nfor k, v in { 1 } do print(k :: any) end\n",
    "local t = table.create(2, 0)\nrepeat local x = math.clamp(#t, 0, 1) x -= 1 until x < 0\n@native function g() return string.split('a,b', ',') end\n",
};
const char* const kJson[] = {
    "{\"lua\":\"5.4\",\"level\":3,\"strip\":false,\"password\":null,\"steps\":-1.5e3}",
    "{\"op\":\"open\",\"list\":[1,2,{\"a\":\"\\u00e9\\n\"}],\"x\":true}",
};
const char* const kPieces[] = {"end", "do", "function", "(", ")", "{", "}", "[[", "]]", "[=[", "--", "--[[", "\"", "'", "\\", "\\z",
                               "`", "{", "::", "..", "...", "=", "<", ">", "//", "0x", "1e", ".", ",", ";", ":", "?", "|", "until",
                               "then", "if", "else", "local", "return", "goto", "continue", "+=", "\n", "\r", "\r\n", " "};

class Damage {
public:
    explicit Damage(unsigned round) : random_(round) {}
    size_t below(size_t n) { return n ? random_() % n : 0; }

    template <size_t N>
    std::string pick(const char* const (&samples)[N]) { return samples[below(N)]; }

    std::string text(std::string s) {
        for (size_t i = below(4); i > 0; i--) {
            size_t at = below(s.size() + 1);
            switch (below(4)) {
                case 0: s.insert(at, pick(kPieces)); break;
                case 1: s.erase(at, 1 + below(6)); break;
                case 2: s.insert(at, s.substr(below(s.size()), below(30))); break;
                default: s = bytes(s, 1);
            }
        }
        return s;
    }
    std::string bytes(std::string s, size_t changes) {
        for (; changes > 0 && !s.empty(); changes--) s[below(s.size())] = char(below(256));
        if (below(8) == 0) s.resize(below(s.size() + 1));
        return s;
    }

private:
    std::mt19937 random_;
};

bool g_bad = false;

void complain(const std::string& what, const std::string& input) {
    g_bad = true;
    std::fprintf(stderr, "round %d: %s\n  input: %s\n", (int)g_round, what.c_str(), shz::jsonString(input).c_str());
}

void sourceRound(Damage& d) {
    const shz::ml::Backend& lua = *shz::ml::backends()[d.below(3)];
    const std::string source = d.text(d.pick(kLua)), opts = forLua(lua.version);
    // The JSON around a result can only carry valid UTF-8, and a "#" line is dropped on the way in.
    std::string before;
    if (source[0] != '#' && Json::parse(shz::jsonString(source)).as_string() == source) before = check::program(lua, source);
    for (const char* op : {"format", "minify"}) {
        Json r = call(op, source, opts);
        if (before.empty() || !r.get_bool("ok")) continue;
        if (check::program(lua, r.get_str(op[0] == 'f' ? "formatted" : "minified")) != before) complain(std::string(op) + " changed the program", source);
    }
    for (const char* op : {"lint", "metrics", "strings", "check", "compat"}) call(op, source, opts);
}

void luauRound(Damage& d) {
    const std::string source = d.text(d.pick(kLuau));
    for (const char* version : {"5.3", "5.4"}) {
        Json r = call("convert", source, forLua(version));
        if (r.get_bool("ok") && !call("check", r.get_str("converted"), forLua(version)).get_bool("ok")) complain("converted code does not compile", source);
    }
}

void capsuleRound(Damage& d) {
    static const std::string capsule = check::unbase64(call("compile", kLua[0]).get("outputs")[0].get_str("data"));
    const std::string bad = d.bytes(capsule, 1 + d.below(3));
    for (const char* op : {"info", "restore", "extract"}) {
        Json r = call(op, bad);
        // With the password flag set by the damage, info has only read the header, and says so.
        bool opened = r.get_bool("ok") && r.get_str("message").find("enter the password") == std::string::npos;
        if (opened && bad != capsule) complain(std::string(op) + " accepted a damaged capsule", bad);
    }
    call("inspect", bad);  // takes what is no longer marked as a capsule for source
}

// The decompiler reads the chunk with its own parser, so damage has to be handled there.
void chunkRound(Damage& d) {
    static std::vector<shzx::Bytes> chunks;
    if (chunks.empty())
        for (const char* source : kLua) chunks.push_back(shzx::lua::compile_lua(shzx::to_bytes(source), "@fuzz.lua"));
    const std::string bad = d.bytes(shzx::to_string(chunks[d.below(chunks.size())]), 1 + d.below(3));
    try {
        shzx::lua::LuaChunk chunk = shzx::lua::LuaChunk::parse(shzx::to_bytes(bad));
        shzx::lua::disassemble(chunk);
        shzx::lua::decompile(chunk, false);
    } catch (const std::exception&) {
        // refused
    }
}

void jsonRound(Damage& d) {
    const std::string text = d.text(d.pick(kJson));
    shz::JObject flat;
    shz::parseFlatObject(text, flat);
    try {
        const std::string once = Json::parse(text).dump();
        if (Json::parse(once).dump() != once) complain("JSON changes when written and read again", text);
    } catch (const std::exception&) {
        // refused
    }
}

}  // namespace

int main(int argc, char** argv) {
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 3000, first = argc > 2 ? std::atoi(argv[2]) : 1;
    for (int s : {SIGSEGV, SIGABRT, SIGFPE, SIGILL}) std::signal(s, crashed);
    void (*const kinds[])(Damage&) = {sourceRound, luauRound, capsuleRound, chunkRound, jsonRound};
    for (int i = 0; i < rounds; i++) {
        g_round = first + i;
        Damage d(static_cast<unsigned>(g_round));
        try {
            kinds[g_round % 5](d);
        } catch (const std::exception& e) {
            complain(std::string("exception: ") + e.what(), "");
        }
    }
    std::printf("%d rounds, %s\n", rounds, g_bad ? "FAILED" : "nothing found");
    return g_bad ? 1 : 0;
}
