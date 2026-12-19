// ShizukaProtect - small app-level helpers for the inspect/serve layer.
#pragma once

#include <string>

#include "fsutil.hpp"

namespace shzx {
namespace app {

struct Paths {
    fs::path home;  // where per-file analysis sidecars (renames/comments) are stored
};

const Paths& paths();
void set_home(const fs::path& home);
fs::path clean_path(const std::string& text);
fs::path backup_copy(const fs::path& path);

// The IDA-style interactive inspection protocol over stdin/stdout (one JSON request per line).
int serve();

// In-process variant of one serve step, for the Android JNI bridge (and any embedder): takes the
// project home dir and a single JSON request line, keeps one process-global inspection session
// (reset when `home` changes), and returns the JSON reply. Never throws.
std::string serve_request(const std::string& home, const std::string& line);

}
}
