// ShizukaProtect - port the user's own Luau source to standard Lua 5.3 / 5.4.
#ifndef SHIZUKA_LUAU_HPP
#define SHIZUKA_LUAU_HPP

#include <string>
#include <vector>

namespace shz {

struct PortNote {
    int line;
    std::string message;
};

// Rewrites what Luau adds to the language into plain Lua: type annotations are dropped, and
// compound assignment, continue, if-expressions, string interpolation, loops over a bare
// table and digit separators are spelled out. Everything else, comments and line numbers
// included, stays as written. The source is only read, never executed.
//
// It ports the language, not the library: table.create or string.split must be supplied by
// whoever runs the result. `notes` lists places where the result rests on an assumption.
// Returns false with `err` set if the source is not Luau, or cannot be expressed faithfully.
bool portLuau(const std::string& src, std::string& out, std::vector<PortNote>& notes, std::string& err);

}  // namespace shz

#endif
