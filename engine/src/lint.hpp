// ShizukaProtect - checks for mistakes in the user's own Lua source that need its structure.
#ifndef SHIZUKA_LINT_HPP
#define SHIZUKA_LINT_HPP

#include <string>
#include <vector>

namespace shz {

struct Finding {
    int line;
    bool warn;         // false: worth a look, but harmless
    const char* code;
    std::string message;
};

// Parses the source (Lua 5.1 to 5.4) and reports code that cannot do what it says: unreachable
// statements, repeated conditions and keys, comparisons with a fixed outcome, bad format strings
// and the like. It never runs the code. Whatever could be deliberate is left out, and source that
// does not parse gives no findings, because the syntax check already covers it. Stops at 1000 findings.
std::vector<Finding> findMistakes(const std::string& src);

}  // namespace shz

#endif
