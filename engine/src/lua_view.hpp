#pragma once

#include <map>
#include <tuple>
#include <set>
#include <string>
#include <vector>

#include "fsutil.hpp"
#include "lua_chunk.hpp"

namespace shzx {
namespace lua {

struct Seg {
    std::string color;
    std::string text;
};

struct Target {
    std::string path;
    int pc;
};

struct Line {
    std::string kind;
    std::string path;
    int pc = -1;
    std::string plain;
    std::vector<Seg> segs;
    std::vector<Target> targets;
};

struct FuncInfo {
    std::string path;
    Proto* proto = nullptr;
    std::string parent;
    int index = 0;
    std::string auto_name;
};

struct StringInfo {
    std::string text;
    std::vector<std::pair<std::string, size_t>> owners;
    std::vector<Target> refs;
};

class Workspace {
public:
    Workspace(const Bytes& data, const fs::path& db_path = {});
    static fs::path db_path_for(const fs::path& project_dir, const fs::path& file);

    void save_db() const;
    std::string name(const std::string& path) const;
    std::vector<Line> listing(bool pseudo_first);
    std::string operands(const std::string& path, int pc) const;
    std::string pseudo(const std::string& path, int pc) const;
    std::vector<Target> targets(const std::string& path, int pc) const;
    std::string mnemonic(uint32_t ins) const;
    std::map<int, std::vector<int>> labels(const std::string& path) const;
    std::vector<std::tuple<std::string, std::string, size_t, size_t, int>> functions() const;
    std::vector<Target> const_refs(const std::string& path, size_t idx) const;
    std::vector<StringInfo> strings() const;
    std::vector<Target> xrefs(const std::string& path, int pc) const;
    void set_comment(const std::string& path, int pc, const std::string& text);
    void rename(const std::string& path, const std::string& name);
    uint32_t assemble(const std::string& path, int pc, const std::string& text) const;
    uint32_t patch(const std::string& path, int pc, const std::string& text);
    uint32_t nop(const std::string& path, int pc);
    std::string asm_text(const std::string& path, int pc) const;
    Bytes serialize() const { return chunk.serialize(); }
    bool has_func(const std::string& path) const { return funcs.count(path) > 0; }
    std::string resolve_func(const std::string& name) const;
    const std::map<std::string, std::string>& comment_map() const { return comments_; }

    LuaChunk chunk;
    std::map<std::string, FuncInfo> funcs;
    std::vector<std::string> order;
    std::map<std::string, std::pair<std::string, int>> closure_sites;
    std::set<std::pair<std::string, int>> patched;
    std::map<std::pair<std::string, int>, size_t> index_of;

private:
    void load_db();
    void analyze();
    int sop(uint32_t ins) const;
    std::string guess_name(const Proto* f, int pc, int reg) const;
    std::string table_name(const Proto* f, int pc, int r, int depth = 0) const;
    std::string regname(const Proto* f, int pc, int r) const;
    std::string upname(const Proto* f, int i) const;
    std::string kstr(const Proto* f, int x) const;
    std::string kval(const Proto* f, int i) const;
    std::string reg(const Proto* f, int pc, int r) const;
    std::string rk(const Proto* f, int pc, int x) const;
    std::string up(const Proto* f, int i) const;
    std::string regs(const Proto* f, int pc, int a, int n) const;
    Line ins_line(const std::string& path, int pc, bool pseudo_first) const;

    fs::path db_path_;
    std::map<std::string, std::string> names_, comments_;
};

std::string lua_quote(const Bytes& b, size_t limit = 48);

}
}
