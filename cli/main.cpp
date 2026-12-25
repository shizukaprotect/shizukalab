// ShizukaProtect CLI (shizuka / shizuka_cli)
//
// Usage:
//   shizuka                         print engine status (JSON)
//   shizuka <op> <name> [opts]      run an engine op; file data on stdin, JSON result on stdout
//                                   op: status compile restore extract info check inspect run repl format
//                                   lint diff benchmark minify convert metrics strings compat
//   shizuka serve                   IDA-style interactive inspection protocol (JSON lines on stdin/stdout)
//   shizuka disasm <file>           print a disassembly listing of a .lua / .luac / .lhc
//   shizuka decompile <file> [-p P] print decompiled Lua source of a .lua / .luac / .lhc
//   shizuka convert <file> [-l V] [--library | --no-library]
//                                   print a Luau source file as standard Lua 5.3 (or -l 5.4); notes on stderr.
//                                   Local stand-ins are added for Luau library functions if the file is
//                                   recognizably Luau; the two options force that on or off.
//                                   With JSON opts after the name, "convert" is the plain op above.
//
// The <op> form is the same string-in / JSON-out contract the Android app uses over JNI.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "app.hpp"
#include "capsule.hpp"
#include "engine.hpp"
#include "fsutil.hpp"
#include "lua_chunk.hpp"
#include "lua_decompile.hpp"
#include "lua_format.hpp"

namespace {

using shzx::Bytes;

Bytes read_stdin() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    Bytes data;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, stdin)) > 0) data.insert(data.end(), buf, buf + n);
    return data;
}

std::string to_core(const Bytes& b) { return std::string(b.begin(), b.end()); }

// Resolve a file to standard Lua 5.3 bytecode: .lhc capsule -> unpack; text -> compile; else as-is.
Bytes load_bytecode(const Bytes& data, const std::string& password) {
    if (!data.empty() && shz::isCapsule(to_core(data))) {
        shz::Capsule c = shz::unpack(to_core(data), password);
        if (c.bytecode.empty()) throw std::runtime_error("capsule has no bytecode");
        return Bytes(c.bytecode.begin(), c.bytecode.end());
    }
    if (shzx::lua::is_lua_chunk(data)) return data;
    return shzx::lua::compile_lua(data, "@input.lua");
}

int engine_op(int argc, char** argv) {
    // With no arguments argv[1] is NULL: default to the documented "status" op.
    std::string op = argc > 1 ? argv[1] : "status";
    std::string name = argc > 2 ? argv[2] : "";
    std::string opts = argc > 3 ? argv[3] : "{}";
    std::string data;
    if (op != "status") {
        Bytes d = read_stdin();
        data.assign(d.begin(), d.end());
    }
    std::string out = shz::engineCall(op, name, data, opts);
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fputc('\n', stdout);
    return 0;
}

int cmd_disasm(const std::string& file) {
    Bytes data = shzx::read_file(shzx::u8path(file));
    Bytes bc = load_bytecode(data, "");
    shzx::lua::LuaChunk chunk = shzx::lua::LuaChunk::parse(bc);
    std::string text = shzx::lua::disassemble(chunk);
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
    return 0;
}

int cmd_decompile(const std::string& file, const std::string& password) {
    Bytes data = shzx::read_file(shzx::u8path(file));
    Bytes bc = load_bytecode(data, password);
    shzx::lua::LuaChunk chunk = shzx::lua::LuaChunk::parse(bc);
    shzx::lua::DecompileResult res = shzx::lua::decompile(chunk);
    std::fwrite(res.source.data(), 1, res.source.size(), stdout);
    if (!res.compiles) {
        std::string note = "-- note: decompiled source did not recompile cleanly: " + res.compile_error + "\n";
        std::fwrite(note.data(), 1, note.size(), stderr);
    }
    return res.compiles ? 0 : 2;
}

int cmd_convert(const std::string& file, const std::string& version, shz::Library library) {
    std::string out, err;
    std::vector<shz::PortNote> notes;
    shz::LibraryUse use;
    if (!shz::convertLuau(file, to_core(shzx::read_file(shzx::u8path(file))), version, out, notes, err, library, &use)) throw std::runtime_error(err);
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::fwrite(out.data(), 1, out.size(), stdout);
    if (!use.added.empty()) {
        std::string names;
        for (const std::string& a : use.added) names += (names.empty() ? "" : ", ") + a;
        std::fprintf(stderr, "note: added stand-ins for %s\n", names.c_str());
    }
    for (const shz::PortNote& n : notes) std::fprintf(stderr, "note: line %d: %s\n", n.line, n.message.c_str());
    return 0;
}

}

int main(int argc, char** argv) {
    std::string cmd = argc > 1 ? argv[1] : "status";
    try {
        if (cmd == "serve") return shzx::app::serve();
        if (cmd == "disasm") {
            if (argc < 3) { std::fprintf(stderr, "usage: shizuka disasm <file>\n"); return 1; }
            return cmd_disasm(argv[2]);
        }
        if (cmd == "decompile") {
            if (argc < 3) { std::fprintf(stderr, "usage: shizuka decompile <file> [-p password]\n"); return 1; }
            std::string pw;
            for (int i = 3; i + 1 < argc; i++)
                if (std::strcmp(argv[i], "-p") == 0 || std::strcmp(argv[i], "--password") == 0) pw = argv[i + 1];
            return cmd_decompile(argv[2], pw);
        }
        // The op of the same name is always called with JSON opts.
        if (cmd == "convert" && !(argc > 3 && argv[3][0] == '{')) {
            if (argc < 3) { std::fprintf(stderr, "usage: shizuka convert <file> [-l 5.3|5.4] [--library | --no-library]\n"); return 1; }
            std::string version = "5.3";
            shz::Library library = shz::Library::Auto;
            for (int i = 3; i < argc; i++) {
                if (std::strcmp(argv[i], "--no-library") == 0) library = shz::Library::Keep;
                else if (std::strcmp(argv[i], "--library") == 0) library = shz::Library::Add;
                else if (std::strcmp(argv[i], "-l") == 0 && i + 1 < argc) version = argv[++i];
            }
            return cmd_convert(argv[2], version, library);
        }
        // Default: engine op (see the list at the top).
        return engine_op(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
