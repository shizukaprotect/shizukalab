#include "lua_view.hpp"

#include <algorithm>
#include <functional>

#include "hashutil.hpp"
#include "jsonx.hpp"
#include "strutil.hpp"

namespace shzx {
namespace lua {

static const char* C_ADDR = "8a90a0";
static const char* C_RAW = "5b6170";
static const char* C_MNEM = "ffb81c";
static const char* C_OPS = "eef0f4";
static const char* C_AUTO = "34d399";
static const char* C_USER = "7dd3fc";
static const char* C_LABEL = "7dd3fc";
static const char* C_FUNC = "f472b6";
static const char* C_BAD = "f87171";

namespace {
struct Dec {
    int A, B, C, Bx, sBx, Ax;
};
Dec decode(uint32_t ins) {
    int Bx = int((ins >> 14) & 0x3FFFF);
    return {int((ins >> 6) & 0xFF), int((ins >> 23) & 0x1FF), int((ins >> 14) & 0x1FF), Bx, Bx - MAXARG_sBx,
            int((ins >> 6) & 0x3FFFFFF)};
}
const char* arith_sym(int s) {
    switch (s) {
    case ADD: return "+"; case SUB: return "-"; case MUL: return "*"; case MOD: return "%"; case POW: return "^";
    case DIV: return "/"; case IDIV: return "//"; case BAND: return "&"; case BOR: return "|"; case BXOR: return "~";
    case SHL: return "<<"; case SHR: return ">>"; default: return nullptr;
    }
}
const char* unary_sym(int s) {
    switch (s) {
    case UNM: return "-"; case BNOT: return "~"; case NOT: return "not "; case LEN: return "#"; default: return nullptr;
    }
}
const char* cmp_sym(int s) {
    switch (s) {
    case EQ: return "=="; case LT: return "<"; case LE: return "<="; default: return nullptr;
    }
}
bool only_ab(int s) {
    return s == MOVE || s == LOADNIL || s == GETUPVAL || s == SETUPVAL || s == UNM || s == BNOT || s == NOT || s == LEN ||
           s == RETURN || s == VARARG;
}
bool ident(const std::string& s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
    for (char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    return true;
}
std::string bstr(const LStr& s) { return s ? utf8_replace_invalid(s->data(), s->size()) : std::string(); }
std::string loc(int pc) { return fmt("loc_%04d", pc); }
}

std::string lua_quote(const Bytes& b, size_t limit) {
    std::string s = replace_all(escape_bytes(b), "\"", "\\\"");
    return "\"" + (utf8_len(s) <= limit ? s : utf8_prefix(s, limit) + "\xE2\x80\xA6") + "\"";
}

Workspace::Workspace(const Bytes& data, const fs::path& db_path)
    : chunk(LuaChunk::parse(data)), db_path_(db_path) {
    load_db();
    analyze();
}

fs::path Workspace::db_path_for(const fs::path& project_dir, const fs::path& file) {
    std::string key = sha1_hex(to_bytes(path_str(absolute_path(file)))).substr(0, 16);
    return project_dir / "idb" / u8path(path_str(file.filename()) + "." + key + ".json");
}

void Workspace::load_db() {
    if (db_path_.empty() || !is_file(db_path_)) return;
    try {
        Json db = Json::parse(read_text(db_path_));
        for (auto& kv : db.get("names").members())
            if (kv.second.is_string()) names_[kv.first] = kv.second.as_string();
        for (auto& kv : db.get("comments").members())
            if (kv.second.is_string()) comments_[kv.first] = kv.second.as_string();
    } catch (...) {
    }
}

void Workspace::save_db() const {
    if (db_path_.empty()) return;
    fs::create_directories(db_path_.parent_path());
    Json db = Json::object();
    Json n = Json::object(), c = Json::object();
    for (auto& kv : names_) n[kv.first] = kv.second;
    for (auto& kv : comments_) c[kv.first] = kv.second;
    db["names"] = n;
    db["comments"] = c;
    write_text(db_path_, db.dump(1));
}

// Standard Lua 5.3 opcodes are used directly: the opcode is the low 6 bits, no remap.
int Workspace::sop(uint32_t ins) const { return int(ins & 0x3F); }

void Workspace::analyze() {
    funcs.clear();
    order.clear();
    std::function<void(const std::string&, Proto*, const std::string&, int)> walk = [&](const std::string& path, Proto* f,
                                                                                         const std::string& parent, int idx) {
        funcs[path] = FuncInfo{path, f, parent, idx, ""};
        order.push_back(path);
        for (size_t i = 0; i < f->protos.size(); i++) walk(path + "/" + std::to_string(i), f->protos[i].get(), path, int(i));
    };
    walk("main", chunk.main.get(), "", 0);
    closure_sites.clear();
    for (auto& path : order) {
        Proto* f = funcs[path].proto;
        for (size_t pc = 0; pc < f->code.size(); pc++) {
            if (sop(f->code[pc]) != CLOSURE) continue;
            Dec d = decode(f->code[pc]);
            std::string child = path + "/" + std::to_string(d.Bx);
            if (funcs.count(child)) {
                closure_sites[child] = {path, int(pc)};
                funcs[child].auto_name = guess_name(f, int(pc), d.A);
            }
        }
    }
    for (auto& path : order) {
        auto& fn = funcs[path];
        if (fn.auto_name.empty()) {
            if (path == "main") fn.auto_name = "main";
            else fn.auto_name = "sub_" + replace_all(replace_all(path, "main/", ""), "/", "_");
        }
    }
}

std::string Workspace::guess_name(const Proto* f, int pc, int reg_) const {
    int n = int(f->code.size());
    for (int nxt = pc + 1; nxt < std::min(pc + 4, n); nxt++) {
        int s = sop(f->code[size_t(nxt)]);
        Dec d = decode(f->code[size_t(nxt)]);
        if (s == SETTABUP && d.C == reg_ && upname(f, d.A) == "_ENV") {
            std::string k = kstr(f, d.B);
            if (!k.empty()) return k;
        }
        if (s == SETTABLE && d.C == reg_) {
            std::string k = kstr(f, d.B);
            if (!k.empty()) return table_name(f, nxt, d.A) + "." + k;
        }
    }
    return regname(f, pc + 1, reg_);
}

std::string Workspace::table_name(const Proto* f, int pc, int r, int depth) const {
    std::string n = regname(f, pc, r);
    if (!n.empty()) return n;
    for (int back = pc - 1; back > std::max(-1, pc - 6); back--) {
        int s = sop(f->code[size_t(back)]);
        Dec d = decode(f->code[size_t(back)]);
        if (d.A != r) continue;
        if (s == GETTABUP && upname(f, d.B) == "_ENV") {
            std::string k = kstr(f, d.C);
            if (!k.empty()) return k;
        }
        if (s == GETTABLE && depth < 32) {
            std::string k = kstr(f, d.C);
            if (!k.empty()) return table_name(f, back, d.B, depth + 1) + "." + k;
        }
        break;
    }
    return fmt("R%d", r);
}

std::string Workspace::name(const std::string& path) const {
    auto it = names_.find(path);
    if (it != names_.end() && !it->second.empty()) return it->second;
    auto f = funcs.find(path);
    return f != funcs.end() ? f->second.auto_name : path;
}

std::string Workspace::regname(const Proto* f, int pc, int r) const {
    int k = 0;
    for (auto& lv : f->locvars) {
        if (lv.startpc <= pc && pc < lv.endpc) {
            if (k == r) {
                if (lv.name && !lv.name->empty()) {
                    std::string n = bstr(lv.name);
                    if (!starts_with(n, "(")) return n;
                }
                return "";
            }
            k++;
        }
    }
    return "";
}

std::string Workspace::upname(const Proto* f, int i) const {
    if (i >= 0 && size_t(i) < f->upnames.size() && f->upnames[size_t(i)] && !f->upnames[size_t(i)]->empty())
        return bstr(f->upnames[size_t(i)]);
    return "";
}

std::string Workspace::kstr(const Proto* f, int x) const {
    if (!(x & BITRK)) return "";
    size_t i = size_t(x & 0xFF);
    if (i < f->consts.size() && (f->consts[i].type == T_STR || f->consts[i].type == T_LSTR)) {
        std::string s = utf8_replace_invalid(f->consts[i].str.data(), f->consts[i].str.size());
        return ident(s) ? s : "";
    }
    return "";
}

std::string Workspace::kval(const Proto* f, int i) const {
    if (i < 0 || size_t(i) >= f->consts.size()) return fmt("K%d?", i);
    const Const& c = f->consts[size_t(i)];
    if (c.type == T_STR || c.type == T_LSTR) return lua_quote(c.str);
    return format_const(c);
}

std::string Workspace::reg(const Proto* f, int pc, int r) const {
    std::string n = regname(f, pc, r);
    return n.empty() ? fmt("R%d", r) : n;
}

std::string Workspace::rk(const Proto* f, int pc, int x) const { return (x & BITRK) ? kval(f, x & 0xFF) : reg(f, pc, x); }

std::string Workspace::up(const Proto* f, int i) const {
    std::string n = upname(f, i);
    return n.empty() ? fmt("U%d", i) : n;
}

std::string Workspace::regs(const Proto* f, int pc, int a, int n) const {
    if (n <= 0) return "";
    std::vector<std::string> v;
    for (int r = a; r < a + n; r++) v.push_back(reg(f, pc, r));
    return join(v, ", ");
}

std::string Workspace::operands(const std::string& path, int pc) const {
    const Proto* f = funcs.at(path).proto;
    uint32_t ins = f->code[size_t(pc)];
    int s = sop(ins);
    Dec d = decode(ins);
    if (s >= NUM_OPCODES) return fmt("%d, %d, %d", d.A, d.B, d.C);
    Fmt fm = std_format(s);
    if (s == LOADK) return reg(f, pc, d.A) + ", " + kval(f, d.Bx);
    if (s == CLOSURE) {
        std::string child = path + "/" + std::to_string(d.Bx);
        return reg(f, pc, d.A) + ", " + (funcs.count(child) ? name(child) : "?" + std::to_string(d.Bx));
    }
    if (fm == iAsBx) return (s != JMP ? reg(f, pc, d.A) + ", " : std::string()) + loc(pc + 1 + d.sBx);
    if (fm == iABx) return reg(f, pc, d.A) + ", " + std::to_string(d.Bx);
    if (fm == iAx) return std::to_string(d.Ax);
    if (s == GETTABUP) return reg(f, pc, d.A) + ", " + up(f, d.B) + ", " + rk(f, pc, d.C);
    if (s == SETTABUP) return up(f, d.A) + ", " + rk(f, pc, d.B) + ", " + rk(f, pc, d.C);
    if (s == GETUPVAL || s == SETUPVAL) return reg(f, pc, d.A) + ", " + up(f, d.B);
    if (only_ab(s)) {
        std::string second = (s == MOVE || unary_sym(s)) ? reg(f, pc, d.B) : std::to_string(d.B);
        return reg(f, pc, d.A) + ", " + second;
    }
    if (s == TEST || s == TFORCALL) return reg(f, pc, d.A) + ", " + std::to_string(d.C);
    std::vector<std::string> parts;
    parts.push_back(cmp_sym(s) ? std::to_string(d.A) : reg(f, pc, d.A));
    if (is_rk_b(s)) parts.push_back(rk(f, pc, d.B));
    else if (s == MOVE || s == GETTABLE || s == SELF || s == TESTSET || s == CONCAT || unary_sym(s)) parts.push_back(reg(f, pc, d.B));
    else parts.push_back(std::to_string(d.B));
    if (is_rk_c(s)) parts.push_back(rk(f, pc, d.C));
    else if (s == CONCAT) parts.push_back(reg(f, pc, d.C));
    else parts.push_back(std::to_string(d.C));
    return join(parts, ", ");
}

std::string Workspace::pseudo(const std::string& path, int pc) const {
    const Proto* f = funcs.at(path).proto;
    uint32_t ins = f->code[size_t(pc)];
    int s = sop(ins);
    Dec d = decode(ins);
    auto R = [&](int r) { return reg(f, pc, r); };
    auto RK = [&](int x) { return rk(f, pc, x); };
    auto index = [&](const std::string& obj, int key) {
        std::string k = kstr(f, key);
        return k.empty() ? obj + "[" + RK(key) + "]" : obj + "." + k;
    };
    switch (s) {
    case MOVE: return R(d.A) + " = " + R(d.B);
    case LOADK: return R(d.A) + " = " + kval(f, d.Bx);
    case LOADBOOL: return R(d.A) + " = " + (d.B ? "true" : "false") + (d.C ? "; skip next" : "");
    case LOADNIL: return regs(f, pc, d.A, d.B + 1) + " = nil";
    case GETUPVAL: return R(d.A) + " = " + up(f, d.B);
    case GETTABUP: {
        std::string u = up(f, d.B), k = kstr(f, d.C);
        return u == "_ENV" && !k.empty() ? R(d.A) + " = " + k : R(d.A) + " = " + index(u, d.C);
    }
    case GETTABLE: return R(d.A) + " = " + index(R(d.B), d.C);
    case SETTABUP: {
        std::string u = up(f, d.A), k = kstr(f, d.B);
        return u == "_ENV" && !k.empty() ? k + " = " + RK(d.C) : index(u, d.B) + " = " + RK(d.C);
    }
    case SETUPVAL: return up(f, d.B) + " = " + R(d.A);
    case SETTABLE: return index(R(d.A), d.B) + " = " + RK(d.C);
    case NEWTABLE: return R(d.A) + " = {}";
    case SELF: return R(d.A + 1) + " = " + R(d.B) + "; " + R(d.A) + " = " + index(R(d.B), d.C);
    default: break;
    }
    if (arith_sym(s)) return R(d.A) + " = " + RK(d.B) + " " + arith_sym(s) + " " + RK(d.C);
    if (unary_sym(s)) return R(d.A) + " = " + unary_sym(s) + R(d.B);
    switch (s) {
    case CONCAT: {
        std::vector<std::string> v;
        for (int r = d.B; r <= d.C; r++) v.push_back(R(r));
        return R(d.A) + " = " + join(v, " .. ");
    }
    case JMP: return "goto " + loc(pc + 1 + d.sBx) + (d.A ? fmt(" (close upvalues >= R%d)", d.A - 1) : "");
    case EQ: case LT: case LE:
        return std::string("if ") + (d.A ? "not " : "") + "(" + RK(d.B) + " " + cmp_sym(s) + " " + RK(d.C) + ") then skip next";
    case TEST: return std::string("if ") + (d.C ? "not " : "") + R(d.A) + " then skip next";
    case TESTSET: return std::string("if ") + (d.C ? "" : "not ") + R(d.B) + " then " + R(d.A) + " = " + R(d.B) + " else skip next";
    case CALL: case TAILCALL: {
        std::string args = d.B ? regs(f, pc, d.A + 1, d.B - 1) : R(d.A + 1) + "..top";
        std::string call = R(d.A) + "(" + args + ")";
        if (s == TAILCALL) return "return " + call;
        if (d.C == 0) return R(d.A) + "..top = " + call;
        return d.C > 1 ? regs(f, pc, d.A, d.C - 1) + " = " + call : call;
    }
    case RETURN:
        if (d.B == 1) return "return";
        return "return " + (d.B ? regs(f, pc, d.A, d.B - 1) : R(d.A) + "..top");
    case FORLOOP:
        return R(d.A) + " += " + R(d.A + 2) + "; if loop continues then " + R(d.A + 3) + " = " + R(d.A) + "; goto " + loc(pc + 1 + d.sBx);
    case FORPREP: return R(d.A) + " -= " + R(d.A + 2) + "; goto " + loc(pc + 1 + d.sBx);
    case TFORCALL: return regs(f, pc, d.A + 3, d.C) + " = " + R(d.A) + "(" + R(d.A + 1) + ", " + R(d.A + 2) + ")";
    case TFORLOOP: return "if " + R(d.A + 1) + " ~= nil then " + R(d.A) + " = " + R(d.A + 1) + "; goto " + loc(pc + 1 + d.sBx);
    case SETLIST: {
        std::string n = d.B ? std::to_string(d.B) : "top";
        return R(d.A) + fmt("[%d..] = ", (d.C - 1) * 50 + 1) + n + " values from " + R(d.A + 1);
    }
    case CLOSURE: {
        std::string child = path + "/" + std::to_string(d.Bx);
        return R(d.A) + " = function " + (funcs.count(child) ? name(child) : std::to_string(d.Bx));
    }
    case VARARG: return (d.B ? regs(f, pc, d.A, d.B - 1) : R(d.A) + "..top") + " = ...";
    case LOADKX: return R(d.A) + " = K[next EXTRAARG]";
    case EXTRAARG: return "arg " + std::to_string(d.Ax);
    default: return "";
    }
}

std::vector<Target> Workspace::targets(const std::string& path, int pc) const {
    const Proto* f = funcs.at(path).proto;
    uint32_t ins = f->code[size_t(pc)];
    int s = sop(ins);
    Dec d = decode(ins);
    int t = pc + 1 + d.sBx;
    if (is_jump(s) && t >= 0 && size_t(t) < f->code.size()) return {{path, t}};
    std::string child = path + "/" + std::to_string(d.Bx);
    if (s == CLOSURE && funcs.count(child)) return {{child, -1}};
    return {};
}

std::string Workspace::mnemonic(uint32_t ins) const {
    int s = int(ins & 0x3F);
    return s < NUM_OPCODES ? OPNAMES[s] : "?OP" + std::to_string(s);
}

std::map<int, std::vector<int>> Workspace::labels(const std::string& path) const {
    const Proto* f = funcs.at(path).proto;
    std::map<int, std::vector<int>> refs;
    for (size_t pc = 0; pc < f->code.size(); pc++)
        for (auto& t : targets(path, int(pc)))
            if (t.path == path && t.pc >= 0) refs[t.pc].push_back(int(pc));
    return refs;
}

std::vector<Line> Workspace::listing(bool pseudo_first) {
    std::vector<Line> lines;
    index_of.clear();
    for (auto& path : order) {
        const Proto* f = funcs.at(path).proto;
        auto lab = labels(path);
        std::string src = bstr(f->source);
        lines.push_back(Line{"blank", path, -1, "", {}, {}});
        index_of[{path, -1}] = lines.size();
        std::string head = "; ================ " + name(path) + "  (" + path + ") ================";
        lines.push_back(Line{"func", path, -1, head, {{C_FUNC, head}}, {}});
        std::vector<std::string> ups;
        for (size_t i = 0; i < f->upvals.size(); i++) ups.push_back(up(f, int(i)));
        std::string info = fmt("; %zu instructions, %d param%s, %d registers, upvalues: %s, lines %d-%d %s", f->code.size(), f->numparams,
                               f->is_vararg ? " + ..." : "", f->maxstack, ups.empty() ? "-" : join(ups, ", ").c_str(),
                               f->linedefined, f->lastlinedefined, src.c_str());
        lines.push_back(Line{"info", path, -1, info, {{C_AUTO, info}}, {}});
        auto cs = closure_sites.find(path);
        if (cs != closure_sites.end()) {
            std::string x = fmt("; xref: %s+%04d", name(cs->second.first).c_str(), cs->second.second);
            lines.push_back(Line{"info", path, -1, x, {{C_AUTO, x}}, {{cs->second.first, cs->second.second}}});
        }
        auto cm = comments_.find(path);
        if (cm != comments_.end()) {
            std::string c = "; " + cm->second;
            lines.push_back(Line{"info", path, -1, c, {{C_USER, c}}, {}});
        }
        for (size_t pc = 0; pc < f->code.size(); pc++) {
            auto lb = lab.find(int(pc));
            if (lb != lab.end()) {
                std::vector<std::string> rs;
                for (size_t i = 0; i < lb->second.size() && i < 6; i++) rs.push_back(fmt("%04d", lb->second[i]));
                std::string t = fmt("loc_%04zu:", pc) + std::string(28, ' ') + "; xref: " + join(rs, ", ") +
                                (lb->second.size() > 6 ? " \xE2\x80\xA6" : "");
                std::vector<Target> tg;
                for (int r : lb->second) tg.push_back({path, r});
                lines.push_back(Line{"label", path, int(pc), t, {{C_LABEL, t}}, tg});
            }
            index_of[{path, int(pc)}] = lines.size();
            lines.push_back(ins_line(path, int(pc), pseudo_first));
        }
    }
    return lines;
}

Line Workspace::ins_line(const std::string& path, int pc, bool pseudo_first) const {
    const Proto* f = funcs.at(path).proto;
    uint32_t ins = f->code[size_t(pc)];
    std::string mn = mnemonic(ins);
    std::string auto_ = pseudo(path, pc);
    auto cm = comments_.find(path + ":" + std::to_string(pc));
    std::string user = cm != comments_.end() ? cm->second : "";
    std::string mark = patched.count({path, pc}) ? "*" : " ";
    bool bad = mn[0] == '?';
    Line l;
    l.kind = "ins";
    l.path = path;
    l.pc = pc;
    l.targets = targets(path, pc);
    std::string addr = mark + fmt("%04d", pc);
    if (pseudo_first) {
        std::string body = auto_.empty() ? mn : auto_;
        l.plain = addr + "  " + body + (user.empty() ? "" : "  ; " + user);
        l.segs = {{mark == "*" ? C_BAD : C_ADDR, addr}, {"", "  "}, {bad ? C_BAD : C_OPS, body}};
        if (!user.empty()) l.segs.push_back({C_USER, " ; " + user});
        return l;
    }
    std::string ops = operands(path, pc);
    l.plain = addr + fmt("  %02d ", ins & 0x3F) + pad_right(mn, 9) + " " + pad_right(ops, 30) + " ; " + auto_ +
              (user.empty() ? "" : "  ; " + user);
    l.segs = {{mark == "*" ? C_BAD : C_ADDR, addr}, {"", "  "}, {C_RAW, fmt("%02d", ins & 0x3F)}, {"", " "},
              {bad ? C_BAD : C_MNEM, pad_right(mn, 9)}, {"", " "}, {C_OPS, pad_right(ops, 30)}, {"", " "}, {C_AUTO, "; " + auto_}};
    if (!user.empty()) l.segs.push_back({C_USER, " ; " + user});
    return l;
}

std::vector<std::tuple<std::string, std::string, size_t, size_t, int>> Workspace::functions() const {
    std::vector<std::tuple<std::string, std::string, size_t, size_t, int>> out;
    for (auto& path : order) {
        const Proto* f = funcs.at(path).proto;
        out.emplace_back(path, name(path), f->code.size(), f->consts.size(), closure_sites.count(path) ? 1 : 0);
    }
    return out;
}

std::vector<Target> Workspace::const_refs(const std::string& path, size_t idx) const {
    const Proto* f = funcs.at(path).proto;
    std::vector<Target> refs;
    // RK operands only reach K0..K255; larger constants are used only via LOADK.
    int kx = idx < size_t(BITRK) ? int(idx) | BITRK : -1;
    for (size_t pc = 0; pc < f->code.size(); pc++) {
        int s = sop(f->code[pc]);
        Dec d = decode(f->code[pc]);
        if (s == LOADK && size_t(d.Bx) == idx) refs.push_back({path, int(pc)});
        else if ((is_rk_b(s) && d.B == kx) || (is_rk_c(s) && d.C == kx)) refs.push_back({path, int(pc)});
    }
    return refs;
}

std::vector<StringInfo> Workspace::strings() const {
    std::map<Bytes, std::vector<std::pair<std::string, size_t>>> seen;
    for (auto& path : order) {
        const Proto* f = funcs.at(path).proto;
        for (size_t i = 0; i < f->consts.size(); i++)
            if (f->consts[i].type == T_STR || f->consts[i].type == T_LSTR) seen[f->consts[i].str].emplace_back(path, i);
    }
    std::vector<StringInfo> out;
    for (auto& kv : seen) {
        StringInfo si;
        si.text = escape_bytes(kv.first);
        si.owners = kv.second;
        for (auto& o : kv.second)
            for (auto& r : const_refs(o.first, o.second)) si.refs.push_back(r);
        out.push_back(std::move(si));
    }
    return out;
}

std::vector<Target> Workspace::xrefs(const std::string& path, int pc) const {
    if (pc < 0) {
        auto it = closure_sites.find(path);
        if (it == closure_sites.end()) return {};
        return {{it->second.first, it->second.second}};
    }
    std::vector<Target> out;
    auto lab = labels(path);
    auto it = lab.find(pc);
    if (it != lab.end())
        for (int r : it->second) out.push_back({path, r});
    return out;
}

void Workspace::set_comment(const std::string& path, int pc, const std::string& text) {
    std::string key = pc < 0 ? path : path + ":" + std::to_string(pc);
    std::string t = trim(text);
    if (!t.empty()) comments_[key] = t;
    else comments_.erase(key);
    save_db();
}

void Workspace::rename(const std::string& path, const std::string& name_in) {
    std::string n = trim(name_in);
    for (unsigned char c : n)
        if (!(std::isalnum(c) || c == '_' || c == '.' || c == ':' || c >= 0x80))
            throw std::invalid_argument("a name may only contain letters, digits, _ . :");
    if (!n.empty()) names_[path] = n;
    else names_.erase(path);
    save_db();
}

uint32_t Workspace::assemble(const std::string& path, int pc, const std::string& text) const {
    const Proto* f = funcs.at(path).proto;
    std::vector<std::string> toks = split_ws(trim(text));
    if (toks.empty()) throw AsmError("empty instruction");
    std::string name = upper_ascii(toks[0]);
    while (!name.empty() && name[0] == '?') name = name.substr(1);
    int s = op_by_name(name);
    if (s < 0) throw AsmError("unknown instruction: " + toks[0]);
    Fmt fm = std_format(s);
    auto num = [&](const std::string& tok, bool rkflag) -> long long {
        std::string t = upper_ascii(tok);
        if (starts_with(t, "LOC_")) {
            long long v;
            std::string digits = t.substr(4);
            bool okd = !digits.empty();
            for (char c : digits) okd = okd && std::isdigit(static_cast<unsigned char>(c));
            if (!okd || digits.size() > 9 || !parse_int_auto(std::to_string(std::stoll(digits)), v)) throw AsmError("unrecognized value: " + tok);
            return v - (pc + 1);
        }
        if ((t[0] == 'R' || t[0] == 'U') && t.size() > 1) {
            std::string rest = t.substr(1);
            std::string digits = rest;
            while (!digits.empty() && digits[0] == '-') digits = digits.substr(1);
            bool okd = !digits.empty();
            for (char c : digits) okd = okd && std::isdigit(static_cast<unsigned char>(c));
            if (okd && digits.size() <= 9) return std::stoll(rest);
        }
        if (t[0] == 'K' && t.size() > 1) {
            std::string digits = t.substr(1);
            bool okd = true;
            for (char c : digits) okd = okd && std::isdigit(static_cast<unsigned char>(c));
            if (okd && !digits.empty()) {
                // Bound the digit count: std::stoll throws std::out_of_range past 64 bits, and a K
                // index is at most K255 anyway, so an overlong number is simply out of range.
                if (digits.size() > 9) throw AsmError("constant index out of range (K0..K255)");
                long long k = std::stoll(digits);
                if (!rkflag) return k;
                if (k >= BITRK) throw AsmError(fmt("K%lld: this operand can be at most K255 (use LOADK for large constants)", k));
                return k | BITRK;
            }
        }
        long long v;
        if (!parse_int_auto(t, v)) throw AsmError("unrecognized value: " + tok);
        return v;
    };
    std::vector<std::string> args(toks.begin() + 1, toks.end());
    uint32_t raw;
    if (fm == iABC) {
        if (args.size() != 3) throw AsmError(name + " takes 3 operands: A B C");
        long long A = num(args[0], false), B = num(args[1], is_rk_b(s)), C = num(args[2], is_rk_c(s));
        if (!(A >= 0 && A < 256 && B >= 0 && B < 512 && C >= 0 && C < 512)) throw AsmError("out of range (A<256, B/C<512)");
        // A non-K value in an RK operand must be < 256, otherwise it would silently become a constant.
        if (is_rk_b(s) && upper_ascii(args[1])[0] != 'K' && B >= BITRK) throw AsmError("as a register, B can be at most 255");
        if (is_rk_c(s) && upper_ascii(args[2])[0] != 'K' && C >= BITRK) throw AsmError("as a register, C can be at most 255");
        for (auto [x, isrk] : {std::make_pair(B, is_rk_b(s)), std::make_pair(C, is_rk_c(s))})
            if (isrk && (x & BITRK) && size_t(x & 0xFF) >= f->consts.size())
                throw AsmError(fmt("no K%lld (the function has %zu constants)", x & 0xFF, f->consts.size()));
        raw = encode_inst(s, int(A), int(B), int(C), 0, 0, 0, fm);
    } else if (fm == iABx) {
        if (args.size() != 2) throw AsmError(name + " takes 2 operands: A Bx");
        long long A = num(args[0], false), Bx = num(args[1], false);
        if (!(A >= 0 && A < 256 && Bx >= 0 && Bx < (1 << 18))) throw AsmError("out of range (A<256, Bx<262144)");
        if (s == LOADK && size_t(Bx) >= f->consts.size()) throw AsmError(fmt("no K%lld (the function has %zu constants)", Bx, f->consts.size()));
        if (s == CLOSURE && size_t(Bx) >= f->protos.size()) throw AsmError(fmt("no sub-function %lld", Bx));
        raw = encode_inst(s, int(A), 0, 0, int(Bx), 0, 0, fm);
    } else if (fm == iAsBx) {
        if (s == JMP && args.size() == 1) args.insert(args.begin(), "0");
        if (args.size() != 2) throw AsmError(name + " takes 2 operands: A target");
        long long A = num(args[0], false), sBx = num(args[1], false);
        if (!(A >= 0 && A < 256)) throw AsmError("out of range (A<256)");
        if (sBx < -MAXARG_sBx || sBx > MAXARG_sBx)
            throw AsmError(fmt("jump too far (%lld; at most \xC2\xB1%d instructions)", sBx, MAXARG_sBx));
        long long t = pc + 1 + sBx;
        if (!(t >= 0 && size_t(t) < f->code.size())) throw AsmError("jump target is outside the function");
        raw = encode_inst(s, int(A), 0, 0, 0, int(sBx), 0, fm);
    } else {
        if (args.size() != 1) throw AsmError(name + " takes 1 operand");
        long long Ax = num(args[0], false);
        if (!(Ax >= 0 && Ax < (1 << 26))) throw AsmError("out of range (Ax<67108864)");
        raw = encode_inst(s, 0, 0, 0, 0, 0, int(Ax), fm);
    }
    return raw;  // standard Lua 5.3: the opcode is already encoded directly
}

uint32_t Workspace::patch(const std::string& path, int pc, const std::string& text) {
    uint32_t raw = assemble(path, pc, text);
    funcs.at(path).proto->code[size_t(pc)] = raw;
    patched.insert({path, pc});
    return raw;
}

uint32_t Workspace::nop(const std::string& path, int pc) { return patch(path, pc, "JMP 0 0"); }

std::string Workspace::asm_text(const std::string& path, int pc) const {
    const Proto* f = funcs.at(path).proto;
    uint32_t ins = f->code[size_t(pc)];
    int s = sop(ins);
    Dec d = decode(ins);
    if (s >= NUM_OPCODES) return fmt("? %d %d %d", d.A, d.B, d.C);
    std::string name = OPNAMES[s];
    Fmt fm = std_format(s);
    auto rkt = [](int x, bool on) { return on && (x & BITRK) ? fmt("K%d", x & 0xFF) : std::to_string(x); };
    if (fm == iABC) return name + " " + std::to_string(d.A) + " " + rkt(d.B, is_rk_b(s)) + " " + rkt(d.C, is_rk_c(s));
    if (fm == iABx) return name + fmt(" %d %d", d.A, d.Bx);
    if (fm == iAsBx) return name + fmt(" %d ", d.A) + loc(pc + 1 + d.sBx);
    return name + " " + std::to_string(d.Ax);
}

std::string Workspace::resolve_func(const std::string& nm) const {
    if (funcs.count(nm)) return nm;
    std::string low = unicode_lower(nm);
    for (auto& p : order)
        if (unicode_lower(name(p)) == low) return p;
    throw UserError("function not found: " + nm + " (e.g. main, main/0, Config.apply)");
}

}
}
