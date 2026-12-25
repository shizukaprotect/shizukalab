// ShizukaProtect - engine facade.
// A single string-in / JSON-out entry point shared by the CLI bridge and the Android JNI layer.
// Operations: status, compile, restore, extract, info, check, inspect, run, repl, format, lint, diff,
// benchmark, minify, convert, metrics, strings, compat.
#pragma once

#include <string>
#include <vector>

#include "luau.hpp"

namespace shz {

std::string engineCall(const std::string& op, const std::string& name, const std::string& data, const std::string& optsJson);

// The convert op without the JSON around it, so that the bytes of the result stay exact: Luau
// source to Lua `version` ("5.3" or "5.4"). False with `err` set when that is not possible.
// `library` and `use` are those of portLuau; a name that ends in .luau turns Auto into Add.
bool convertLuau(const std::string& name, const std::string& data, const std::string& version,
                 std::string& out, std::vector<PortNote>& notes, std::string& err,
                 Library library = Library::Auto, LibraryUse* use = nullptr);

}
