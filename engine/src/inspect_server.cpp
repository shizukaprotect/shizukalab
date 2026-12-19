// ShizukaProtect - IDA-style interactive inspection server.
//
// One JSON request per line on stdin; one JSON reply per line on stdout. Operates on your own Lua:
// a ".lua" source (compiled in memory), a standard ".luac" (stock Lua 5.3 bytecode) or a ".lhc"
// encrypted capsule (the bytecode inside is inspected). No game format, no opcode remap.
//
// Protocol (see README for the full contract):
//   {"id":N,"cmd":"open","file":"...", ["password":"..."]}
//   cmd one of: hello open close listing functions strings consts set_const const_refs xrefs
//               info patch nop comment rename resolve save source compile_save hex dirty disasm quit
#include <cstdio>
#include <iostream>
#include <memory>

#include "app.hpp"
#include "capsule.hpp"
#include "console.hpp"
#include "jsonx.hpp"
#include "lua_chunk.hpp"
#include "lua_decompile.hpp"
#include "lua_format.hpp"
#include "lua_view.hpp"
#include "strutil.hpp"

namespace shzx {
namespace app {

namespace {

// Bridge between the inspector's Bytes (vector<uint8_t>) and the core capsule's Bytes (std::string).
std::string to_core(const Bytes& b) { return std::string(b.begin(), b.end()); }
Bytes from_core(const std::string& s) { return Bytes(s.begin(), s.end()); }

struct Session {
    fs::path file;
    Bytes data;
    std::unique_ptr<lua::Workspace> ws;
    std::vector<std::tuple<std::string, size_t, std::string>> edits;
    bool pseudo = false;
    bool from_source = false;   // opened from .lua text: compiled in memory, no bytecode written to disk
    bool from_capsule = false;  // opened from a .lhc capsule
    std::string password;       // capsule password, if any

    lua::Workspace& need() {
        if (!ws) throw UserError("no file is open");
        return *ws;
    }
};

Json target_json(lua::Workspace& ws, const std::vector<lua::Target>& ts) {
    Json out = Json::array();
    for (auto& t : ts) {
        Json r = Json::array();
        r.push(t.path);
        r.push(t.pc);
        std::string desc = ws.name(t.path);
        if (t.pc >= 0) {
            desc += fmt("+%04d", t.pc);
            auto it = ws.funcs.find(t.path);
            if (it != ws.funcs.end() && size_t(t.pc) < it->second.proto->code.size())
                desc += "  " + ws.mnemonic(it->second.proto->code[size_t(t.pc)]);
        }
        r.push(desc);
        out.push(r);
    }
    return out;
}

// Compile a text Lua source with the embedded Lua 5.3 compiler and open a workspace on the
// resulting standard bytecode; this lets .lua source files be inspected like compiled ones.
std::unique_ptr<lua::Workspace> source_workspace(const Bytes& data, const fs::path& p) {
    for (size_t i = 0; i < data.size() && i < 4096; i++) {
        if (data[i] == 0 && !(data.size() >= 2 && ((data[0] == 0xFF && data[1] == 0xFE) || (data[0] == 0xFE && data[1] == 0xFF))))
            throw UserError("not a Lua file: neither compiled bytecode (\\x1bLua) nor text source.");
    }
    if (!lua::have_embedded_lua()) throw UserError("This is a Lua source file; the embedded Lua 5.3 compiler is required to open it.");
    Bytes std_chunk;
    try {
        std_chunk = lua::compile_lua(data, "@" + path_str(p.filename()));
    } catch (const std::exception& e) {
        throw UserError(std::string("could not compile the Lua source: ") + e.what());
    }
    return std::make_unique<lua::Workspace>(std_chunk, lua::Workspace::db_path_for(paths().home, p));
}

bool valid_utf8(const Bytes& b) {
    size_t i = 0, n = b.size();
    while (i < n) {
        uint8_t c = b[i];
        size_t k = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : 9;
        if (k == 9 || i + k >= n) return false;
        for (size_t j = 1; j <= k; j++)
            if ((b[i + j] & 0xC0) != 0x80) return false;
        i += k + 1;
    }
    return true;
}

std::string display_source(const Bytes& raw, bool& converted) {
    converted = false;
    Bytes b = raw;
    bool utf16 = b.size() >= 2 && ((b[0] == 0xFF && b[1] == 0xFE) || (b[0] == 0xFE && b[1] == 0xFF));
    if (utf16) {
        Bytes t = lua::normalize_source(b);
        return std::string(t.begin(), t.end());
    }
    if (b.size() >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) b.erase(b.begin(), b.begin() + 3);
    if (valid_utf8(b)) return std::string(b.begin(), b.end());
    return latin1_to_utf8(b.data(), b.size());
}

void check_pc(lua::Workspace& ws, const std::string& path, int pc) {
    auto it = ws.funcs.find(path);
    if (it == ws.funcs.end()) throw UserError("no such function: " + path);
    if (pc < 0 || size_t(pc) >= it->second.proto->code.size()) throw UserError(fmt("%s has no instruction %d", path.c_str(), pc));
}

// Extract inspectable standard Lua bytecode from a file: a .lhc capsule, raw bytecode, or (if text) compiled.
Bytes bytecode_from_capsule(const Bytes& data, const std::string& password) {
    shz::Capsule c = shz::unpack(to_core(data), password);
    if (c.bytecode.empty()) throw UserError("this capsule has no bytecode to inspect");
    return from_core(c.bytecode);
}

Json handle(Session& s, const Json& req) {
    std::string cmd = req.get_str("cmd");
    Json r = Json::object();
    if (cmd == "hello") {
        r["home"] = path_str(paths().home);
        r["lua"] = lua::have_embedded_lua();
        r["version"] = std::string(lua::VERSION);
        return r;
    }
    if (cmd == "open") {
        fs::path p = clean_path(req.get_str("file"));
        if (!is_file(p)) throw UserError("file not found: " + path_str(p));
        Bytes data = read_file(p);
        std::string password = req.get_str("password");
        std::unique_ptr<lua::Workspace> ws;
        bool from_source = false, from_capsule = false;
        try {
            if (!data.empty() && shz::isCapsule(to_core(data))) {
                from_capsule = true;
                Bytes bc = bytecode_from_capsule(data, password);
                ws = std::make_unique<lua::Workspace>(bc, lua::Workspace::db_path_for(paths().home, p));
            } else if (lua::is_lua_chunk(data)) {
                ws = std::make_unique<lua::Workspace>(data, lua::Workspace::db_path_for(paths().home, p));
            } else {
                from_source = true;
                ws = source_workspace(data, p);
            }
        } catch (const UserError&) {
            throw;
        } catch (const shz::CapsuleError& e) {
            throw UserError(std::string("could not open capsule: ") + e.what());
        } catch (const std::exception& e) {
            throw UserError(std::string("could not read the Lua file (corrupt or unsupported format): ") + e.what());
        }
        s.file = p;
        s.data = std::move(data);
        s.ws = std::move(ws);
        s.edits.clear();
        s.from_source = from_source;
        s.from_capsule = from_capsule;
        s.password = password;
        r["from_source"] = from_source;
        r["from_capsule"] = from_capsule;
        r["name"] = path_str(p.filename());
        r["size"] = (unsigned long long)s.data.size();
        r["functions"] = (unsigned long long)s.ws->order.size();
        return r;
    }
    if (cmd == "close") {
        s.ws.reset();
        s.edits.clear();
        return r;
    }
    lua::Workspace& ws = s.need();
    std::string path = req.get_str("path", "main");
    long long pc_raw = req.get_int("pc", -1);
    if (pc_raw < -1 || pc_raw > 0x7FFFFFFF) throw UserError("invalid instruction number (pc)");
    int pc = int(pc_raw);
    if (req.has("path") && cmd != "resolve" && !ws.funcs.count(path)) throw UserError("no such function: " + path);
    if (cmd == "listing") {
        s.pseudo = req.get_bool("pseudo", s.pseudo);
        Json lines = Json::array();
        for (auto& l : ws.listing(s.pseudo)) {
            Json j = Json::array();
            j.push(l.kind);
            j.push(l.path);
            j.push(l.pc);
            Json segs = Json::array();
            for (auto& sg : l.segs) {
                Json x = Json::array();
                x.push(sg.color);
                x.push(sg.text);
                segs.push(x);
            }
            j.push(segs);
            Json tg = Json::array();
            for (auto& t : l.targets) {
                Json x = Json::array();
                x.push(t.path);
                x.push(t.pc);
                tg.push(x);
            }
            j.push(tg);
            lines.push(j);
        }
        r["lines"] = lines;
        r["dirty"] = (unsigned long long)(ws.patched.size() + s.edits.size());
        return r;
    }
    if (cmd == "disasm") {
        // Plain-text disassembly of the whole chunk (or one function when "path" is given).
        if (req.has("path")) {
            lua::LuaChunk one = lua::LuaChunk::parse(ws.serialize());
            // Reuse the whole-chunk disassembler; callers filter by the function header lines.
            r["text"] = lua::disassemble(one);
        } else {
            r["text"] = lua::disassemble(ws.chunk);
        }
        return r;
    }
    if (cmd == "functions") {
        Json rows = Json::array();
        for (auto& [p, name, ncode, nk, xr] : ws.functions()) {
            Json row = Json::array();
            row.push(p);
            row.push(name);
            row.push((unsigned long long)ncode);
            row.push((unsigned long long)nk);
            row.push(xr);
            rows.push(row);
        }
        r["rows"] = rows;
        return r;
    }
    if (cmd == "strings") {
        Json rows = Json::array();
        for (auto& si : ws.strings()) {
            Json row = Json::array();
            row.push(si.text);
            row.push((unsigned long long)si.owners.size());
            row.push(target_json(ws, si.refs));
            rows.push(row);
        }
        r["rows"] = rows;
        return r;
    }
    if (cmd == "consts") {
        Json rows = Json::array();
        for (auto& c : lua::list_constants(ws.chunk)) {
            Json row = Json::array();
            row.push(c.path);
            row.push((unsigned long long)c.index);
            row.push(c.type_name());
            std::string text = c.text;
            bool pending = false;
            for (auto& e : s.edits)
                if (std::get<0>(e) == c.path && std::get<1>(e) == c.index) {
                    text = std::get<2>(e);
                    pending = true;
                }
            row.push(text);
            row.push(pending);
            rows.push(row);
        }
        r["rows"] = rows;
        return r;
    }
    if (cmd == "set_const") {
        size_t idx = size_t(req.get_int("idx"));
        std::string value = req.get_str("value");
        auto trial = lua::LuaChunk::parse(ws.serialize());
        for (auto& e : s.edits) lua::set_constant(trial, std::get<0>(e), std::get<1>(e), std::get<2>(e));
        lua::set_constant(trial, path, idx, value);
        std::string shown = lua::format_const(trial.find(path)->consts[idx]);
        bool replaced = false;
        for (auto& e : s.edits)
            if (std::get<0>(e) == path && std::get<1>(e) == idx) {
                std::get<2>(e) = value;
                replaced = true;
            }
        if (!replaced) s.edits.emplace_back(path, idx, value);
        r["text"] = shown;
        r["dirty"] = (unsigned long long)(ws.patched.size() + s.edits.size());
        return r;
    }
    if (cmd == "const_refs") {
        r["refs"] = target_json(ws, ws.const_refs(path, size_t(req.get_int("idx"))));
        return r;
    }
    if (cmd == "xrefs") {
        r["refs"] = target_json(ws, ws.xrefs(path, pc));
        return r;
    }
    if (cmd == "info") {
        r["name"] = ws.name(path);
        auto it = ws.comment_map().find(pc < 0 ? path : path + ":" + std::to_string(pc));
        r["comment"] = it != ws.comment_map().end() ? it->second : "";
        if (pc >= 0) {
            check_pc(ws, path, pc);
            r["asm"] = ws.asm_text(path, pc);
        }
        return r;
    }
    if (cmd == "patch" || cmd == "nop") {
        check_pc(ws, path, pc);
        if (cmd == "patch") ws.patch(path, pc, req.get_str("text"));
        else ws.nop(path, pc);
        r["asm"] = ws.asm_text(path, pc);
        r["dirty"] = (unsigned long long)(ws.patched.size() + s.edits.size());
        return r;
    }
    if (cmd == "comment") {
        ws.set_comment(path, pc, req.get_str("text"));
        return r;
    }
    if (cmd == "rename") {
        ws.rename(path, req.get_str("name"));
        return r;
    }
    if (cmd == "resolve") {
        std::string t = trim(req.get_str("expr"));
        if (t.empty()) throw UserError("type where to go");
        std::string cur = req.get_str("current", "main");
        std::string p = cur;
        int target = -1;
        size_t colon = t.rfind(':');
        std::string head = colon == std::string::npos ? "" : t.substr(0, colon);
        std::string tail = colon == std::string::npos ? t : t.substr(colon + 1);
        if (starts_with(lower_ascii(tail), "loc_")) tail = tail.substr(4);
        auto digits = [](const std::string& x) {
            if (x.empty()) return false;
            for (char c : x)
                if (!std::isdigit(static_cast<unsigned char>(c))) return false;
            return true;
        };
        if (!head.empty() && digits(tail)) {
            p = head;
            target = std::stoi(tail);
        } else if (starts_with(lower_ascii(t), "loc_") && digits(t.substr(4))) {
            target = std::stoi(t.substr(4));
        } else if (digits(t)) {
            target = std::stoi(t);
        } else {
            p = t;
        }
        if (!ws.has_func(p)) {
            std::string found;
            for (auto& o : ws.order)
                if (unicode_lower(ws.name(o)) == unicode_lower(p)) {
                    found = o;
                    break;
                }
            if (found.empty()) throw UserError("not found: " + p);
            p = found;
        }
        if (target >= 0 && size_t(target) >= ws.funcs.at(p).proto->code.size())
            throw UserError(fmt("%s has no instruction %d", p.c_str(), target));
        r["path"] = p;
        r["pc"] = target;
        return r;
    }
    if (cmd == "save") {
        if (s.from_source)
            throw UserError("This file was opened from Lua source; instruction/constant patches cannot be saved. Edit in the Source tab and use \"Compile and save\".");
        if (s.from_capsule)
            throw UserError("This file was opened from a .lhc capsule; patch the bytecode via the capsule tools instead.");
        Bytes now = read_file(s.file);
        if (now != s.data) throw UserError("The file changed elsewhere after it was opened. Close and reopen it.");
        auto trial = lua::LuaChunk::parse(ws.serialize());
        for (auto& e : s.edits) {
            try {
                lua::set_constant(trial, std::get<0>(e), std::get<1>(e), std::get<2>(e));
            } catch (const std::exception& ex) {
                throw UserError(std::get<0>(e) + " #" + std::to_string(std::get<1>(e)) + ": " + ex.what());
            }
        }
        Bytes fresh = trial.serialize();
        fs::path bk = backup_copy(s.file);
        write_atomic(s.file, fresh);
        for (auto& e : s.edits) lua::set_constant(ws.chunk, std::get<0>(e), std::get<1>(e), std::get<2>(e));
        size_t count = ws.patched.size() + s.edits.size();
        s.edits.clear();
        ws.patched.clear();
        s.data = fresh;
        r["backup"] = path_str(bk);
        r["count"] = (unsigned long long)count;
        return r;
    }
    if (cmd == "source") {
        if (s.from_source && path == "main" && s.edits.empty() && ws.patched.empty()) {
            bool converted = false;
            r["source"] = display_source(s.data, converted);
            r["functions"] = (unsigned long long)ws.order.size();
            r["structured"] = (unsigned long long)ws.order.size();
            r["flat"] = 0;
            r["failed"] = 0;
            r["compiles"] = true;
            r["compile_error"] = "";
            r["whole"] = true;
            Json notes = Json::array();
            if (converted) notes.push(std::string("The file is not UTF-8; it was read as Latin-1."));
            r["notes"] = notes;
            return r;
        }
        auto trial = lua::LuaChunk::parse(ws.serialize());
        for (auto& e : s.edits) lua::set_constant(trial, std::get<0>(e), std::get<1>(e), std::get<2>(e));
        bool whole = path == "main";
        lua::DecompileResult res = whole ? lua::decompile(trial) : lua::decompile_function(trial, path);
        r["source"] = res.source;
        r["functions"] = res.functions;
        r["structured"] = res.structured;
        r["flat"] = res.flat;
        r["failed"] = res.failed;
        r["compiles"] = res.compiles;
        r["compile_error"] = res.compile_error;
        r["whole"] = whole;
        Json notes = Json::array();
        for (size_t i = 0; i < res.notes.size() && i < 50; i++) notes.push(res.notes[i]);
        r["notes"] = notes;
        return r;
    }
    if (cmd == "compile_save") {
        if (!lua::have_embedded_lua()) throw UserError("This build has no embedded Lua 5.3 compiler.");
        if (s.from_capsule) throw UserError("This file was opened from a .lhc capsule; recompile and re-pack it with the capsule tools.");
        Bytes now = read_file(s.file);
        if (now != s.data) throw UserError("The file changed elsewhere after it was opened. Close and reopen it.");
        if (!ws.patched.empty() || !s.edits.empty())
            throw UserError("There are unsaved instruction/constant changes. Save them first or reopen the file.");
        Bytes src = to_bytes(req.get_str("source"));
        Bytes std_chunk;
        try {
            std_chunk = lua::compile_lua(src, "@" + path_str(s.file.filename()));
        } catch (const std::exception& e) {
            throw UserError(std::string("compile error: ") + e.what());
        }
        fs::path bk = backup_copy(s.file);
        if (s.from_source) {
            // keep the .lua as text on disk; the workspace tracks the compiled view
            write_atomic(s.file, src);
            s.data = src;
            s.ws = source_workspace(src, s.file);
        } else {
            write_atomic(s.file, std_chunk);
            s.data = std_chunk;
            s.ws = std::make_unique<lua::Workspace>(std_chunk, lua::Workspace::db_path_for(paths().home, s.file));
        }
        s.edits.clear();
        r["warnings"] = Json::array();
        r["backup"] = path_str(bk);
        r["size"] = (unsigned long long)s.data.size();
        r["functions"] = (unsigned long long)s.ws->order.size();
        return r;
    }
    if (cmd == "hex") {
        Bytes data = ws.serialize();
        size_t limit = size_t(req.get_int("limit", 512 * 1024));
        Json lines = Json::array();
        for (size_t off = 0; off < data.size() && off < limit; off += 16) {
            std::string hx, asc;
            for (size_t i = 0; i < 16; i++) {
                if (off + i < data.size()) {
                    uint8_t b = data[off + i];
                    hx += fmt(i ? " %02x" : "%02x", b);
                    asc += (b >= 32 && b < 127) ? char(b) : '.';
                }
            }
            lines.push(fmt("%08zx  ", off) + pad_right(hx, 47) + "  " + asc);
        }
        r["lines"] = lines;
        return r;
    }
    if (cmd == "dirty") {
        r["dirty"] = (unsigned long long)(ws.patched.size() + s.edits.size());
        return r;
    }
    throw UserError("unknown request: " + cmd);
}

}

std::string serve_request(const std::string& home, const std::string& line) {
    con::set_quiet(true);
    static Session s;
    static std::string cur_home;
    static bool home_set = false;
    Json resp = Json::object();
    try {
        if (!home_set || home != cur_home) {
            set_home(u8path(home));
            cur_home = home;
            home_set = true;
            s = Session();  // drop any open file when the project folder changes
        }
        Json req = Json::parse(line);
        resp["id"] = req.get("id");
        if (req.get_str("cmd") == "quit") {
            s = Session();  // in-process: just close the open session
            resp["ok"] = true;
            return resp.dump();
        }
        resp["result"] = handle(s, req);
        resp["ok"] = true;
    } catch (const std::logic_error& e) {
        resp["ok"] = false;
        resp["error"] = std::string("invalid request (") + e.what() + ")";
    } catch (const std::exception& e) {
        resp["ok"] = false;
        resp["error"] = e.what();
    } catch (...) {
        resp["ok"] = false;
        resp["error"] = "unexpected engine error";
    }
    return resp.dump();
}

int serve() {
    con::set_quiet(true);
    Session s;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (trim(line).empty()) continue;
        Json resp = Json::object();
        try {
            Json req = Json::parse(line);
            resp["id"] = req.get("id");
            if (req.get_str("cmd") == "quit") {
                resp["ok"] = true;
                std::string out = resp.dump() + "\n";
                std::fwrite(out.data(), 1, out.size(), stdout);
                std::fflush(stdout);
                break;
            }
            resp["result"] = handle(s, req);
            resp["ok"] = true;
        } catch (const std::logic_error& e) {  // stoi/map::at: present a readable error
            resp["ok"] = false;
            resp["error"] = std::string("invalid request (") + e.what() + ")";
        } catch (const std::exception& e) {
            resp["ok"] = false;
            resp["error"] = e.what();
        }
        std::string out = resp.dump() + "\n";
        std::fwrite(out.data(), 1, out.size(), stdout);
        std::fflush(stdout);
    }
    return 0;
}

}
}
