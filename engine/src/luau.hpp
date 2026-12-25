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

// What to do about general-purpose library functions that Luau has and Lua lacks (table.create,
// string.split, bit32 ...; see luau_library.hpp).
enum class Library {
    Keep,  // leave them to whoever runs the result
    Auto,  // Add, but only if the syntax shows that this is Luau: plain Lua may get the same names
           // from another file, with a meaning of their own
    Add    // put local stand-ins for those the source uses in front of its first statement
};
struct LibraryUse {
    std::vector<std::string> added, held;  // held: Auto left them out
};

// Rewrites what Luau adds to the language into plain Lua: type annotations are dropped, and
// compound assignment, continue, if-expressions, string interpolation, loops over a bare
// table and digit separators are spelled out. Everything else, comments and line numbers
// included, stays as written. The source is only read, never executed.
//
// `notes` lists places where the result rests on an assumption. Returns false with `err` set if
// the source is not Luau, or cannot be expressed faithfully.
bool portLuau(const std::string& src, std::string& out, std::vector<PortNote>& notes, std::string& err,
              Library library = Library::Auto, LibraryUse* use = nullptr);

}  // namespace shz

#endif
