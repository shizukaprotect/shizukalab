// ShizukaProtect - multi-version Lua backends (5.1, 5.3, 5.4).
//
// Each Lua release is compiled in its own translation unit (5.1 and 5.4 inside a private C++
// namespace, 5.3 as the existing C library), so the three interpreters coexist in one binary
// without symbol clashes. The engine talks to them only through this table of functions.
#pragma once

#include <string>
#include <vector>

namespace shz {
namespace ml {

struct RunLimits {
    long long instructions = 200LL * 1000 * 1000;  // VM instructions before the run is stopped
    size_t memory = 64u << 20;                      // bytes the script may allocate
    size_t output = 256u << 10;                     // bytes of print() output kept
};

struct RunResult {
    bool ok = false;
    std::string output;    // everything print() wrote
    std::string error;     // runtime/compile error, empty when ok
    std::string returns;   // tab-separated return values of the chunk
    bool outputCut = false, stepLimit = false, memLimit = false;
    long long steps = 0;   // approximate VM instructions executed
    long long micros = 0;  // wall-clock time of the run, in microseconds
};

struct Backend {
    const char* version;   // "5.1", "5.3", "5.4"
    const char* release;   // "Lua 5.1.5", ...
    unsigned char header;  // version byte in the bytecode header: 0x51, 0x53, 0x54
    // Compile source text (already normalised) to bytecode. `chunk` is the chunk name ("@file.lua").
    bool (*compile)(const std::string& src, const std::string& chunk, bool strip, std::string& out, std::string& err);
    // Syntax check only.
    bool (*check)(const std::string& src, const std::string& chunk, std::string& err);
    // luac -l -l style listing of a bytecode chunk of this version.
    bool (*list)(const std::string& bc, const std::string& chunk, size_t maxOut, std::string& out, bool& truncated, std::string& err);
    // Run source text in a sandbox: base/string/table/math/coroutine (+utf8) only, text-only load,
    // print() captured, instruction and memory limits. Bytecode is never executed.
    RunResult (*run)(const std::string& src, const std::string& chunk, const RunLimits& lim);
};

extern const Backend kLua51, kLua53, kLua54;

// Backend for a version string ("5.1"/"51"/"lua5.1" ...); nullptr when unsupported.
const Backend* backend(const std::string& version);
// Backend matching a bytecode header; nullptr when it is not a supported Lua chunk.
const Backend* backendForBytecode(const std::string& bc);
const std::vector<const Backend*>& backends();

}  // namespace ml
}  // namespace shz
