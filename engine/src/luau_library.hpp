// ShizukaProtect - stand-ins for the library functions that Luau has and Lua 5.3 / 5.4 lack.
#ifndef SHIZUKA_LUAU_LIBRARY_HPP
#define SHIZUKA_LUAU_LIBRARY_HPP

#include <map>
#include <string>

namespace shz {

// True if a stand-in exists. `name` is written as in the source: "table.create", "unpack".
bool hasStandIn(const std::string& name);

// What the user should know about a library name the source uses, or "" if there is nothing:
// it has no stand-in, or the stand-in cannot do all that the original does.
std::string libraryNote(const std::string& name);

// One line of Lua that declares the given stand-ins as locals. `locals` maps each library name
// to the name of the local. No global is written, and globals the source may replace later are
// read once, at the start.
std::string standInCode(const std::map<std::string, std::string>& locals);

}  // namespace shz

#endif
