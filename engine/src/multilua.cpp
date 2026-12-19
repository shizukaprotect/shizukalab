// ShizukaProtect - Lua backend registry.
#include "multilua.hpp"

namespace shz {
namespace ml {

const std::vector<const Backend*>& backends() {
    static const std::vector<const Backend*> all = {&kLua51, &kLua53, &kLua54};
    return all;
}

const Backend* backend(const std::string& version) {
    std::string v;
    for (char c : version)
        if (c >= '0' && c <= '9') v += c;  // "5.4", "54", "lua5.4", "Lua 5.4" all map to "54"
    for (const Backend* b : backends()) {
        std::string w;
        for (const char* p = b->version; *p; p++)
            if (*p != '.') w += *p;
        if (v == w) return b;
    }
    return nullptr;
}

const Backend* backendForBytecode(const std::string& bc) {
    if (bc.size() < 5 || bc.compare(0, 4, "\033Lua") != 0) return nullptr;
    for (const Backend* b : backends())
        if ((unsigned char)bc[4] == b->header) return b;
    return nullptr;
}

}  // namespace ml
}  // namespace shz
