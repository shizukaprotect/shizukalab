// ShizukaProtect - app-level helpers.
#include "app.hpp"

#include <cstdlib>
#include <ctime>

#include "strutil.hpp"

namespace shzx {
namespace app {

namespace {
Paths g_paths;
bool g_init = false;

fs::path default_home() {
#if defined(_WIN32)
    const char* base = std::getenv("APPDATA");
    fs::path h = base ? u8path(base) : fs::temp_directory_path();
#else
    const char* base = std::getenv("HOME");
    fs::path h = base ? u8path(base) : fs::temp_directory_path();
#endif
    return h / ".shizukaprotect";
}
}

const Paths& paths() {
    if (!g_init) {
        g_paths.home = default_home();
        g_init = true;
    }
    return g_paths;
}

void set_home(const fs::path& home) {
    g_paths.home = home;
    g_init = true;
}

fs::path clean_path(const std::string& text) {
    std::string t = trim(text);
    return u8path(t);
}

fs::path backup_copy(const fs::path& path) {
    fs::path bk = path;
    bk += "." + timestamp() + ".bak";
    std::error_code ec;
    fs::copy_file(path, bk, fs::copy_options::overwrite_existing, ec);
    return bk;
}

}
}
