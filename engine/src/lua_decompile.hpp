// ShizukaProtect - Lua 5.3 decompiler (structured output with a flat fallback).
#pragma once

#include <string>
#include <vector>

#include "lua_chunk.hpp"

namespace shzx {
namespace lua {

struct DecompileResult {
    std::string source;
    int functions = 0;
    int structured = 0;
    int flat = 0;
    int failed = 0;
    bool compiles = false;
    std::string compile_error;
    std::vector<std::string> notes;
};

DecompileResult decompile(const LuaChunk& chunk, bool verify = true);
DecompileResult decompile_function(const LuaChunk& chunk, const std::string& path);

}
}
