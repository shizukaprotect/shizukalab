#include "lua_decompile.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <climits>
#include <cstring>
#include <cstdio>
#include <cstdlib>

#include "strutil.hpp"

namespace shzx {
namespace lua {

namespace {

struct Fail {
    std::string why;
};

[[noreturn]] void fail(const std::string& why) { throw Fail{why}; }

struct Ins {
    int op, A, B, C, Bx, sBx, Ax;
};

enum class EK { Nil, True, False, Int, Flt, Str, Vararg, Name, Global, Index, Call, Func, Table, Bin, Un, And, Or, Not, SelfObj };

struct Expr;
using EP = std::shared_ptr<Expr>;

struct Field {
    EP key;
    EP val;
    long seq;
};

struct Expr {
    EK k;
    std::string s;
    int64_t i = 0;
    double d = 0;
    Bytes str;
    EP a, b;
    std::vector<EP> args;
    std::string method;
    bool single = false;
    bool open = false;
    bool is_method = false;
    std::vector<Field> fields;
    std::string text;
    bool local = false;
    bool selfref = false;
};

EP mk(EK k) {
    auto e = std::make_shared<Expr>();
    e->k = k;
    return e;
}
EP name_e(const std::string& n, bool local) {
    EP e = mk(EK::Name);
    e->s = n;
    e->local = local;
    return e;
}
EP bin(const std::string& op, EP a, EP b) {
    EP e = mk(EK::Bin);
    e->s = op;
    e->a = std::move(a);
    e->b = std::move(b);
    return e;
}
EP un(const std::string& op, EP a) {
    EP e = mk(EK::Un);
    e->s = op;
    e->a = std::move(a);
    return e;
}
EP and_e(EP a, EP b) {
    EP e = mk(EK::And);
    e->a = std::move(a);
    e->b = std::move(b);
    return e;
}
EP or_e(EP a, EP b) {
    EP e = mk(EK::Or);
    e->a = std::move(a);
    e->b = std::move(b);
    return e;
}
EP not_e(EP a) {
    if (a->k == EK::Bin && a->s == "==") return bin("~=", a->a, a->b);
    if (a->k == EK::Bin && a->s == "~=") return bin("==", a->a, a->b);
    if (a->k == EK::True) return mk(EK::False);
    if (a->k == EK::False) return mk(EK::True);
    EP e = mk(EK::Not);
    e->a = std::move(a);
    return e;
}

bool is_bool(const EP& e) {
    if (e->k == EK::True || e->k == EK::False || e->k == EK::Not) return true;
    if (e->k == EK::Bin) {
        const std::string& o = e->s;
        return o == "==" || o == "~=" || o == "<" || o == "<=" || o == ">" || o == ">=";
    }
    if (e->k == EK::And || e->k == EK::Or) return is_bool(e->a) && is_bool(e->b);
    return false;
}

bool is_pure(const EP& e, const std::set<std::string>& written) {
    switch (e->k) {
    case EK::Nil: case EK::True: case EK::False: case EK::Int: case EK::Flt: case EK::Str: case EK::Func:
        return true;
    case EK::Name:
        return e->local && !written.count(e->s);
    default:
        return false;
    }
}

const char* KEYWORDS[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in",
                          "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};

bool is_ident(const std::string& s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
    for (char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    for (auto k : KEYWORDS)
        if (s == k) return false;
    return true;
}

std::string quote(const Bytes& b) {
    std::string out = "\"";
    size_t i = 0;
    while (i < b.size()) {
        uint8_t c = b[i];
        if (c == '"') { out += "\\\""; i++; continue; }
        if (c == '\\') { out += "\\\\"; i++; continue; }
        if (c == '\n') { out += "\\n"; i++; continue; }
        if (c == '\r') { out += "\\r"; i++; continue; }
        if (c == '\t') { out += "\\t"; i++; continue; }
        if (c < 0x20 || c == 0x7F) { out += fmt("\\%03d", c); i++; continue; }
        if (c < 0x80) { out += char(c); i++; continue; }
        size_t len = (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
        bool ok = len && i + len <= b.size();
        for (size_t k = 1; ok && k < len; k++) ok = (b[i + k] & 0xC0) == 0x80;
        if (ok) {
            out.append(reinterpret_cast<const char*>(&b[i]), len);
            i += len;
        } else {
            out += fmt("\\%03d", c);
            i++;
        }
    }
    return out + "\"";
}

struct Prio {
    int l, r;
};

Prio bin_prio(const std::string& op) {
    if (op == "or") return {1, 1};
    if (op == "and") return {2, 2};
    if (op == "<" || op == ">" || op == "<=" || op == ">=" || op == "~=" || op == "==") return {3, 3};
    if (op == "|") return {4, 4};
    if (op == "~") return {5, 5};
    if (op == "&") return {6, 6};
    if (op == "<<" || op == ">>") return {7, 7};
    if (op == "..") return {9, 8};
    if (op == "+" || op == "-") return {10, 10};
    if (op == "*" || op == "/" || op == "//" || op == "%") return {11, 11};
    if (op == "^") return {14, 13};
    return {0, 0};
}

const int UNARY_PRIO = 12;
const int ATOM = 100;

std::string render(const EP& e, int indent);

int prec_of(const EP& e) {
    switch (e->k) {
    case EK::Bin: return bin_prio(e->s).l;
    case EK::And: return 2;
    case EK::Or: return 1;
    case EK::Not: case EK::Un: return UNARY_PRIO;
    case EK::Int:
        if (e->i == std::numeric_limits<int64_t>::min()) return 10;
        return e->i < 0 ? UNARY_PRIO : ATOM;
    case EK::Flt:
        if (std::isnan(e->d) || std::isinf(e->d)) return 11;
        return (std::signbit(e->d)) ? UNARY_PRIO : ATOM;
    default: return ATOM;
    }
}

bool is_prefix(const EP& e) {
    return e->k == EK::Name || e->k == EK::Global || e->k == EK::Index || e->k == EK::Call;
}

std::string pad(int indent) { return std::string(size_t(indent) * 2, ' '); }

std::string render_list(const std::vector<EP>& list, int indent, bool last_multi) {
    std::string out;
    for (size_t i = 0; i < list.size(); i++) {
        if (i) out += ", ";
        const EP& e = list[i];
        std::string s = render(e, indent);
        bool last = i + 1 == list.size();
        if (last && last_multi && (e->k == EK::Call || e->k == EK::Vararg) && e->single) s = "(" + s + ")";
        out += s;
    }
    return out;
}

std::string prefix(const EP& e, int indent) {
    std::string s = render(e, indent);
    return is_prefix(e) ? s : "(" + s + ")";
}

std::string render(const EP& e, int indent) {
    switch (e->k) {
    case EK::Nil: return "nil";
    case EK::True: return "true";
    case EK::False: return "false";
    case EK::Int:
        if (e->i == std::numeric_limits<int64_t>::min()) return "-9223372036854775807 - 1";
        return std::to_string(e->i);
    case EK::Flt:
        if (std::isnan(e->d)) return "0/0";
        if (std::isinf(e->d)) return e->d > 0 ? "1/0" : "-1/0";
        return repr_double(e->d);
    case EK::Str: return quote(e->str);
    case EK::Vararg: return "...";
    case EK::Name: case EK::Global: return e->s;
    case EK::SelfObj: return render(e->a, indent);
    case EK::Index: {
        std::string obj = prefix(e->a, indent);
        if (e->b->k == EK::Str && is_ident(to_string(e->b->str))) return obj + "." + to_string(e->b->str);
        return obj + "[" + render(e->b, indent) + "]";
    }
    case EK::Call: {
        std::string args = render_list(e->args, indent, true);
        if (!e->method.empty()) return prefix(e->a, indent) + ":" + e->method + "(" + args + ")";
        return prefix(e->a, indent) + "(" + args + ")";
    }
    case EK::Func: {
        std::string out;
        std::vector<std::string> lines = split(e->text, '\n');
        for (size_t i = 0; i < lines.size(); i++) {
            if (i) out += "\n" + (lines[i].empty() ? std::string() : pad(indent));
            out += lines[i];
        }
        return out;
    }
    case EK::Table: {
        if (e->fields.empty()) return "{}";
        std::vector<Field> fs = e->fields;
        std::stable_sort(fs.begin(), fs.end(), [](const Field& a, const Field& b) { return a.seq < b.seq; });
        std::string out = "{";
        for (size_t i = 0; i < fs.size(); i++) {
            if (i) out += ", ";
            const Field& f = fs[i];
            if (!f.key) {
                std::string v = render(f.val, indent);
                if (i + 1 == fs.size() && (f.val->k == EK::Call || f.val->k == EK::Vararg) && f.val->single) v = "(" + v + ")";
                out += v;
            } else if (f.key->k == EK::Str && is_ident(to_string(f.key->str))) {
                out += to_string(f.key->str) + " = " + render(f.val, indent);
            } else {
                out += "[" + render(f.key, indent) + "] = " + render(f.val, indent);
            }
        }
        return out + "}";
    }
    case EK::Bin: case EK::And: case EK::Or: {
        std::string op = e->k == EK::And ? "and" : e->k == EK::Or ? "or" : e->s;
        Prio p = bin_prio(op);
        bool right_assoc = p.r < p.l;
        int pl = prec_of(e->a), pr = prec_of(e->b);
        std::string l = render(e->a, indent), r = render(e->b, indent);
        if (pl < p.l || (pl == p.l && right_assoc)) l = "(" + l + ")";
        if (pr <= p.r) r = "(" + r + ")";
        return l + " " + op + " " + r;
    }
    case EK::Un: case EK::Not: {
        std::string op = e->k == EK::Not ? "not " : e->s;
        std::string s = render(e->a, indent);
        if (prec_of(e->a) < UNARY_PRIO) s = "(" + s + ")";
        else if (op == "-" && !s.empty() && s[0] == '-') s = " " + s;
        return op + s;
    }
    }
    return "?";
}

struct St;
using Block = std::vector<St>;

struct St {
    enum K { Text, If, While, Repeat, For, Do, Return } k = Text;
    std::string text;
    EP cond;
    Block body, els;
};

void render_block(const Block& b, int depth, std::vector<std::string>& out);

void push_text(const std::string& text, int depth, std::vector<std::string>& out) {
    std::vector<std::string> lines = split(text, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        std::string l = lines[i];
        if (i == 0 && !l.empty() && l[0] == '(') l = ";" + l;
        out.push_back(l.empty() ? std::string() : pad(depth) + l);
    }
}

void render_if(const St& s, int depth, std::vector<std::string>& out, bool elseif) {
    push_text((elseif ? "elseif " : "if ") + render(s.cond, depth) + " then", depth, out);
    render_block(s.body, depth + 1, out);
    if (s.els.size() == 1 && s.els[0].k == St::If) {
        render_if(s.els[0], depth, out, true);
        return;
    }
    if (!s.els.empty()) {
        push_text("else", depth, out);
        render_block(s.els, depth + 1, out);
    }
    push_text("end", depth, out);
}

void render_block(const Block& b, int depth, std::vector<std::string>& out) {
    for (size_t i = 0; i < b.size(); i++) {
        const St& s = b[i];
        bool last = i + 1 == b.size();
        switch (s.k) {
        case St::Text: push_text(s.text, depth, out); break;
        case St::Return:
            push_text(last ? s.text : "do " + s.text + " end", depth, out);
            break;
        case St::If: {
            std::vector<std::string> tmp;
            render_if(s, depth, tmp, false);
            out.insert(out.end(), tmp.begin(), tmp.end());
            break;
        }
        case St::While:
            push_text("while " + render(s.cond, depth) + " do", depth, out);
            render_block(s.body, depth + 1, out);
            push_text("end", depth, out);
            break;
        case St::Repeat:
            push_text("repeat", depth, out);
            render_block(s.body, depth + 1, out);
            push_text("until " + render(s.cond, depth), depth, out);
            break;
        case St::For:
            push_text(s.text, depth, out);
            render_block(s.body, depth + 1, out);
            push_text("end", depth, out);
            break;
        case St::Do:
            push_text("do", depth, out);
            render_block(s.body, depth + 1, out);
            push_text("end", depth, out);
            break;
        }
    }
}

bool starts_with(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// Lua compiles a goto only if its label is in the same block or one around it, and if the jump does
// not enter the scope of a local. Finding out here costs one function its structure; leaving it to
// the compiler would cost the whole chunk. scopes holds the blocks around b, each with whether an "until" ends it.
using Scopes = std::vector<std::pair<const Block*, bool>>;
void check_gotos(const Block& b, Scopes& scopes, bool until = false) {
    auto position = [](const Block& in, const std::string& label) {
        for (size_t i = 0; i < in.size(); i++)
            if (in[i].k == St::Text && in[i].text == label) return int(i);
        return -1;
    };
    scopes.push_back({&b, until});
    for (const St& s : b) {
        if (s.k == St::Text && starts_with(s.text, "goto ")) {
            const std::string label = "::" + s.text.substr(5) + "::";
            int at = -1;
            size_t level = scopes.size();
            while (level > 0 && at < 0) at = position(*scopes[--level].first, label);
            if (at < 0) fail("a goto cannot see its label");
            const Block& home = *scopes[level].first;
            // the statement of that block which is, or contains, the goto
            size_t from = 0;
            if (level + 1 == scopes.size()) {
                from = size_t(&s - home.data());
            } else {
                const Block* inner = scopes[level + 1].first;
                while (from < home.size() && &home[from].body != inner && &home[from].els != inner) from++;
            }
            bool enters = false;
            for (size_t i = from + 1; i < size_t(at); i++) enters = enters || (home[i].k == St::Text && starts_with(home[i].text, "local "));
            // a label at the very end of a block is outside the scope of its locals, except before "until"
            bool end = !scopes[level].second;
            for (size_t i = size_t(at) + 1; i < home.size(); i++) end = end && home[i].k == St::Text && starts_with(home[i].text, "::");
            if (enters && !end) fail("a goto would enter the scope of a local");
        }
        if (!s.body.empty()) check_gotos(s.body, scopes, s.k == St::Repeat);
        if (!s.els.empty()) check_gotos(s.els, scopes);
    }
    scopes.pop_back();
}

St text_st(const std::string& t) {
    St s;
    s.text = t;
    return s;
}

struct LV {
    std::string name;
    int reg = 0, start = 0, end = 0;
    bool internal = false;
    bool managed = false;
    bool declared = false;
};

struct Pend {
    EP e;
    long seq = 0;
    int group = -1;
    int nres = 1;
};

using PS = std::map<int, Pend>;

class Chunk;

class FD {
public:
    FD(Chunk& c, const Proto* f, std::vector<std::string> upn, bool is_main, int id);
    std::string decompile(bool& flat, bool& failed);

private:
    struct Ctx {
        int D = -1;
        int E = -1;
        int end = 0;
        std::map<int, EP> term;
        bool value = false;
        std::map<int, EP> memo;
        int q = -1;
        long first_seq = -1;
        long base = -1;  // seq_ when evaluation began
        std::map<int, long> kept;  // registers filled before a test and not read by it
        int start = -1;  // where evaluation begins, if a jump back to that place ends it
    };
    struct Node {
        int seg, test, target;
    };
    std::vector<Node> cluster(int pc, int q, int limit) const;
    bool value_region(int pc, int q, int limit, PS& st, int exclude, int& D, int& E, EP& v);

    std::string structured();
    std::string flat_mode();
    void check_jumps() const;
    std::string header(const std::vector<std::string>& params);
    void setup_locals();
    bool infer_locals();
    int nact(int pc) const;
    int local_at(int pc, int reg) const;
    std::string lname(int idx) const { return lv_[size_t(idx)].name; }
    bool name_visible(int pc, const std::string& n) const;
    EP konst(int idx);
    EP read(int pc, PS& st, int r);
    EP rk(int pc, PS& st, int x);
    EP upval(int i) { return name_e(upn_.at(size_t(i)), true); }
    std::string fresh();
    int expr_ins(int pc, PS& st, int D);
    void put(PS& st, int r, EP e, int pc, int D);
    EP func_expr(int pc, int bx);
    std::vector<EP> take_range(int pc, PS& st, int from, int to_open, bool& open_last);
    std::vector<EP> take_values(int pc, PS& st, int from, int count);
    void materialize(PS& st, Block& out, const std::set<std::string>& written);
    void emit(PS& st, Block& out, St s, const std::set<std::string>& written = {});
    Block block(int lo, int hi, PS st, bool skip_decl, bool decl_end = false, bool falls_out = false);
    bool declare(int pc, PS& st, Block& out, int hi, int& next_pc, bool nowrap = false);
    bool loop_at(int pc, int hi, PS& st, Block& out, int& next);
    int scan_segment(int pc, int limit) const;
    bool is_test(int pc) const;
    bool cond_at(int pc, int q, int hi, PS& st, Block& out, int& next);
    EP evalv(int p, Ctx& c, PS& st);
    EP combine(const EP& e, bool neg, bool value_mode, const EP& tv, const EP& next);
    void statement(int pc, PS& st, Block& out, int hi, int& next);
    int spread(int pc, PS& st, Block& out, int hi);
    std::string label(int pc) { need_labels_.insert(pc); return "L" + std::to_string(pc); }

    Chunk& c_;
    const Proto* f_;
    std::vector<std::string> upn_;
    bool main_;
    int id_;
    std::vector<Ins> code_;
    int n_ = 0;
    std::vector<LV> lv_;
    long seq_ = 0;
    std::vector<int> breaks_;
    std::set<int> want_labels_, need_labels_, emitted_labels_;
    std::map<int, std::vector<int>> back_jumps_;
    std::set<int> active_heads_;
    std::vector<std::pair<int, int>> heads_;
    std::set<int> nesting_;
    long work_ = 0;
    std::set<std::string> shared_;  // names a call may change: upvalues, and locals that a closure assigns to
    std::set<int> read_;            // locals the output mentions
    void find_shared();
    bool in_statement_ = false;
    long consumed_ = LONG_MAX;  // the oldest value with side effects that the current statement took
    // A value from before a test that the condition uses after it would be computed too late, or
    // not at all, in the source. Such values have to be left over when the condition is done.
    EP condition(int p, Ctx& c, PS& st) {
        EP e = evalv(p, c, st);
        for (auto& k : c.kept) {
            auto it = st.find(k.first);
            if (it == st.end() || it->second.seq != k.second) fail("a value is kept across a condition");
        }
        return e;
    }
};

class Chunk {
public:
    explicit Chunk(const LuaChunk& c) : chunk(c) {
        for (auto& [path, f] : c.functions()) {
            (void)path;
            for (auto& k : f->consts)
                if (k.type == T_STR || k.type == T_LSTR) used.insert(to_string(k.str));
            for (auto& l : f->locvars)
                if (l.name) used.insert(to_string(*l.name));
            for (auto& u : f->upnames)
                if (u) used.insert(to_string(*u));
        }
    }
    std::string fresh() {
        while (true) {
            std::string n = "__t" + std::to_string(++counter);
            if (!used.count(n)) {
                used.insert(n);
                return n;
            }
        }
    }
    const LuaChunk& chunk;
    std::set<std::string> used;
    int counter = 0;
    int next_id = 0;
    int functions = 0, structured = 0, flat = 0, failed = 0;
    std::vector<std::string> notes;
    std::set<const Proto*> force_flat;
    std::map<std::pair<const Proto*, std::string>, std::string> cache;
};

FD::FD(Chunk& c, const Proto* f, std::vector<std::string> upn, bool is_main, int id)
    : c_(c), f_(f), upn_(std::move(upn)), main_(is_main), id_(id) {
    n_ = int(f->code.size());
    for (uint32_t ins : f->code) {
        int op = int(ins & 0x3F);  // standard Lua 5.3: opcode is the low 6 bits
        int Bx = int((ins >> 14) & 0x3FFFF);
        code_.push_back({op, int((ins >> 6) & 0xFF), int((ins >> 23) & 0x1FF), int((ins >> 14) & 0x1FF), Bx, Bx - MAXARG_sBx,
                         int((ins >> 6) & 0x3FFFFFF)});
    }
    while (upn_.size() < f->upvals.size()) upn_.push_back("U" + std::to_string(id_) + "_" + std::to_string(upn_.size()));
}

bool FD::infer_locals() {
    const int N = n_;
    const int R = std::max<int>(f_->maxstack, f_->numparams) + 2;
    if (N == 0 || R > 260) return false;
    struct Eff {
        std::vector<int> rd, wr;
        bool test = false, maywr = false;
    };
    std::vector<Eff> eff(static_cast<size_t>(N));
    std::vector<std::vector<int>> succ(static_cast<size_t>(N));
    std::vector<std::vector<std::pair<int, int>>> caps(static_cast<size_t>(N));
    int top = -1;
    for (int pc = 0; pc < N; pc++) {
        const Ins& I = code_[size_t(pc)];
        Eff& e = eff[size_t(pc)];
        auto rk = [&](int x) {
            if (!(x & BITRK)) e.rd.push_back(x);
        };
        auto rng = [&](int from, int count) {
            if (count >= 0) {
                for (int r = from; r < from + count; r++) e.rd.push_back(r);
            } else {
                for (int r = from; r <= top; r++) e.rd.push_back(r);
                top = -1;
            }
        };
        auto go = [&](int t) {
            if (t < 0 || t > N) return false;
            if (t < N) succ[size_t(pc)].push_back(t);
            return true;
        };
        bool next = true;
        switch (I.op) {
        case MOVE: case UNM: case NOT: case LEN: case BNOT: e.rd.push_back(I.B); e.wr.push_back(I.A); break;
        case LOADK: case LOADKX: case GETUPVAL: case NEWTABLE: e.wr.push_back(I.A); break;
        case LOADBOOL:
            e.wr.push_back(I.A);
            if (I.C) {
                next = false;
                if (!go(pc + 2)) return false;
            }
            break;
        case LOADNIL: for (int r = I.A; r <= I.A + I.B; r++) e.wr.push_back(r); break;
        case GETTABUP: rk(I.C); e.wr.push_back(I.A); break;
        case GETTABLE: e.rd.push_back(I.B); rk(I.C); e.wr.push_back(I.A); break;
        case SETTABUP: rk(I.B); rk(I.C); break;
        case SETUPVAL: e.rd.push_back(I.A); break;
        case SETTABLE: e.rd.push_back(I.A); rk(I.B); rk(I.C); break;
        case SELF: e.rd.push_back(I.B); rk(I.C); e.wr.push_back(I.A); e.wr.push_back(I.A + 1); break;
        case ADD: case SUB: case MUL: case MOD: case POW: case DIV: case IDIV: case BAND: case BOR: case BXOR: case SHL: case SHR:
            rk(I.B); rk(I.C); e.wr.push_back(I.A);
            break;
        case CONCAT: for (int r = I.B; r <= I.C; r++) e.rd.push_back(r); e.wr.push_back(I.A); break;
        case JMP: next = false; if (!go(pc + 1 + I.sBx)) return false; break;
        case EQ: case LT: case LE: rk(I.B); rk(I.C); if (!go(pc + 2)) return false; break;
        case TEST: e.rd.push_back(I.A); e.test = true; if (!go(pc + 2)) return false; break;
        case TESTSET: e.rd.push_back(I.B); e.wr.push_back(I.A); e.maywr = true; if (!go(pc + 2)) return false; break;
        case CALL:
            rng(I.A, I.B == 0 ? -1 : I.B);
            if (I.C == 0) {
                e.wr.push_back(I.A);
                top = I.A;
            } else {
                for (int r = I.A; r < I.A + I.C - 1; r++) e.wr.push_back(r);
            }
            break;
        case TAILCALL: rng(I.A, I.B == 0 ? -1 : I.B); next = false; break;
        case RETURN: rng(I.A, I.B == 0 ? -1 : I.B - 1); next = false; break;
        case FORLOOP:
            for (int r = I.A; r <= I.A + 2; r++) e.rd.push_back(r);
            e.wr.push_back(I.A);
            e.wr.push_back(I.A + 3);
            if (!go(pc + 1 + I.sBx)) return false;
            break;
        case FORPREP:
            for (int r = I.A; r <= I.A + 2; r++) e.rd.push_back(r);
            e.wr.push_back(I.A);
            next = false;
            if (!go(pc + 1 + I.sBx)) return false;
            break;
        case TFORCALL:
            for (int r = I.A; r <= I.A + 2; r++) e.rd.push_back(r);
            for (int r = I.A + 3; r < I.A + 3 + I.C; r++) e.wr.push_back(r);
            break;
        case TFORLOOP: e.rd.push_back(I.A + 1); e.wr.push_back(I.A); if (!go(pc + 1 + I.sBx)) return false; break;
        case SETLIST: e.rd.push_back(I.A); rng(I.A + 1, I.B == 0 ? -1 : I.B); break;
        case CLOSURE: {
            if (I.Bx < 0 || size_t(I.Bx) >= f_->protos.size()) return false;
            for (auto& u : f_->protos[size_t(I.Bx)]->upvals)
                if (u.first) {
                    if (int(u.second) == I.A) continue;
                    e.rd.push_back(int(u.second));
                    caps[size_t(pc)].push_back({int(u.second), 1});
                }
            e.wr.push_back(I.A);
            break;
        }
        case VARARG:
            if (I.B == 0) {
                e.wr.push_back(I.A);
                top = I.A;
            } else {
                for (int r = I.A; r < I.A + I.B - 1; r++) e.wr.push_back(r);
            }
            break;
        case EXTRAARG: break;
        default: return false;
        }
        // Bound-check every register this instruction reads or writes BEFORE any early-out below:
        // registers feed index accesses into R-sized vectors (live/in/defid), so an out-of-range
        // A/B/C from corrupt or patched bytecode must abort inference instead of overflowing. The
        // LOADKX/SETLIST(C==0) branch used to 'continue' past this check.
        for (int r : e.rd)
            if (r < 0 || r >= R) return false;
        for (int r : e.wr)
            if (r < 0 || r >= R) return false;
        if (I.op == LOADKX || (I.op == SETLIST && I.C == 0)) {
            if (pc + 1 < N) succ[size_t(pc)].push_back(pc + 2 < N ? pc + 2 : pc + 1);
            continue;
        }
        if (next && pc + 1 < N) succ[size_t(pc)].push_back(pc + 1);
    }
    std::vector<int> leader(size_t(N + 1), 0);
    leader[0] = 1;
    for (int pc = 0; pc < N; pc++) {
        for (int t : succ[size_t(pc)])
            if (t != pc + 1) leader[size_t(t)] = 1;
        if (succ[size_t(pc)].size() != 1 || succ[size_t(pc)][0] != pc + 1) leader[size_t(pc + 1)] = 1;
    }
    std::vector<int> bstart, bof(static_cast<size_t>(N));
    for (int pc = 0; pc < N; pc++) {
        if (leader[size_t(pc)]) bstart.push_back(pc);
        bof[size_t(pc)] = int(bstart.size()) - 1;
    }
    const int B = int(bstart.size());
    auto bend = [&](int b) { return b + 1 < B ? bstart[size_t(b + 1)] : N; };
    std::vector<std::vector<int>> bsucc(static_cast<size_t>(B)), bpred(static_cast<size_t>(B));
    for (int b = 0; b < B; b++)
        for (int t : succ[size_t(bend(b) - 1)]) {
            bsucc[size_t(b)].push_back(bof[size_t(t)]);
            bpred[size_t(bof[size_t(t)])].push_back(b);
        }
    std::vector<std::vector<char>> live(static_cast<size_t>(B), std::vector<char>(size_t(R), 0));
    for (bool changed = true; changed;) {
        changed = false;
        for (int b = B - 1; b >= 0; b--) {
            std::vector<char> l(size_t(R), 0);
            int lastpc = bend(b) - 1;
            const Ins& LI = code_[size_t(lastpc)];
            for (int s : bsucc[size_t(b)])
                for (int r = 0; r < R; r++) {
                    if (LI.op == TESTSET && r == LI.A && bstart[size_t(s)] == lastpc + 1) continue;
                    l[size_t(r)] |= live[size_t(s)][size_t(r)];
                }
            for (int pc = lastpc; pc >= bstart[size_t(b)]; pc--) {
                const Eff& e = eff[size_t(pc)];
                if (!e.maywr)
                    for (int r : e.wr) l[size_t(r)] = 0;
                for (int r : e.rd) l[size_t(r)] = 1;
            }
            if (l != live[size_t(b)]) {
                live[size_t(b)] = l;
                changed = true;
            }
        }
    }
    struct Def {
        int pc, reg;
    };
    std::vector<Def> defs;
    for (int r = 0; r < R; r++) defs.push_back({-1, r});
    std::vector<std::vector<int>> defid(static_cast<size_t>(N));
    for (int pc = 0; pc < N; pc++)
        for (int r : eff[size_t(pc)].wr) {
            defid[size_t(pc)].push_back(int(defs.size()));
            defs.push_back({pc, r});
        }
    std::vector<int> uf(defs.size());
    for (size_t i = 0; i < uf.size(); i++) uf[i] = int(i);
    std::function<int(int)> find = [&](int x) {
        while (uf[size_t(x)] != x) x = uf[size_t(x)] = uf[size_t(uf[size_t(x)])];
        return x;
    };
    bool merged = false;
    auto unite = [&](int a, int b) {
        a = find(a);
        b = find(b);
        if (a != b) {
            uf[size_t(std::max(a, b))] = std::min(a, b);
            merged = true;
        }
    };
    std::vector<std::vector<int>> in(static_cast<size_t>(B), std::vector<int>(size_t(R), -1));
    for (int r = 0; r < R; r++) in[0][size_t(r)] = r;
    struct Use {
        int pc, reg, def;
        bool test;
    };
    std::vector<Use> uses;
    auto walk = [&](int b, std::vector<int>& cur, bool record) {
        for (int pc = bstart[size_t(b)]; pc < bend(b); pc++) {
            const Eff& e = eff[size_t(pc)];
            for (int r : e.rd) {
                if (cur[size_t(r)] < 0) continue;
                if (record) uses.push_back({pc, r, cur[size_t(r)], e.test});
            }
            if (e.maywr) continue;
            for (size_t k = 0; k < e.wr.size(); k++) cur[size_t(e.wr[k])] = defid[size_t(pc)][k];
        }
    };
    for (int iter = 0; iter < 1000; iter++) {
        merged = false;
        bool changed = false;
        for (int b = 0; b < B; b++) {
            std::vector<int> cur = in[size_t(b)];
            walk(b, cur, false);
            int lastpc = bend(b) - 1;
            const Ins& LI = code_[size_t(lastpc)];
            for (int s : bsucc[size_t(b)])
                for (int r = 0; r < R; r++) {
                    int v = cur[size_t(r)];
                    if (LI.op == TESTSET && r == LI.A && bstart[size_t(s)] == lastpc + 1) v = defid[size_t(lastpc)][0];
                    if (!live[size_t(s)][size_t(r)] || v < 0) continue;
                    int& t = in[size_t(s)][size_t(r)];
                    if (t < 0) {
                        t = v;
                        changed = true;
                    } else if (find(t) != find(v)) {
                        unite(t, v);
                    }
                }
        }
        if (!changed && !merged) break;
        if (iter == 999) return false;
    }
    for (int b = 0; b < B; b++) {
        std::vector<int> cur = in[size_t(b)];
        walk(b, cur, true);
    }
    struct Web {
        int reg = -1;
        std::vector<int> defs;
        std::vector<int> uses, tests, fills;
        bool entry = false, loop = false, cap = false, local = false;
        int start = 0, end = 0;
    };
    std::map<int, Web> webs;
    auto is_loop_op = [&](int pc) {
        int op = code_[size_t(pc)].op;
        return op == FORPREP || op == FORLOOP || op == TFORCALL || op == TFORLOOP;
    };
    for (size_t d = 0; d < defs.size(); d++) {
        Web& w = webs[find(int(d))];
        w.reg = defs[d].reg;
        if (defs[d].pc < 0) w.entry = true;
        else {
            w.defs.push_back(defs[d].pc);
            if (is_loop_op(defs[d].pc)) w.loop = true;
        }
    }
    for (auto& u : uses) {
        Web& w = webs[find(u.def)];
        if (is_loop_op(u.pc)) w.loop = true;
        const Ins& UI = code_[size_t(u.pc)];
        bool fill = false;
        if ((UI.op == SETLIST || UI.op == SETTABLE) && UI.A == u.reg && u.def >= R) {
            int dpc = defs[size_t(u.def)].pc;
            if (dpc >= 0 && code_[size_t(dpc)].op == NEWTABLE) {
                fill = true;
                for (int pc = dpc + 1; pc <= u.pc && fill; pc++) {
                    if (leader[size_t(pc)]) fill = false;
                    if (pc == u.pc) break;
                    const Ins& M = code_[size_t(pc)];
                    if (succ[size_t(pc)].size() != 1 || succ[size_t(pc)][0] != pc + 1) fill = false;
                    for (int r : eff[size_t(pc)].rd)
                        if (r == u.reg && !((M.op == SETLIST || M.op == SETTABLE) && M.A == u.reg)) fill = false;
                    for (int r : eff[size_t(pc)].wr)
                        if (r <= u.reg) fill = false;
                }
            }
        }
        if (fill) {
            w.fills.push_back(u.pc);
            continue;
        }
        if (u.test) w.tests.push_back(u.pc);
        else w.uses.push_back(u.pc);
        for (auto& c : caps[size_t(u.pc)])
            if (c.first == u.reg) w.cap = true;
    }
    std::vector<std::pair<int, int>> loops;
    for (int pc = 0; pc < N; pc++)
        for (int t : succ[size_t(pc)])
            if (t <= pc) loops.push_back({t, pc});
    std::vector<LV> out;
    std::vector<std::pair<int, int>> loopvars;
    for (int pc = 0; pc < N; pc++) {
        const Ins& I = code_[size_t(pc)];
        if (I.op == FORPREP) {
            int q = pc + 1 + I.sBx;
            if (q < 0 || q >= N || code_[size_t(q)].op != FORLOOP) return false;
            const char* nm[] = {"(for index)", "(for limit)", "(for step)"};
            for (int k = 0; k < 3; k++) out.push_back({nm[k], I.A + k, pc, q + 1, true});
            out.push_back({"", I.A + 3, pc + 1, q, false});
            loopvars.push_back({int(out.size()) - 1, 0});
        } else if (I.op == TFORCALL) {
            if (pc + 1 >= N || code_[size_t(pc + 1)].op != TFORLOOP) return false;
            int j = pc + 1 + 1 + code_[size_t(pc + 1)].sBx - 1;
            if (j < 0 || j >= pc || code_[size_t(j)].op != JMP || j + 1 + code_[size_t(j)].sBx != pc) return false;
            const char* nm[] = {"(for generator)", "(for state)", "(for control)"};
            for (int k = 0; k < 3; k++) out.push_back({nm[k], I.A + k, j, pc + 2, true});
            for (int k = 0; k < I.C; k++) {
                out.push_back({"", I.A + 3 + k, j + 1, pc, false});
                loopvars.push_back({int(out.size()) - 1, k + 1});
            }
        }
    }
    for (int r = 0; r < f_->numparams; r++) out.push_back({"", r, 0, N, false});
    std::vector<int> from_outside(size_t(N + 1), -1);
    for (int pc = 0; pc < N; pc++)
        for (int t : succ[size_t(pc)])
            if (t != pc + 1) from_outside[size_t(t)] = std::max(from_outside[size_t(t)], 0);
    std::vector<std::vector<Web*>> wreg(static_cast<size_t>(R));
    for (auto& kv : webs)
        if (kv.second.reg >= 0 && kv.second.reg < R) wreg[size_t(kv.second.reg)].push_back(&kv.second);
    std::vector<int> minsrc(static_cast<size_t>(N + 2), INT_MAX);
    for (int pc = 0; pc < N; pc++)
        for (int t : succ[size_t(pc)])
            if (t != pc + 1) minsrc[size_t(t)] = std::min(minsrc[size_t(t)], pc);
    auto extend = [&](int reg, int start, int e) {
        e = std::max(e, start);
        while (e < N) {
            const Ins& I = code_[size_t(e)];
            if (minsrc[size_t(e)] < start) break;
            if (I.op == JMP && I.A > 0 && I.A - 1 <= reg && I.sBx == 0) {
                e++;
                break;
            }
            if (I.op == JMP && I.sBx > 0 && e + 1 < N) {
                if (minsrc[size_t(e + 1)] < start) break;
            }
            if ((I.op == JMP || I.op == FORLOOP || I.op == TFORLOOP) && e + 1 + I.sBx <= start && I.sBx < 0) break;
            if (I.op == FORLOOP && e + 1 + I.sBx <= start) break;
            if (I.op == TFORCALL && e + 1 < N && code_[size_t(e + 1)].op == TFORLOOP && e + 2 + code_[size_t(e + 1)].sBx <= start) break;
            bool redef = false;
            for (size_t k = 0; k < eff[size_t(e)].wr.size(); k++)
                if (eff[size_t(e)].wr[k] == reg) {
                    auto it = webs.find(find(defid[size_t(e)][k]));
                    if (it == webs.end() || !it->second.local) redef = true;
                }
            if (redef) break;
            if (I.op == JMP && I.A > 0 && I.A - 1 <= reg) {
                e++;
                break;
            }
            e++;
        }
        return e;
    };
    for (auto& [id, w] : webs) {
        (void)id;
        if (w.entry || w.loop || w.defs.empty()) continue;
        std::sort(w.defs.begin(), w.defs.end());
        std::sort(w.uses.begin(), w.uses.end());
        int first = w.defs.front();
        int firstuse = N;
        if (!w.uses.empty()) firstuse = std::min(firstuse, w.uses.front());
        else
            for (int t : w.tests) firstuse = std::min(firstuse, t);
        int lastdef = first;
        for (int d : w.defs)
            if (d < firstuse) lastdef = d;
        bool region = true;
        for (int pc = first; pc <= lastdef && region; pc++) {
            for (int t : succ[size_t(pc)])
                if (t != pc + 1 && (t <= first || t > firstuse)) region = false;
            for (int r : eff[size_t(pc)].wr)
                if (r < w.reg) region = false;
        }
        size_t counted = w.uses.size();
        bool loopuse = false;
        for (int u : w.uses)
            for (auto& l : loops)
                if (u >= l.first && u <= l.second && !(first >= l.first && first <= l.second)) loopuse = true;
        if (w.cap || counted >= 2 || (counted == 0 && w.tests.empty() && w.fills.empty()) || loopuse || (w.defs.size() > 1 && !region && counted >= 1))
            w.local = true;
        w.start = (w.defs.size() > 1 && region ? lastdef : first) + 1;
        if (code_[size_t(first)].op == NEWTABLE)
            for (int fpc : w.fills)
                if (fpc < firstuse) w.start = std::max(w.start, fpc + 1);
        int last = w.start;
        for (int u : w.uses) last = std::max(last, u + 1);
        for (int t : w.tests) last = std::max(last, t + 1);
        for (int t : w.fills) last = std::max(last, t + 1);
        for (auto& l : loops)
            for (int u : w.uses)
                if (u >= l.first && u <= l.second && w.start <= l.first) last = std::max(last, l.second + 1);
        w.end = last;
    }
    auto build = [&]() {
        std::vector<LV> all = out;
        std::map<int, std::vector<std::pair<int, int>>> per;
        for (auto& [id, w] : webs) {
            (void)id;
            if (w.local) per[w.reg].push_back({w.start, w.end});
        }
        for (auto& [reg, rs] : per) {
            std::sort(rs.begin(), rs.end());
            std::vector<std::pair<int, int>> merged;
            for (auto& r : rs) {
                bool fixed = false;
                for (auto& o : out)
                    if (o.reg == reg && o.start <= r.first - 1 && r.first - 1 < o.end) fixed = true;
                if (fixed) continue;
                if (!merged.empty() && r.first - 1 < merged.back().second) merged.back().second = std::max(merged.back().second, r.second);
                else merged.push_back(r);
            }
            for (auto& m : merged) all.push_back({"", reg, m.first, m.second, false});
        }
        return all;
    };
    for (int iter = 0; iter < 5000; iter++) {
        bool changed = false, promoted = false;
        for (auto& [id, w] : webs) {
            (void)id;
            if (!w.local) continue;
            int e = extend(w.reg, w.start, w.end);
            if (e != w.end) {
                w.end = e;
                changed = true;
            }
        }
        std::vector<LV> all = build();
        std::vector<std::vector<const LV*>> byreg(static_cast<size_t>(R));
        for (auto& o : all)
            if (o.reg >= 0 && o.reg < R) byreg[size_t(o.reg)].push_back(&o);
        for (auto& v : all) {
            if (v.start >= v.end) continue;
            for (int k = 0; k < v.reg; k++) {
                bool ok = false;
                for (const LV* op : byreg[size_t(k)]) {
                    const LV& o = *op;
                    if (o.start <= v.start && o.end > v.start) {
                        ok = true;
                        if (o.end < v.end) {
                            for (Web* wp : wreg[size_t(k)]) {
                                Web& w2 = *wp;
                                if (w2.local && w2.start == o.start && w2.end == o.end) {
                                    w2.end = v.end;
                                    changed = true;
                                }
                            }
                        }
                    }
                }
                if (ok) continue;
                Web* best = nullptr;
                for (Web* wp : wreg[size_t(k)]) {
                    Web& w2 = *wp;
                    if (w2.entry || w2.loop || w2.defs.empty() || w2.defs.front() >= v.start) continue;
                    if (!best || w2.defs.front() > best->defs.front()) best = &w2;
                }
                if (!best) return false;
                best->local = true;
                best->start = std::min(best->start, v.start);
                best->end = std::max(best->end, v.end);
                changed = promoted = true;
                break;
            }
            if (promoted) break;
        }
        if (!changed) break;
        if (iter == 4999) return false;
    }
    std::vector<LV> all = build();
    std::stable_sort(all.begin(), all.end(), [](const LV& a, const LV& b) { return a.start != b.start ? a.start < b.start : a.reg < b.reg; });
    for (int pc = 0; pc < N; pc++) {
        std::vector<int> regs;
        for (auto& v : all)
            if (v.start <= pc && pc < v.end) regs.push_back(v.reg);
        std::sort(regs.begin(), regs.end());
        for (size_t k = 0; k < regs.size(); k++)
            if (regs[k] != int(k)) return false;
    }
    std::set<std::string> avoid(upn_.begin(), upn_.end());
    std::vector<std::string> chosen(all.size());
    auto pick = [&](size_t idx, const std::vector<std::string>& cands, const std::string& base) {
        auto ok = [&](const std::string& n) {
            if (avoid.count(n) || c_.used.count(n)) return false;
            for (size_t k = 0; k < all.size(); k++)
                if (k != idx && chosen[k] == n && all[k].start < all[idx].end && all[idx].start < all[k].end) return false;
            return true;
        };
        for (auto& c : cands)
            if (ok(c)) return c;
        for (int i = 1;; i++)
            if (ok(base + std::to_string(i))) return base + std::to_string(i);
    };
    int pcount = 0, lcount = 0;
    for (size_t k = 0; k < all.size(); k++) {
        LV& v = all[k];
        if (v.internal) {
            chosen[k] = v.name;
            continue;
        }
        std::vector<std::string> c;
        std::string base = "l";
        if (v.start == 0 && v.reg < f_->numparams && v.end == N) {
            base = "a";
            c.push_back("a" + std::to_string(++pcount));
        } else if (k > 0 && all[k - 1].internal && all[k - 1].name == "(for step)") {
            base = "i";
            c = {"i", "j", "k", "n", "m"};
        } else if (v.reg >= 3 && k >= 1 && (all[k - 1].name == "(for control)" || (k >= 2 && all[k - 2].name == "(for control)"))) {
            bool first = all[k - 1].name == "(for control)";
            base = first ? "k" : "v";
            c = first ? std::vector<std::string>{"k", "key"} : std::vector<std::string>{"v", "val", "value"};
        } else {
            c.push_back("l" + std::to_string(++lcount));
        }
        chosen[k] = pick(k, c, base);
    }
    for (size_t k = 0; k < all.size(); k++) all[k].name = chosen[k];
    lv_ = all;
    return true;
}

void FD::setup_locals() {
    lv_.clear();
    if (f_->locvars.empty() && n_ > 0) {
        if (infer_locals()) return;
        lv_.clear();
    }
    std::set<std::string> taken;
    for (size_t j = 0; j < f_->locvars.size(); j++) {
        const LocVar& l = f_->locvars[j];
        LV v;
        v.name = l.name ? to_string(*l.name) : "";
        v.start = l.startpc;
        v.end = l.endpc;
        v.internal = !v.name.empty() && v.name[0] == '(';
        if (!v.internal && !is_ident(v.name)) v.name = "l" + std::to_string(id_) + "_" + std::to_string(j);
        int reg = 0;
        for (size_t k = 0; k < j; k++) {
            const LocVar& o = f_->locvars[k];
            if (o.startpc <= l.startpc && o.endpc > l.startpc) reg++;
        }
        v.reg = reg;
        lv_.push_back(v);
    }
}

int FD::nact(int pc) const {
    int n = 0;
    for (auto& v : lv_)
        if (v.start <= pc && pc < v.end) n++;
    return n;
}

int FD::local_at(int pc, int reg) const {
    int found = -1;
    for (size_t j = 0; j < lv_.size(); j++)
        if (lv_[j].start <= pc && pc < lv_[j].end && lv_[j].reg == reg) found = int(j);
    return found;
}

bool FD::name_visible(int pc, const std::string& n) const {
    for (auto& v : lv_)
        if (v.start <= pc && pc < v.end && v.name == n) return true;
    for (auto& u : upn_)
        if (u == n) return true;
    return false;
}

EP FD::konst(int idx) {
    if (idx < 0 || size_t(idx) >= f_->consts.size()) fail("constant index out of range");
    const Const& k = f_->consts[size_t(idx)];
    switch (k.type) {
    case T_NIL: return mk(EK::Nil);
    case T_BOOL: return mk(k.boolean ? EK::True : EK::False);
    case T_INT: {
        EP e = mk(EK::Int);
        e->i = k.integer;
        return e;
    }
    case T_FLOAT: {
        EP e = mk(EK::Flt);
        uint64_t u = rd64(k.raw8.data());
        std::memcpy(&e->d, &u, 8);
        return e;
    }
    default: {
        EP e = mk(EK::Str);
        e->str = k.str;
        return e;
    }
    }
}

EP FD::read(int pc, PS& st, int r) {
    auto it = st.find(r);
    if (it != st.end()) {
        Pend p = it->second;
        if (p.group >= 0 && (p.group != r || p.nres > 1)) fail("read a single element of a multi-value result");
        st.erase(it);
        if (!is_pure(p.e, {})) consumed_ = std::min(consumed_, p.seq);
        return p.e;
    }
    int l = local_at(pc, r);
    if (l < 0) fail(fmt("undefined register R%d (pc %d)", r, pc));
    if (lv_[size_t(l)].internal) fail("read an internal loop variable");
    read_.insert(l);
    return name_e(lv_[size_t(l)].name, true);
}

EP FD::rk(int pc, PS& st, int x) { return (x & BITRK) ? konst(x & 0xFF) : read(pc, st, x); }

void FD::put(PS& st, int r, EP e, int pc, int D) {
    if (r < nact(pc) && r != D) fail("wrote to a local inside an expression");
    st[r] = Pend{std::move(e), ++seq_, -1, 1};
}

EP FD::func_expr(int pc, int bx) {
    if (bx < 0 || size_t(bx) >= f_->protos.size()) fail("no sub-function");
    const Proto* child = f_->protos[size_t(bx)].get();
    std::vector<std::string> names;
    bool selfref = false;
    for (auto& u : child->upvals) {
        if (u.first) {
            int l = local_at(pc, u.second);
            if (l < 0) {
                l = local_at(pc + 1, u.second);
                if (l < 0 || lv_[size_t(l)].start != pc + 1 || code_[size_t(pc)].A != u.second)
                    fail("could not bind upvalue to a local");
                selfref = true;
            }
            names.push_back(lv_[size_t(l)].name);
        } else {
            if (u.second >= upn_.size()) fail("upvalue index out of range");
            names.push_back(upn_[u.second]);
        }
    }
    auto key = std::make_pair(child, join(names, ","));
    EP e = mk(EK::Func);
    e->selfref = selfref;
    auto it = c_.cache.find(key);
    if (it != c_.cache.end()) {
        e->text = it->second;
        return e;
    }
    FD sub(c_, child, names, false, ++c_.next_id);
    bool fl = false, fa = false;
    e->text = sub.decompile(fl, fa);
    c_.cache[key] = e->text;
    return e;
}

std::vector<EP> FD::take_values(int pc, PS& st, int from, int count) {
    std::vector<EP> out;
    int r = from;
    while (r < from + count) {
        auto it = st.find(r);
        if (it != st.end() && it->second.group == r && it->second.nres > 1) {
            int n = it->second.nres;
            EP e = it->second.e;
            if (r + n > from + count) fail("multi-value group out of bounds");
            for (int k = 0; k < n; k++) st.erase(r + k);
            out.push_back(e);
            r += n;
            continue;
        }
        out.push_back(read(pc, st, r));
        r++;
    }
    return out;
}

std::vector<EP> FD::take_range(int pc, PS& st, int from, int to_open, bool& open_last) {
    open_last = false;
    if (to_open >= 0) return take_values(pc, st, from, to_open);
    int top = -1;
    for (auto& kv : st)
        if (kv.first >= from && kv.second.e->open) top = std::max(top, kv.first);
    if (top < 0) fail("open result (top) not found");
    std::vector<EP> out = take_values(pc, st, from, top - from);
    EP last = st.at(top).e;
    st.erase(top);
    out.push_back(last);
    open_last = true;
    return out;
}

std::string FD::fresh() { return c_.fresh(); }

bool FD::is_test(int pc) const {
    int op = code_[size_t(pc)].op;
    return (op == EQ || op == LT || op == LE || op == TEST || op == TESTSET) && pc + 1 < n_ && code_[size_t(pc + 1)].op == JMP;
}

int FD::expr_ins(int pc, PS& st, int D) {
    const Ins& I = code_[size_t(pc)];
    auto dest_ok = [&](int r) { return r >= nact(pc) || r == D; };
    switch (I.op) {
    case MOVE:
        if (!dest_ok(I.A)) return 0;
        {
            auto from = st.find(I.B);
            const long computed = from == st.end() ? -1 : from->second.seq;
            put(st, I.A, read(pc, st, I.B), pc, D);
            if (computed >= 0 && st.count(I.A)) st[I.A].seq = computed;  // moving a value does not compute it again
        }
        return 1;
    case LOADK:
        if (!dest_ok(I.A)) return 0;
        put(st, I.A, konst(I.Bx), pc, D);
        return 1;
    case LOADKX:
        if (!dest_ok(I.A) || pc + 1 >= n_ || code_[size_t(pc + 1)].op != EXTRAARG) return 0;
        put(st, I.A, konst(code_[size_t(pc + 1)].Ax), pc, D);
        return 2;
    case LOADBOOL:
        if (I.C || !dest_ok(I.A)) return 0;
        put(st, I.A, mk(I.B ? EK::True : EK::False), pc, D);
        return 1;
    case LOADNIL:
        for (int r = I.A; r <= I.A + I.B; r++)
            if (!dest_ok(r)) return 0;
        for (int r = I.A; r <= I.A + I.B; r++) put(st, r, mk(EK::Nil), pc, D);
        return 1;
    case GETUPVAL:
        if (!dest_ok(I.A)) return 0;
        put(st, I.A, upval(I.B), pc, D);
        return 1;
    case GETTABUP: {
        if (!dest_ok(I.A)) return 0;
        EP key = rk(pc, st, I.C);
        EP v;
        if (size_t(I.B) < upn_.size() && upn_[size_t(I.B)] == "_ENV" && key->k == EK::Str && is_ident(to_string(key->str)) &&
            !name_visible(pc, to_string(key->str))) {
            v = mk(EK::Global);
            v->s = to_string(key->str);
        } else {
            v = mk(EK::Index);
            v->a = upval(I.B);
            v->b = key;
        }
        put(st, I.A, v, pc, D);
        return 1;
    }
    case GETTABLE: {
        if (!dest_ok(I.A)) return 0;
        EP obj = read(pc, st, I.B);
        EP key = rk(pc, st, I.C);
        EP v = mk(EK::Index);
        v->a = obj;
        v->b = key;
        put(st, I.A, v, pc, D);
        return 1;
    }
    case NEWTABLE:
        if (!dest_ok(I.A)) return 0;
        put(st, I.A, mk(EK::Table), pc, D);
        return 1;
    case SETTABLE: {
        auto it = st.find(I.A);
        if (it == st.end() || it->second.e->k != EK::Table) return 0;
        EP t = it->second.e;
        long tseq = it->second.seq;
        st.erase(it);
        long s = ++seq_;
        auto kit = (I.B & BITRK) ? st.end() : st.find(I.B);
        auto vit = (I.C & BITRK) ? st.end() : st.find(I.C);
        if (kit != st.end()) s = std::min(s, kit->second.seq);
        if (vit != st.end()) s = std::min(s, vit->second.seq);
        EP key = rk(pc, st, I.B);
        EP val = rk(pc, st, I.C);
        t->fields.push_back({key, val, s});
        st[I.A] = Pend{t, tseq, -1, 1};
        return 1;
    }
    case SETLIST: {
        auto it = st.find(I.A);
        if (it == st.end() || it->second.e->k != EK::Table) return 0;
        EP t = it->second.e;
        long tseq = it->second.seq;
        st.erase(it);
        int c = I.C;
        int used = 1;
        if (c == 0) {
            if (pc + 1 >= n_ || code_[size_t(pc + 1)].op != EXTRAARG) fail("SETLIST EXTRAARG yok");
            used = 2;
        }
        std::vector<long> seqs;
        for (auto& kv : st)
            if (kv.first > I.A) seqs.push_back(kv.second.seq);
        bool open = false;
        std::vector<EP> vals = take_range(pc, st, I.A + 1, I.B == 0 ? -1 : I.B, open);
        std::sort(seqs.begin(), seqs.end());
        for (size_t i = 0; i < vals.size(); i++) t->fields.push_back({nullptr, vals[i], i < seqs.size() ? seqs[i] : ++seq_});
        st[I.A] = Pend{t, tseq, -1, 1};
        return used;
    }
    case SELF: {
        if (!dest_ok(I.A) || !dest_ok(I.A + 1)) return 0;
        EP obj = read(pc, st, I.B);
        EP key = rk(pc, st, I.C);
        EP fn = mk(EK::Index);
        fn->a = obj;
        fn->b = key;
        fn->is_method = true;
        EP self = mk(EK::SelfObj);
        self->a = obj;
        put(st, I.A, fn, pc, D);
        put(st, I.A + 1, self, pc, D);
        return 1;
    }
    case ADD: case SUB: case MUL: case MOD: case POW: case DIV: case IDIV: case BAND: case BOR: case BXOR: case SHL: case SHR: {
        if (!dest_ok(I.A)) return 0;
        static const char* ops[] = {"+", "-", "*", "%", "^", "/", "//", "&", "|", "~", "<<", ">>"};
        EP a = rk(pc, st, I.B);
        EP b = rk(pc, st, I.C);
        put(st, I.A, bin(ops[I.op - ADD], a, b), pc, D);
        return 1;
    }
    case UNM: case BNOT: case NOT: case LEN: {
        if (!dest_ok(I.A)) return 0;
        EP a = read(pc, st, I.B);
        if (I.op == NOT) put(st, I.A, not_e(a), pc, D);
        else put(st, I.A, un(I.op == UNM ? "-" : I.op == BNOT ? "~" : "#", a), pc, D);
        return 1;
    }
    case CONCAT: {
        if (!dest_ok(I.A)) return 0;
        std::vector<EP> parts;
        if (I.B > I.C) fail("bozuk CONCAT (B > C)");
        for (int r = I.B; r <= I.C; r++) parts.push_back(read(pc, st, r));
        EP e = parts.back();
        for (int k = int(parts.size()) - 2; k >= 0; k--) e = bin("..", parts[size_t(k)], e);
        put(st, I.A, e, pc, D);
        return 1;
    }
    case CALL: {
        if (I.C == 1) return 0;
        for (int r = I.A; r < I.A + std::max(1, I.C - 1); r++)
            if (!dest_ok(r)) return 0;
        bool open = false;
        std::vector<EP> args = take_range(pc, st, I.A + 1, I.B == 0 ? -1 : I.B - 1, open);
        EP fn = read(pc, st, I.A);
        EP call = mk(EK::Call);
        if (fn->k == EK::Index && fn->is_method) {
            if (args.empty() || args[0]->k != EK::SelfObj || args[0]->a != fn->a) fail("SELF call did not match");
            if (fn->b->k != EK::Str || !is_ident(to_string(fn->b->str))) fail("method name is not an identifier");
            call->a = fn->a;
            call->method = to_string(fn->b->str);
            args.erase(args.begin());
        } else {
            call->a = fn;
        }
        for (auto& a : args)
            if (a->k == EK::SelfObj) fail("SELF object in the wrong place");
        call->args = args;
        if (I.C == 0) {
            call->open = true;
            st[I.A] = Pend{call, ++seq_, -1, 1};
        } else if (I.C == 2) {
            call->single = true;
            put(st, I.A, call, pc, D);
        } else {
            long s = ++seq_;
            for (int k = 0; k < I.C - 1; k++) st[I.A + k] = Pend{call, s, I.A, k == 0 ? I.C - 1 : 0};
        }
        return 1;
    }
    case VARARG: {
        for (int r = I.A; r < I.A + std::max(1, I.B - 1); r++)
            if (!dest_ok(r)) return 0;
        EP v = mk(EK::Vararg);
        if (I.B == 0) {
            v->open = true;
            st[I.A] = Pend{v, ++seq_, -1, 1};
        } else if (I.B == 2) {
            v->single = true;
            put(st, I.A, v, pc, D);
        } else {
            long s = ++seq_;
            for (int k = 0; k < I.B - 1; k++) st[I.A + k] = Pend{v, s, I.A, k == 0 ? I.B - 1 : 0};
        }
        return 1;
    }
    case CLOSURE:
        if (!dest_ok(I.A)) return 0;
        put(st, I.A, func_expr(pc, I.Bx), pc, D);
        return 1;
    default:
        return 0;
    }
}

void FD::materialize(PS& st, Block& out, const std::set<std::string>& written) {
    std::vector<std::pair<long, int>> order;
    for (auto& kv : st)
        if (kv.second.group < 0 || kv.second.group == kv.first) order.push_back({kv.second.seq, kv.first});
    std::sort(order.begin(), order.end());
    for (auto& o : order) {
        Pend p = st.at(o.second);
        if (p.e->k == EK::SelfObj || (p.e->k == EK::Index && p.e->is_method)) continue;
        if (p.e->open) fail("an open result cannot be stored");
        if (p.group < 0 && is_pure(p.e, written) && is_pure(p.e, shared_)) continue;
        int n = p.group >= 0 ? p.nres : 1;
        std::vector<std::string> names;
        for (int k = 0; k < n; k++) names.push_back(fresh());
        St s = text_st("local " + join(names, ", ") + " = " + render(p.e, 0));
        out.push_back(s);
        for (int k = 0; k < n; k++) st[o.second + k] = Pend{name_e(names[size_t(k)], true), p.seq, -1, 1};
    }
}

void FD::emit(PS& st, Block& out, St s, const std::set<std::string>& written) {
    // What is still pending is written out before the statement, so it must not be younger than the
    // values the statement uses.
    for (auto& kv : st)
        if (in_statement_ && kv.second.seq > consumed_ && !is_pure(kv.second.e, {})) fail("a value would be computed too early");
    in_statement_ = false;
    materialize(st, out, written);
    out.push_back(std::move(s));
}

std::string FD::header(const std::vector<std::string>& params) {
    std::vector<std::string> ps = params;
    if (f_->is_vararg) ps.push_back("...");
    return "function(" + join(ps, ", ") + ")";
}

bool FD::declare(int pc, PS& st, Block& out, int hi, int& next_pc, bool nowrap) {
    std::vector<int> idx;
    for (size_t j = 0; j < lv_.size(); j++)
        if (lv_[j].start == pc && !lv_[j].internal && !lv_[j].managed && !lv_[j].declared && !(pc == 0 && int(j) < f_->numparams))
            idx.push_back(int(j));
    if (idx.empty()) return false;
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return lv_[size_t(a)].reg < lv_[size_t(b)].reg; });
    int maxend = 0;
    for (int j : idx) maxend = std::max(maxend, lv_[size_t(j)].end);
    if (maxend <= pc && !nowrap) {
        St d;
        d.k = St::Do;
        int dummy = pc;
        declare(pc, st, d.body, INT_MAX, dummy, true);
        out.push_back(std::move(d));
        next_pc = dummy;
        return dummy != pc;
    }
    if (maxend < hi && !nowrap) {
        St d;
        d.k = St::Do;
        d.body = block(pc, maxend, st, false, false, true);
        st.clear();
        out.push_back(std::move(d));
        next_pc = maxend;
        return true;
    }
    std::vector<std::string> names;
    for (int j : idx) {
        names.push_back(lv_[size_t(j)].name);
        lv_[size_t(j)].declared = true;
    }
    int r0 = lv_[size_t(idx[0])].reg;
    for (size_t k = 0; k < idx.size(); k++)
        if (lv_[size_t(idx[k])].reg != r0 + int(k)) fail("local-variable registers are not contiguous");
    bool any = false;
    for (size_t k = 0; k < idx.size(); k++) any = any || st.count(r0 + int(k));
    if (!any) {
        if (idx.size() == 1 && pc < n_ && code_[size_t(pc)].op == CLOSURE && code_[size_t(pc)].A == r0) {
            EP fn = func_expr(pc, code_[size_t(pc)].Bx);
            std::string text = fn->text;
            size_t p = text.find("function(");
            emit(st, out, text_st("local function " + names[0] + text.substr(p + 8)));
            next_pc = pc + 1;
            return true;
        }
        // Lua fills even "local x" with a nil. Without one, a guessed local starts too late and its
        // value went elsewhere.
        fail("a local starts without a value");
    }
    std::vector<EP> vals;
    int r = r0;
    int stop = r0 + int(idx.size());
    while (r < stop) {
        auto it = st.find(r);
        if (it == st.end()) {
            bool rest_empty = true;
            for (int q = r; q < stop; q++) rest_empty = rest_empty && !st.count(q);
            if (!rest_empty) fail("missing initial value for a local");
            break;
        }
        if (it->second.group == r && it->second.nres > 1) {
            int n = it->second.nres;
            vals.push_back(it->second.e);
            for (int k = 0; k < n; k++) st.erase(r + k);
            r += n;
            continue;
        }
        if (it->second.e->open) {
            vals.push_back(it->second.e);
            st.erase(it);
            r = stop;
            break;
        }
        vals.push_back(read(pc, st, r));
        r++;
    }
    if (vals.size() == 1 && names.size() == 1 && vals[0]->k == EK::Func && vals[0]->selfref) {
        size_t p = vals[0]->text.find("function(");
        emit(st, out, text_st("local function " + names[0] + vals[0]->text.substr(p + 8)), {names[0]});
        return false;
    }
    bool all_nil = true;
    for (auto& v : vals) all_nil = all_nil && v->k == EK::Nil;
    std::string text = "local " + join(names, ", ");
    if (!all_nil) text += " = " + render_list(vals, 0, true);
    std::set<std::string> written(names.begin(), names.end());
    emit(st, out, text_st(text), written);
    return false;
}

int FD::scan_segment(int pc, int limit) const {
    for (int j = pc; j < limit && j < n_; j++) {
        if (j > pc) {
            for (auto& v : lv_)
                if (v.start == j && !v.internal) return -1;
        }
        if (is_test(j)) return j;
        const Ins& I = code_[size_t(j)];
        int na = nact(j);
        switch (I.op) {
        case MOVE: case LOADK: case GETUPVAL: case GETTABUP: case GETTABLE: case NEWTABLE: case CLOSURE: case UNM: case BNOT:
        case NOT: case LEN: case CONCAT: case ADD: case SUB: case MUL: case MOD: case POW: case DIV: case IDIV: case BAND: case BOR:
        case BXOR: case SHL: case SHR:
            if (I.A < na) return -1;
            break;
        case LOADBOOL:
            if (I.C || I.A < na) return -1;
            break;
        case LOADKX:
            if (I.A < na) return -1;
            j++;
            break;
        case LOADNIL: case SELF: case VARARG:
            if (I.A < na) return -1;
            break;
        case CALL:
            if (I.C == 1 || I.A < na) return -1;
            break;
        case SETTABLE:
            if (I.A < na) return -1;
            break;
        case SETLIST:
            if (I.A < na) return -1;
            if (I.C == 0) j++;
            break;
        default:
            return -1;
        }
    }
    return -1;
}

bool same(const EP& a, const EP& b) {
    if (a == b) return true;
    if (a->k != b->k) return false;
    switch (a->k) {
    case EK::Nil: case EK::True: case EK::False: return true;
    case EK::Int: return a->i == b->i;
    case EK::Str: return a->str == b->str;
    case EK::Name: case EK::Global: return a->s == b->s;
    case EK::Not: return same(a->a, b->a);
    case EK::And: case EK::Or: return same(a->a, b->a) && same(a->b, b->b);
    case EK::Bin: return a->s == b->s && same(a->a, b->a) && same(a->b, b->b);
    default: return false;
    }
}

std::vector<EP> spine(const EP& x, EK kind) {
    std::vector<EP> out;
    EP cur = x;
    while (cur->k == kind) {
        out.push_back(cur->a);
        cur = cur->b;
    }
    out.push_back(cur);
    return out;
}

EP build(const std::vector<EP>& parts, size_t n, EK kind) {
    EP e = parts[n - 1];
    for (size_t i = n - 1; i-- > 0;) {
        EP x = mk(kind);
        x->a = parts[i];
        x->b = e;
        e = x;
    }
    return e;
}

EP FD::combine(const EP& e, bool neg, bool value_mode, const EP& tv, const EP& next) {
    EP jc = neg ? not_e(e) : e;
    EP cont = neg ? e : not_e(e);
    auto boolok = [&](const EP& x) { return !value_mode || is_bool(x); };
    bool tT = tv->k == EK::True, tF = tv->k == EK::False, nT = next->k == EK::True, nF = next->k == EK::False;
    if (tT && nF && boolok(jc)) return jc;
    if (tF && nT && boolok(cont)) return cont;
    if (tT && boolok(jc)) return or_e(jc, next);
    if (tF && boolok(cont)) return and_e(cont, next);
    if (nT && boolok(cont)) return or_e(cont, tv);
    if (nF && boolok(jc)) return and_e(jc, tv);
    std::function<EP(const EP&, EK)> split = [&](const EP& x, EK kind) -> EP {
        if (x->k != kind) return nullptr;
        if (same(x->b, tv)) return x->a;
        EP r = split(x->b, kind);
        if (!r) return nullptr;
        EP e = mk(kind);
        e->a = x->a;
        e->b = r;
        return e;
    };
    if (EP x = split(next, EK::Or)) return or_e(and_e(cont, x), tv);
    if (EP x = split(next, EK::And)) return and_e(or_e(jc, x), tv);
    for (EK kind : {EK::Or, EK::And}) {
        std::vector<EP> a = spine(tv, kind), b = spine(next, kind);
        size_t k = 0;
        while (k < a.size() - 1 && k < b.size() - 1 && same(a[a.size() - 1 - k], b[b.size() - 1 - k])) k++;
        if (k == 0) continue;
        std::vector<EP> tail(a.end() - long(k), a.end());
        EP ta = build(a, a.size() - k, kind), nb = build(b, b.size() - k, kind);
        EP inner = combine(e, neg, value_mode, ta, nb);
        std::vector<EP> all{inner};
        all.insert(all.end(), tail.begin(), tail.end());
        return build(all, all.size(), kind);
    }
    fail("could not resolve conditional tree");
}

EP FD::evalv(int p, Ctx& c, PS& st) {
    if (++work_ > 400000) fail("conditional search grew too large");
    auto t = c.term.find(p);
    const bool begins = p == c.start;
    if (begins) c.start = -1;
    if (c.base < 0) c.base = seq_;
    if (t != c.term.end() && !begins) return t->second;
    auto m = c.memo.find(p);
    if (m != c.memo.end()) return m->second;
    int j = p;
    while (true) {
        if (c.value && j == c.E) {
            auto it = st.find(c.D);
            if (it == st.end()) {
                int l = local_at(j, c.D);
                if (l < 0 || lv_[size_t(l)].internal) fail("value region ended without a value");
                EP v = name_e(lv_[size_t(l)].name, true);
                c.memo[p] = v;
                return v;
            }
            EP v = it->second.e;
            st.erase(it);
            c.memo[p] = v;
            return v;
        }
        if (j != p) {
            auto tt = c.term.find(j);
            if (tt != c.term.end()) {
                if (c.value && st.count(c.D)) fail("value before loadbool");
                c.memo[p] = tt->second;
                return tt->second;
            }
        }
        if (j >= c.end || j >= n_) fail("left the conditional region");
        const Ins& I = code_[size_t(j)];
        if (c.value && I.op == JMP && j + 1 + I.sBx == c.E) {
            auto it = st.find(c.D);
            if (it == st.end()) fail("no value");
            EP v = it->second.e;
            st.erase(it);
            c.memo[p] = v;
            return v;
        }
        if (is_test(j)) {
            if (j == c.q && c.first_seq < 0) c.first_seq = seq_;
            if (!nesting_.count(j)) {
                PS s3 = st;
                int D2 = -1, E2 = -1;
                EP v2;
                long saved = seq_;
                if (value_region(j, j, c.end, s3, c.value ? c.D : -2, D2, E2, v2) && D2 >= nact(j) && E2 <= c.end) {
                    st = s3;
                    st[D2] = Pend{v2, ++seq_, -1, 1};
                    j = E2;
                    continue;
                }
                seq_ = saved;
            }
            int target = j + 2 + code_[size_t(j + 1)].sBx;
            EP e;
            bool neg = false;
            bool assign = false;
            EP X;
            int C = I.C;
            switch (I.op) {
            case EQ: case LT: case LE: {
                auto sq = [&](int x) -> long {
                    if (x & BITRK) return -1;
                    auto it = st.find(x);
                    return it == st.end() ? -1 : it->second.seq;
                };
                long sb = sq(I.B), sc = sq(I.C);
                EP a = rk(j, st, I.B);
                EP b = rk(j, st, I.C);
                if (((sb >= 0 && sc >= 0 && sc < sb) || ((I.B & BITRK) && !(I.C & BITRK)))) e = bin(I.op == EQ ? "==" : I.op == LT ? ">" : ">=", b, a);
                else e = bin(I.op == EQ ? "==" : I.op == LT ? "<" : "<=", a, b);
                neg = I.A == 0;
                break;
            }
            case TEST: {
                bool has = st.count(I.A) > 0;
                X = read(j, st, I.A);
                e = X;
                neg = C == 0;
                if (c.value && I.A == c.D && target == c.E) assign = true;
                (void)has;
                break;
            }
            case TESTSET: {
                X = read(j, st, I.B);
                e = X;
                neg = C == 0;
                if (!c.value || I.A != c.D || target != c.E) fail("TESTSET target does not match");
                assign = true;
                break;
            }
            }
            for (auto& kv : st)
                if (kv.second.seq > c.base && !(is_pure(kv.second.e, {}) && is_pure(kv.second.e, shared_))) c.kept[kv.first] = kv.second.seq;
            if (target <= j && !c.term.count(target)) fail("backward jump in condition");
            EP next = evalv(j + 2, c, st);
            if (assign) {
                EP r = C ? or_e(X, next) : and_e(X, next);
                c.memo[p] = r;
                return r;
            }
            if (target == j + 2) {
                EP r = next;
                if (!(e->k == EK::Name || e->k == EK::Int || e->k == EK::Str || e->k == EK::Nil || e->k == EK::True ||
                      e->k == EK::False || e->k == EK::Flt)) {
                    if (c.value) r = or_e(or_e(and_e(e, mk(EK::False)), mk(EK::Nil)), next);
                    else r = or_e(and_e(e, mk(EK::False)), next);
                }
                c.memo[p] = r;
                return r;
            }
            EP tv;
            auto tt = c.term.find(target);
            if (tt != c.term.end()) tv = tt->second;
            else {
                auto mm = c.memo.find(target);
                if (mm == c.memo.end()) fail("conditional target unknown");
                tv = mm->second;
            }
            EP r = combine(e, neg, c.value, tv, next);
            c.memo[p] = r;
            return r;
        }
        int k = expr_ins(j, st, c.D);
        if (!k) fail("non-expression instruction inside a condition");
        j += k;
    }
}

std::vector<FD::Node> FD::cluster(int pc, int q, int limit) const {
    std::vector<Node> nodes;
    nodes.push_back({pc, q, q + 2 + code_[size_t(q + 1)].sBx});
    int j = q + 2;
    while (j < limit) {
        int t = scan_segment(j, limit);
        if (t < 0) break;
        nodes.push_back({j, t, t + 2 + code_[size_t(t + 1)].sBx});
        j = t + 2;
    }
    return nodes;
}

bool FD::value_region(int pc, int q, int limit, PS& st, int exclude, int& Dout, int& Eout, EP& vout) {
    std::vector<Node> nodes = cluster(pc, q, limit);
    std::set<int> before;
    for (auto& kv : st) before.insert(kv.first);
    struct Guard {
        std::set<int>& s;
        int q;
        bool added;
        Guard(std::set<int>& s_, int q_) : s(s_), q(q_), added(s_.insert(q_).second) {}
        ~Guard() {
            if (added) s.erase(q);
        }
    } guard(nesting_, q);
    auto attempt = [&](int D, int E, std::map<int, EP> term, int end) -> bool {
        if (D == exclude || E > limit || E <= q) return false;
        PS s2 = st;
        Ctx c;
        c.D = D;
        c.E = E;
        c.end = end;
        c.term = std::move(term);
        c.value = true;
        c.q = q;
        long saved = seq_;
        try {
            EP v = condition(pc, c, s2);
            for (auto& kv : s2)
                if (!before.count(kv.first) && (kv.first == D || kv.second.seq > c.first_seq)) fail("leftover temporary value in value region");
            st = s2;
            Dout = D;
            Eout = E;
            vout = v;
            return true;
        } catch (const Fail& f) {
            seq_ = saved;
            return false;
        }
    };
    for (auto& nd : nodes) {
        int t = nd.target;
        for (int P : {t - 1, t}) {
            if (P <= q || P + 1 >= n_) continue;
            const Ins& a = code_[size_t(P)];
            const Ins& b = code_[size_t(P + 1)];
            if (a.op == LOADBOOL && b.op == LOADBOOL && a.A == b.A && a.B == 0 && a.C == 1 && b.B == 1 && b.C == 0) {
                std::map<int, EP> term{{P, mk(EK::False)}, {P + 1, mk(EK::True)}};
                if (attempt(a.A, P + 2, term, P + 2)) return true;
            }
        }
    }
    for (auto& nd : nodes) {
        const Ins& I = code_[size_t(nd.test)];
        int D = -1;
        if (I.op == TESTSET) D = I.A;
        else if (I.op == TEST) D = I.A;
        if (D < 0) continue;
        if (attempt(D, nd.target, {}, nd.target)) return true;
    }
    return false;
}

bool FD::cond_at(int pc, int q, int hi, PS& st, Block& out, int& next) {
    std::vector<Node> nodes = cluster(pc, q, hi);
    std::set<int> before;
    for (auto& kv : st) before.insert(kv.first);
    {
        PS s2 = st;
        int D = -1, E = -1;
        EP v;
        if (value_region(pc, q, hi, s2, -2, D, E, v)) {
            int l = local_at(pc, D);
            if (l >= 0) {
                if (lv_[size_t(l)].internal) fail("value into an internal variable");
                st = s2;
                emit(st, out, text_st(lname(l) + " = " + render(v, 0)), {lname(l)});
            } else {
                s2[D] = Pend{v, ++seq_, -1, 1};
                st = s2;
            }
            next = E;
            return true;
        }
    }

    for (int k = int(nodes.size()); k >= 1; k--) {
        const Node& last = nodes[size_t(k - 1)];
        int T = last.test + 2;
        int F = last.target;
        bool ok = true;
        std::set<int> starts;
        for (int i = 1; i < k; i++) starts.insert(nodes[size_t(i)].seg);
        for (int i = 0; i < k && ok; i++) {
            int t = nodes[size_t(i)].target;
            ok = t == F || t == T || starts.count(t);
            if (code_[size_t(nodes[size_t(i)].test)].op == TESTSET) ok = false;
        }
        if (!ok || F == T) continue;
        bool inside = F > T && F <= hi;
        bool brk = !breaks_.empty() && F == breaks_.back();
        auto run = [&](std::map<int, EP> term, EP& cond) -> bool {
            PS s2 = st;
            Ctx c;
            c.end = T;
            c.term = std::move(term);
                        long saved = seq_;
            try {
                cond = condition(pc, c, s2);
                for (auto& kv : s2)
                    if (!before.count(kv.first)) fail("leftover temporary value in condition");
                st = s2;
                return true;
            } catch (const Fail& f) {
                seq_ = saved;
                return false;
            }
        };
        EP cond;
        if (inside) {
            if (!run({{T, mk(EK::True)}, {F, mk(EK::False)}}, cond)) continue;
            St s;
            s.k = St::If;
            s.cond = cond;
            int E = F;
            int then_hi = F;
            // The jump of a test that ends the block is a condition, not the way around an else.
            if (F - 1 >= T && code_[size_t(F - 1)].op == JMP && !(F - 2 >= T && is_test(F - 2))) {
                int t = F + code_[size_t(F - 1)].sBx;
                bool isbreak = !breaks_.empty() && t == breaks_.back();
                if (t > F && t <= hi && !isbreak) {
                    E = t;
                    then_hi = F - 1;
                }
            }
            materialize(st, out, {});
            s.body = block(T, then_hi, PS(), false, false, then_hi == E);
            if (E > F) s.els = block(F, E, PS(), false, false, true);
            out.push_back(std::move(s));
            next = E;
            return true;
        }
        if (!run({{T, mk(EK::False)}, {F, mk(EK::True)}}, cond)) continue;
        St s;
        s.k = St::If;
        s.cond = cond;
        if (brk) s.body.push_back(text_st("break"));
        else s.body.push_back(text_st("goto " + label(F)));
        materialize(st, out, {});
        out.push_back(std::move(s));
        next = T;
        return true;
    }
    return false;
}

bool FD::loop_at(int pc, int hi, PS& st, Block& out, int& next) {
    if (active_heads_.count(pc)) return false;
    auto it = back_jumps_.find(pc);
    if (it == back_jumps_.end()) return false;
    int e = -1;
    for (int b : it->second)
        if (b < hi) e = std::max(e, b);
    if (e < 0) return false;
    materialize(st, out, {});
    bool conditional = e >= 1 && is_test(e - 1) && e - 1 >= pc;
    if (!conditional) {
        St s;
        s.k = St::While;
        int body_lo = pc;
        EP cond = mk(EK::True);
        int q = scan_segment(pc, e);
        if (q >= 0) {
            struct Node {
                int seg, test, target;
            };
            std::vector<Node> nodes;
            nodes.push_back({pc, q, q + 2 + code_[size_t(q + 1)].sBx});
            int j = q + 2;
            while (j < e) {
                int t = scan_segment(j, e);
                if (t < 0) break;
                nodes.push_back({j, t, t + 2 + code_[size_t(t + 1)].sBx});
                j = t + 2;
            }
            for (int k = int(nodes.size()); k >= 1; k--) {
                const Node& last = nodes[size_t(k - 1)];
                int T = last.test + 2;
                if (last.target != e + 1) continue;
                std::set<int> starts;
                for (int i = 1; i < k; i++) starts.insert(nodes[size_t(i)].seg);
                bool ok = true;
                for (int i = 0; i < k && ok; i++) {
                    int t = nodes[size_t(i)].target;
                    ok = (t == e + 1 || t == T || starts.count(t)) && code_[size_t(nodes[size_t(i)].test)].op != TESTSET;
                }
                if (!ok) continue;
                PS s2;
                Ctx c;
                c.end = T;
                c.term = {{T, mk(EK::True)}, {e + 1, mk(EK::False)}};
                                try {
                    cond = condition(pc, c, s2);
                    if (!s2.empty()) fail("leftover value in while condition");
                    body_lo = T;
                    break;
                } catch (const Fail&) {
                    cond = mk(EK::True);
                }
            }
        }
        s.cond = cond;
        breaks_.push_back(e + 1);
        active_heads_.insert(pc);
        heads_.push_back({pc, e});
        s.body = block(body_lo, e, PS(), false);
        heads_.pop_back();
        active_heads_.erase(pc);
        breaks_.pop_back();
        out.push_back(std::move(s));
        next = e + 1;
        return true;
    }
    int cs = e - 1;
    int floor_pc = pc;
    for (auto& v : lv_)
        if (!v.internal && v.start > pc && v.start <= e - 1) {
            // a local that ends before the last test is not part of the condition either
            floor_pc = std::max(floor_pc, v.end <= e - 1 ? v.end : v.start);
        }
    auto exprlike_back = [&](int j) {
        if (j < floor_pc) return false;
        return scan_segment(j, j + 1) == -1 && [&] {
            const Ins& I = code_[size_t(j)];
            if (I.op == JMP || is_test(j)) return false;
            int na = nact(j);
            switch (I.op) {
            case MOVE: case LOADK: case GETUPVAL: case GETTABUP: case GETTABLE: case NEWTABLE: case CLOSURE: case UNM: case BNOT:
            case NOT: case LEN: case CONCAT: case ADD: case SUB: case MUL: case MOD: case POW: case DIV: case IDIV: case BAND:
            case BOR: case BXOR: case SHL: case SHR: case LOADNIL: case SELF: case VARARG: case SETTABLE:
                return I.A >= na;
            case LOADBOOL: return I.C == 0 && I.A >= na;
            case CALL: return I.C != 1 && I.A >= na;
            default: return false;
            }
        }();
    };
    while (true) {
        int j = cs - 1;
        while (j >= floor_pc && exprlike_back(j)) j--;
        int seg = j + 1;
        if (j >= floor_pc + 1 && code_[size_t(j)].op == JMP && is_test(j - 1)) {
            int t = j + 1 + code_[size_t(j)].sBx;
            if (t == pc || t == e + 1 || (t > j && t <= e)) {
                cs = j - 1;
                continue;
            }
        }
        cs = seg;
        break;
    }
    St s;
    s.k = St::Repeat;
    breaks_.push_back(e + 1);
    active_heads_.insert(pc);
    s.body = block(pc, cs, PS(), false, true);
    active_heads_.erase(pc);
    breaks_.pop_back();
    PS s2;
    Ctx c;
    c.end = e + 1;
    c.term = {{e + 1, mk(EK::True)}, {pc, mk(EK::False)}};
    c.start = cs;  // the condition of a loop without a body starts at the loop's head
    s.cond = condition(cs, c, s2);
    if (!s2.empty()) fail("leftover value in until condition");
    out.push_back(std::move(s));
    next = e + 1;
    return true;
}

void FD::statement(int pc, PS& st, Block& out, int, int& next) {
    in_statement_ = true;
    consumed_ = LONG_MAX;
    const Ins& I = code_[size_t(pc)];
    next = pc + 1;
    switch (I.op) {
    case MOVE: case LOADK: case LOADKX: case LOADBOOL: case GETUPVAL: case GETTABUP: case GETTABLE: case NEWTABLE: case UNM:
    case BNOT: case NOT: case LEN: case CONCAT: case ADD: case SUB: case MUL: case MOD: case POW: case DIV: case IDIV: case BAND:
    case BOR: case BXOR: case SHL: case SHR: case CLOSURE: case VARARG: {
        if (I.op == LOADBOOL && I.C) fail("conditional LOADBOOL");
        int l = local_at(pc, I.A);
        if (l < 0) fail("yerel olmayan hedef");
        int k = expr_ins(pc, st, I.A);
        if (!k) fail("could not resolve assignment");
        next = pc + k;
        EP v = st.at(I.A).e;
        st.erase(I.A);
        std::string nm = lname(l);
        emit(st, out, text_st(nm + " = " + render(v, 0)), {nm});
        return;
    }
    case LOADNIL: {
        std::vector<std::string> names;
        for (int r = I.A; r <= I.A + I.B; r++) {
            int l = local_at(pc, r);
            if (l < 0) fail("LOADNIL hedefi");
            names.push_back(lname(l));
        }
        std::vector<EP> nils(names.size(), mk(EK::Nil));
        emit(st, out, text_st(join(names, ", ") + " = " + render_list(nils, 0, false)), std::set<std::string>(names.begin(), names.end()));
        return;
    }
    case SETTABUP: {
        EP key = rk(pc, st, I.B);
        EP val = rk(pc, st, I.C);
        std::string target;
        if (size_t(I.A) < upn_.size() && upn_[size_t(I.A)] == "_ENV" && key->k == EK::Str && is_ident(to_string(key->str)) &&
            !name_visible(pc, to_string(key->str))) {
            target = to_string(key->str);
        } else {
            EP ix = mk(EK::Index);
            ix->a = upval(I.A);
            ix->b = key;
            target = render(ix, 0);
        }
        std::string text = target + " = " + render(val, 0);
        if (val->k == EK::Func && is_ident(target)) {
            size_t p = val->text.find("function(");
            if (p == 0) text = "function " + target + val->text.substr(8);
        }
        emit(st, out, text_st(text), {target});
        return;
    }
    case SETUPVAL: {
        EP v = read(pc, st, I.A);
        std::string nm = upn_.at(size_t(I.B));
        emit(st, out, text_st(nm + " = " + render(v, 0)), {nm});
        return;
    }
    case SETTABLE: {
        EP obj = read(pc, st, I.A);
        EP key = rk(pc, st, I.B);
        EP val = rk(pc, st, I.C);
        EP ix = mk(EK::Index);
        ix->a = obj;
        ix->b = key;
        std::string target = render(ix, 0);
        std::string text = target + " = " + render(val, 0);
        bool chain = true;
        for (EP x = ix; x->k == EK::Index; x = x->a) chain = chain && x->b->k == EK::Str && is_ident(to_string(x->b->str));
        EP root = ix;
        while (root->k == EK::Index) root = root->a;
        chain = chain && (root->k == EK::Name || root->k == EK::Global);
        if (val->k == EK::Func && chain && val->text.rfind("function(", 0) == 0) {
            std::string rest = val->text.substr(9);
            if (rest.rfind("self, ", 0) == 0 || rest.rfind("self)", 0) == 0) {
                std::string obj_s = render(ix->a, 0);
                rest = rest.rfind("self, ", 0) == 0 ? rest.substr(6) : rest.substr(4);
                text = "function " + obj_s + ":" + to_string(key->str) + "(" + rest;
            } else {
                text = "function " + target + "(" + rest;
            }
        }
        emit(st, out, text_st(text), {});
        return;
    }
    case CALL: {
        if (I.C != 1) fail(fmt("call result into a local (pc %d)", pc));
        bool open = false;
        std::vector<EP> args = take_range(pc, st, I.A + 1, I.B == 0 ? -1 : I.B - 1, open);
        EP fn = read(pc, st, I.A);
        EP call = mk(EK::Call);
        if (fn->k == EK::Index && fn->is_method) {
            if (args.empty() || args[0]->k != EK::SelfObj || args[0]->a != fn->a) fail("SELF call did not match");
            if (fn->b->k != EK::Str || !is_ident(to_string(fn->b->str))) fail("method name");
            call->a = fn->a;
            call->method = to_string(fn->b->str);
            args.erase(args.begin());
        } else {
            call->a = fn;
        }
        call->args = args;
        emit(st, out, text_st(render(call, 0)), {});
        return;
    }
    case TAILCALL: {
        bool open = false;
        std::vector<EP> args = take_range(pc, st, I.A + 1, I.B == 0 ? -1 : I.B - 1, open);
        EP fn = read(pc, st, I.A);
        EP call = mk(EK::Call);
        if (fn->k == EK::Index && fn->is_method) {
            if (args.empty() || args[0]->k != EK::SelfObj || args[0]->a != fn->a) fail("SELF call did not match");
            if (fn->b->k != EK::Str || !is_ident(to_string(fn->b->str))) fail("method name");
            call->a = fn->a;
            call->method = to_string(fn->b->str);
            args.erase(args.begin());
        } else {
            call->a = fn;
        }
        call->args = args;
        call->open = true;
        St s = text_st("return " + render(call, 0));
        s.k = St::Return;
        emit(st, out, s, {});
        if (pc + 1 < n_ && code_[size_t(pc + 1)].op == RETURN) next = pc + 2;
        return;
    }
    case RETURN: {
        if (I.B == 1 && pc == n_ - 1) return;
        bool open = false;
        std::vector<EP> vals = take_range(pc, st, I.A, I.B == 0 ? -1 : I.B - 1, open);
        St s = text_st(vals.empty() ? "return" : "return " + render_list(vals, 0, true));
        s.k = St::Return;
        emit(st, out, s, {});
        return;
    }
    case JMP: {
        int t = pc + 1 + I.sBx;
        if (t == pc + 1) return;
        if (!heads_.empty() && t == heads_.back().first && pc == heads_.back().second - 1) return;
        materialize(st, out, {});
        if (!breaks_.empty() && t == breaks_.back()) out.push_back(text_st("break"));
        else out.push_back(text_st("goto " + label(t)));
        return;
    }
    default:
        fail(fmt("beklenmeyen komut %s (pc %d)", I.op < NUM_OPCODES ? OPNAMES[I.op] : "?", pc));
    }
}

// The instruction before pc may have left several results of one call (or of "...") in registers.
// New locals and for-in take them as they are. Stores from the last register down to the first are
// a multiple assignment, "a, t.x = f()"; anything else gets the results from temporary locals.
// Returns the instructions used.
int FD::spread(int pc, PS& st, Block& out, int hi) {
    int first = -1, count = 0;
    for (auto& kv : st)
        if (kv.second.group == kv.first && kv.second.nres > 1) first = kv.first, count = kv.second.nres;
    if (first < 0) return 0;
    for (auto& v : lv_)
        if (v.start == pc && !v.internal && v.reg <= first + count - 1 && v.reg >= first) return 0;
    if (pc < n_ && code_[size_t(pc)].op == JMP) {
        int q = pc + 1 + code_[size_t(pc)].sBx;
        if (q > pc && q < n_ && code_[size_t(q)].op == TFORCALL && first >= code_[size_t(q)].A && first < code_[size_t(q)].A + 3) return 0;
    }
    PS left = st;
    std::vector<std::string> targets;
    std::set<std::string> written;
    for (int k = 0; k < count; k++) {
        const int at = pc + k, from = first + count - 1 - k;
        if (at >= hi || want_labels_.count(at) || back_jumps_.count(at)) break;
        bool declares = false;
        for (auto& v : lv_) declares = declares || (v.start == at && !v.internal);
        if (declares) break;
        const Ins& I = code_[size_t(at)];
        std::string target;
        if (I.op == MOVE && I.B == from && I.A < nact(at)) {
            int l = local_at(at, I.A);
            if (l >= 0 && !lv_[size_t(l)].internal) target = lname(l);
        } else if (I.op == SETUPVAL && I.A == from) {
            target = upn_.at(size_t(I.B));
        } else if ((I.op == SETTABUP || I.op == SETTABLE) && I.C == from && I.B != from && (I.op == SETTABUP || I.A != from)) {
            for (int x : {I.B, I.op == SETTABLE ? I.A : I.B}) {
                auto it = (x & BITRK) ? left.end() : left.find(x);
                if (it != left.end() && it->second.group >= 0) return materialize(st, out, {}), 0;
            }
            EP obj = I.op == SETTABLE ? read(at, left, I.A) : upval(I.A);
            EP key = rk(at, left, I.B);
            EP slot = mk(EK::Index);
            slot->a = obj;
            slot->b = key;
            target = render(slot, 0);
            if (I.op == SETTABUP && upn_[size_t(I.A)] == "_ENV" && key->k == EK::Str && is_ident(to_string(key->str)) && !name_visible(at, to_string(key->str)))
                target = to_string(key->str);
        }
        // a target that starts with "(" would be read as a call of what stands before it
        if (target.empty() || target[0] == '(') break;
        written.insert(target);
        targets.insert(targets.begin(), target);
    }
    if (int(targets.size()) < count) {
        materialize(st, out, {});
        return 0;
    }
    const std::string values = render(left.at(first).e, 0);
    for (int k = 0; k < count; k++) left.erase(first + k);
    st = left;
    emit(st, out, text_st(join(targets, ", ") + " = " + values), written);
    return count;
}

// falls_out: the code after this block starts at hi. A label for hi then belongs to the enclosing
// block, where a goto outside this block can see it too.
Block FD::block(int lo, int hi, PS st, bool skip_decl, bool decl_end, bool falls_out) {
    Block out;
    int pc = lo;
    while (pc < hi) {
        int next = pc;
        if (!(skip_decl && pc == lo)) {
            // The "until" after a loop body sees the body's locals: those that end with it get a block.
            if (declare(pc, st, out, decl_end ? hi + 1 : hi, next)) {
                pc = next;
                continue;
            }
        }
        if (want_labels_.count(pc) && !emitted_labels_.count(pc)) {
            materialize(st, out, {});
            out.push_back(text_st("::L" + std::to_string(pc) + "::"));
            emitted_labels_.insert(pc);
        }
        if (loop_at(pc, hi, st, out, next)) {
            pc = next;
            continue;
        }
        const Ins& I = code_[size_t(pc)];
        if (I.op == FORPREP) {
            int L = pc + 1 + I.sBx;
            if (L < 0 || L >= hi || code_[size_t(L)].op != FORLOOP || L + 1 + code_[size_t(L)].sBx != pc + 1) fail("FORPREP did not match");
            std::vector<EP> init = take_values(pc, st, I.A, 3);
            int var = local_at(pc + 1, I.A + 3);
            if (var < 0) fail("no loop variable");
            lv_[size_t(var)].managed = true;
            std::string head = "for " + lname(var) + " = " + render(init[0], 0) + ", " + render(init[1], 0);
            if (!(init[2]->k == EK::Int && init[2]->i == 1)) head += ", " + render(init[2], 0);
            St s;
            s.k = St::For;
            s.text = head + " do";
            materialize(st, out, {});
            breaks_.push_back(L + 1);
            s.body = block(pc + 1, L, PS(), false);
            breaks_.pop_back();
            out.push_back(std::move(s));
            pc = L + 1;
            continue;
        }
        if (I.op == JMP) {
            int q = pc + 1 + I.sBx;
            if (q > pc && q + 1 < hi && code_[size_t(q)].op == TFORCALL && code_[size_t(q + 1)].op == TFORLOOP &&
                q + 2 + code_[size_t(q + 1)].sBx == pc + 1) {
                const Ins& TC = code_[size_t(q)];
                std::vector<EP> exprs;
                int r = TC.A;
                while (r < TC.A + 3) {
                    auto it = st.find(r);
                    if (it == st.end()) fail("for-in ifadesi eksik");
                    if (it->second.group == r && it->second.nres > 1) {
                        int n = it->second.nres;
                        exprs.push_back(it->second.e);
                        for (int k = 0; k < n; k++) st.erase(r + k);
                        r += n;
                    } else if (it->second.e->open) {
                        exprs.push_back(it->second.e);
                        st.erase(it);
                        r = TC.A + 3;
                    } else {
                        exprs.push_back(read(pc, st, r));
                        r++;
                    }
                }
                while (exprs.size() > 1 && exprs.back()->k == EK::Nil) exprs.pop_back();
                std::vector<std::string> names;
                for (int k = 0; k < TC.C; k++) {
                    int v = local_at(pc + 1, TC.A + 3 + k);
                    if (v < 0) fail(fmt("no for-in variable (pc %d)", pc));
                    lv_[size_t(v)].managed = true;
                    names.push_back(lname(v));
                }
                St s;
                s.k = St::For;
                s.text = "for " + join(names, ", ") + " in " + render_list(exprs, 0, true) + " do";
                materialize(st, out, {});
                breaks_.push_back(q + 2);
                s.body = block(pc + 1, q, PS(), false);
                breaks_.pop_back();
                out.push_back(std::move(s));
                pc = q + 2;
                continue;
            }
        }
        int q = scan_segment(pc, hi);
        if (q >= 0) {
            if (q + 1 >= hi) fail("a block ends inside a condition");
            if (cond_at(pc, q, hi, st, out, next)) {
                pc = next;
                continue;
            }
            fail(fmt("could not resolve conditional structure (pc %d)", pc));
        }
        int k = expr_ins(pc, st, -1);
        if (k) {
            pc += k;
            if (I.op == CALL || I.op == VARARG) pc += spread(pc, st, out, hi);
            continue;
        }
        statement(pc, st, out, hi, next);
        in_statement_ = false;
        pc = next;
    }
    if (decl_end) {
        int dummy = hi;
        declare(hi, st, out, INT_MAX, dummy, true);
    }
    if (!falls_out && want_labels_.count(hi) && !emitted_labels_.count(hi)) {
        materialize(st, out, {});
        out.push_back(text_st("::L" + std::to_string(hi) + "::"));
        emitted_labels_.insert(hi);
    }
    for (auto& kv : st) {
        if (kv.second.e->open) fail("unused open result");
        // whoever reads the register after this block would not find the value
        fail("a value is left over at the end of a block");
    }
    return out;
}

// Corrupt bytecode: if an instruction jumps outside the function, structured/flat solving is unsafe.
void FD::check_jumps() const {
    for (int pc = 0; pc < n_; pc++) {
        const Ins& I = code_[size_t(pc)];
        if (I.op == JMP || I.op == FORPREP || I.op == FORLOOP || I.op == TFORLOOP) {
            long t = long(pc) + 1 + I.sBx;
            if (t < 0 || t > n_) fail("jump target outside the function (pc " + std::to_string(pc) + ")");
        }
    }
}

// Whether p, or a function inside it, assigns to p's upvalue.
bool assigns_upvalue(const Proto& p, size_t upvalue) {
    for (uint32_t ins : p.code)
        if (int(ins & 0x3F) == SETUPVAL && size_t((ins >> 23) & 0x1FF) == upvalue) return true;
    for (auto& child : p.protos)
        for (size_t i = 0; i < child->upvals.size(); i++)
            if (!child->upvals[i].first && child->upvals[i].second == upvalue && assigns_upvalue(*child, i)) return true;
    return false;
}

void FD::find_shared() {
    shared_.clear();
    for (const std::string& name : upn_)
        if (name != "_ENV") shared_.insert(name);
    for (auto& child : f_->protos)
        for (size_t i = 0; i < child->upvals.size(); i++) {
            if (!child->upvals[i].first || !assigns_upvalue(*child, i)) continue;
            for (auto& v : lv_)
                if (v.reg == child->upvals[i].second) shared_.insert(v.name);
        }
}

std::string FD::structured() {
    check_jumps();
    setup_locals();
    // A guessed scope must not end between a test and the jump that belongs to it.
    for (auto& v : lv_)
        if (v.end > 0 && v.end < n_ && is_test(v.end - 1)) v.end++;
    find_shared();
    back_jumps_.clear();
    for (int pc = 0; pc < n_; pc++) {
        const Ins& I = code_[size_t(pc)];
        if (I.op == JMP && I.sBx < 0) back_jumps_[pc + 1 + I.sBx].push_back(pc);
    }
    std::vector<std::string> params;
    for (int i = 0; i < f_->numparams; i++) {
        int l = local_at(0, i);
        if (l < 0) fail("no parameter name");
        params.push_back(lname(l));
    }
    for (int pass = 0; pass < 3; pass++) {
        need_labels_.clear();
        emitted_labels_.clear();
        seq_ = 0;
        for (auto& v : lv_) v.managed = v.declared = false;
        breaks_.clear();
        read_.clear();
        Block b = block(0, n_, PS(), false);
        bool missing = false;
        for (int l : need_labels_) missing = missing || !emitted_labels_.count(l);
        if (missing && want_labels_ != need_labels_) {
            want_labels_ = need_labels_;
            continue;
        }
        if (missing) fail("could not place label");
        for (int l : read_) {
            const LV& v = lv_[size_t(l)];
            if (!v.declared && !v.managed && !(v.start == 0 && l < f_->numparams)) fail("a local is used but never declared");
        }
        Scopes scopes;
        check_gotos(b, scopes);
        std::vector<std::string> lines;
        render_block(b, main_ ? 0 : 1, lines);
        if (main_) return join(lines, "\n");
        return header(params) + (lines.empty() ? "" : "\n" + join(lines, "\n")) + "\nend";
    }
    fail("labels are not stable");
}

std::string FD::flat_mode() {
    check_jumps();
    if (f_->maxstack > 190) fail("too many registers");
    auto RAW = [&](int r) { return "r" + std::to_string(id_) + "_" + std::to_string(r); };
    std::set<int> boxed;
    for (int pc = 0; pc < n_; pc++) {
        const Ins& I = code_[size_t(pc)];
        if (I.op != CLOSURE || I.Bx < 0 || size_t(I.Bx) >= f_->protos.size()) continue;
        for (auto& u : f_->protos[size_t(I.Bx)]->upvals)
            if (u.first) boxed.insert(int(u.second));
    }
    auto BOX = [&](int r) { return "b" + std::to_string(id_) + "_" + std::to_string(r); };
    auto R = [&](int r) { return boxed.count(r) ? BOX(r) + "[1]" : RAW(r); };
    std::set<int> targets;
    for (int pc = 0; pc < n_; pc++) {
        const Ins& I = code_[size_t(pc)];
        switch (I.op) {
        case JMP: case FORLOOP: case FORPREP: case TFORLOOP: targets.insert(pc + 1 + I.sBx); break;
        case EQ: case LT: case LE: case TEST: case TESTSET: targets.insert(pc + 2); break;
        case LOADBOOL: if (I.C) targets.insert(pc + 2); break;
        default: break;
        }
    }
    auto K = [&](int idx) { return render(konst(idx), 0); };
    auto RK = [&](int x) { return (x & BITRK) ? K(x & 0xFF) : R(x); };
    auto UP = [&](int i) { return upn_.at(size_t(i)); };
    auto G = [&](const std::string& up, const std::string& key_expr, int keyx) -> std::string {
        if (up == "_ENV" && (keyx & BITRK)) {
            EP k = konst(keyx & 0xFF);
            if (k->k == EK::Str && is_ident(to_string(k->str))) return to_string(k->str);
        }
        return up + "[" + key_expr + "]";
    };
    std::vector<std::string> L;
    std::vector<std::string> params, locals;
    for (int i = 0; i < f_->numparams; i++) params.push_back(RAW(i));
    for (int i = f_->numparams; i < std::max<int>(f_->maxstack, f_->numparams); i++)
        if (!boxed.count(i)) locals.push_back(RAW(i));
    if (!locals.empty()) L.push_back("local " + join(locals, ", "));
    for (int r : boxed) L.push_back("local " + BOX(r) + " = {" + (r < f_->numparams ? RAW(r) : std::string()) + "}");
    auto close_from = [&](int lvl) {
        std::string c;
        for (int r : boxed)
            if (r >= lvl) c += BOX(r) + " = {" + BOX(r) + "[1]}; ";
        return c;
    };
    std::string open;
    int open_reg = -1;
    auto args = [&](int from, int B) {
        std::vector<std::string> a;
        if (B < 0) {
            if (open_reg < 0) fail("no open result");
            for (int r = from; r < open_reg; r++) a.push_back(R(r));
            a.push_back(open);
            open_reg = -1;
        } else {
            for (int r = from; r < from + B; r++) a.push_back(R(r));
        }
        return join(a, ", ");
    };
    auto results = [&](int A, int C, const std::string& call) {
        if (C == 1) return call;
        if (C == 0) {
            open = call;
            open_reg = A;
            return std::string();
        }
        std::vector<std::string> d;
        for (int r = A; r < A + C - 1; r++) d.push_back(R(r));
        return join(d, ", ") + " = " + call;
    };
    auto go = [&](int t) { return "goto L" + std::to_string(t); };
    for (int pc = 0; pc < n_; pc++) {
        if (targets.count(pc)) L.push_back("::L" + std::to_string(pc) + "::");
        const Ins& I = code_[size_t(pc)];
        std::string s;
        static const char* ops[] = {"+", "-", "*", "%", "^", "/", "//", "&", "|", "~", "<<", ">>"};
        switch (I.op) {
        case MOVE: s = R(I.A) + " = " + R(I.B); break;
        case LOADK: s = R(I.A) + " = " + K(I.Bx); break;
        case LOADKX: s = R(I.A) + " = " + K(code_.at(size_t(pc + 1)).Ax); break;
        case LOADBOOL: s = R(I.A) + " = " + (I.B ? "true" : "false") + (I.C ? "; " + go(pc + 2) : ""); break;
        case LOADNIL:
            for (int r = I.A; r <= I.A + I.B; r++) s += (s.empty() ? "" : "; ") + R(r) + " = nil";
            break;
        case GETUPVAL: s = R(I.A) + " = " + UP(I.B); break;
        case GETTABUP: s = R(I.A) + " = " + G(UP(I.B), RK(I.C), I.C); break;
        case GETTABLE: s = R(I.A) + " = " + R(I.B) + "[" + RK(I.C) + "]"; break;
        case SETTABUP: s = G(UP(I.A), RK(I.B), I.B) + " = " + RK(I.C); break;
        case SETUPVAL: s = UP(I.B) + " = " + R(I.A); break;
        case SETTABLE: s = R(I.A) + "[" + RK(I.B) + "] = " + RK(I.C); break;
        case NEWTABLE: s = R(I.A) + " = {}"; break;
        case SELF: s = "do local __o = " + R(I.B) + "; " + R(I.A + 1) + " = __o; " + R(I.A) + " = __o[" + RK(I.C) + "] end"; break;
        case ADD: case SUB: case MUL: case MOD: case POW: case DIV: case IDIV: case BAND: case BOR: case BXOR: case SHL: case SHR:
            s = R(I.A) + " = " + RK(I.B) + " " + ops[I.op - ADD] + " " + RK(I.C);
            break;
        case UNM: s = R(I.A) + " = - " + R(I.B); break;
        case BNOT: s = R(I.A) + " = ~ " + R(I.B); break;
        case NOT: s = R(I.A) + " = not " + R(I.B); break;
        case LEN: s = R(I.A) + " = #" + R(I.B); break;
        case CONCAT: {
            std::vector<std::string> p;
            for (int r = I.B; r <= I.C; r++) p.push_back(R(r));
            s = R(I.A) + " = " + join(p, " .. ");
            break;
        }
        case JMP: s = (I.A ? close_from(I.A - 1) : std::string()) + go(pc + 1 + I.sBx); break;
        case EQ: case LT: case LE: {
            std::string cmp = RK(I.B) + (I.op == EQ ? " == " : I.op == LT ? " < " : " <= ") + RK(I.C);
            s = I.A ? "if not (" + cmp + ") then " + go(pc + 2) + " end" : "if " + cmp + " then " + go(pc + 2) + " end";
            break;
        }
        case TEST: s = I.C ? "if not " + R(I.A) + " then " + go(pc + 2) + " end" : "if " + R(I.A) + " then " + go(pc + 2) + " end"; break;
        case TESTSET:
            s = I.C ? "if " + R(I.B) + " then " + R(I.A) + " = " + R(I.B) + " else " + go(pc + 2) + " end"
                    : "if not " + R(I.B) + " then " + R(I.A) + " = " + R(I.B) + " else " + go(pc + 2) + " end";
            break;
        case CALL: s = results(I.A, I.C, R(I.A) + "(" + args(I.A + 1, I.B == 0 ? -1 : I.B - 1) + ")"); break;
        case TAILCALL: s = "do return " + R(I.A) + "(" + args(I.A + 1, I.B == 0 ? -1 : I.B - 1) + ") end"; break;
        case RETURN:
            if (pc > 0 && code_[size_t(pc - 1)].op == TAILCALL && !targets.count(pc)) s = "";
            else if (I.B == 1) s = pc == n_ - 1 ? "" : "do return end";
            else s = "do return " + args(I.A, I.B == 0 ? -1 : I.B - 1) + " end";
            break;
        case FORPREP:
            s = R(I.A) + " = " + R(I.A) + " - " + R(I.A + 2) + "; " + go(pc + 1 + I.sBx);
            break;
        case FORLOOP: {
            std::string a = R(I.A), lim = R(I.A + 1), step = R(I.A + 2);
            s = a + " = " + a + " + " + step + "; if (" + step + " > 0 and " + a + " <= " + lim + ") or (" + step + " <= 0 and " + a +
                " >= " + lim + ") then " + R(I.A + 3) + " = " + a + "; " + go(pc + 1 + I.sBx) + " end";
            break;
        }
        case TFORCALL: {
            std::vector<std::string> d;
            for (int r = I.A + 3; r < I.A + 3 + I.C; r++) d.push_back(R(r));
            s = join(d, ", ") + " = " + R(I.A) + "(" + R(I.A + 1) + ", " + R(I.A + 2) + ")";
            break;
        }
        case TFORLOOP:
            s = "if " + R(I.A + 1) + " ~= nil then " + R(I.A) + " = " + R(I.A + 1) + "; " + go(pc + 1 + I.sBx) + " end";
            break;
        case SETLIST: {
            int c = I.C;
            if (c == 0) c = code_.at(size_t(pc + 1)).Ax;
            // SETLIST base offset is (C-1)*LFIELDS_PER_FLUSH; C may come from EXTRAARG (a 26-bit Ax),
            // so compute in 64-bit: (c-1)*50 overflows a signed int for large forged C values (UB).
            long long base = (long long)(c - 1) * 50;
            if (I.B == 0) {
                s = ";(function(__t, ...) local __a = {...} for __i = 1, select(\"#\", ...) do __t[" + std::to_string(base) +
                    " + __i] = __a[__i] end end)(" + R(I.A) + ", " + args(I.A + 1, -1) + ")";
                break;
            }
            for (int k = 1; k <= I.B; k++) s += (s.empty() ? "" : "; ") + R(I.A) + "[" + std::to_string(base + k) + "] = " + R(I.A + k);
            break;
        }
        case CLOSURE: {
            if (I.Bx < 0 || size_t(I.Bx) >= f_->protos.size()) fail("no sub-function");
            const Proto* child = f_->protos[size_t(I.Bx)].get();
            std::vector<std::string> names;
            for (auto& u : child->upvals) names.push_back(u.first ? R(u.second) : upn_.at(u.second));
            FD sub(c_, child, names, false, ++c_.next_id);
            bool fl = false, fa = false;
            std::string text = sub.decompile(fl, fa);
            std::string ind;
            std::vector<std::string> lines = split(text, '\n');
            std::string pin;
            std::set<int> seen;
            for (auto& u : child->upvals)
                if (u.first && seen.insert(int(u.second)).second) pin += "local " + BOX(int(u.second)) + " = " + BOX(int(u.second)) + "; ";
            s = (pin.empty() ? "" : "do " + pin) + R(I.A) + " = " + lines[0];
            for (size_t i = 1; i < lines.size(); i++) s += "\n" + lines[i];
            if (!pin.empty()) s += " end";
            break;
        }
        case VARARG:
            if (I.B == 0) {
                open = "...";
                open_reg = I.A;
            } else {
                std::vector<std::string> d;
                for (int r = I.A; r < I.A + I.B - 1; r++) d.push_back(R(r));
                s = join(d, ", ") + " = ...";
            }
            break;
        case EXTRAARG: break;
        default: fail("bilinmeyen komut");
        }
        if (!s.empty()) L.push_back(s);
    }
    if (targets.count(n_)) L.push_back("::L" + std::to_string(n_) + "::");
    std::vector<std::string> out;
    for (auto& l : L) {
        std::vector<std::string> parts = split(l, '\n');
        for (size_t i = 0; i < parts.size(); i++) out.push_back((main_ ? "" : "  ") + parts[i]);
    }
    if (main_) return join(out, "\n");
    return header(params) + "\n" + join(out, "\n") + "\nend";
}

std::string FD::decompile(bool& flat, bool& failed) {
    c_.functions++;
    flat = failed = false;
    if (!c_.force_flat.count(f_) && !std::getenv("SHIZUKA_DECOMPILE_FLAT")) {
        try {
            std::string s = structured();
            c_.structured++;
            return s;
        } catch (const Fail& e) {
            c_.notes.push_back("flat mode: " + e.why);
        } catch (const std::exception& e) {
            c_.notes.push_back(std::string("flat mode: ") + e.what());
        }
    }
    try {
        std::string s = flat_mode();
        c_.flat++;
        flat = true;
        return s;
    } catch (const std::exception& e) {
        c_.failed++;
        failed = true;
        c_.notes.push_back(std::string("could not decompile: ") + e.what());
    } catch (const Fail& e) {
        c_.failed++;
        failed = true;
        c_.notes.push_back("could not decompile: " + e.why);
    }
    std::vector<std::string> params;
    for (int i = 0; i < f_->numparams; i++) params.push_back("a" + std::to_string(i));
    std::string body = "error(\"ShizukaProtect: this function could not be decompiled\")";
    if (main_) return body;
    return header(params) + "\n  " + body + "\nend";
}

std::vector<std::string> main_upnames(const Proto* f) {
    std::vector<std::string> names;
    for (size_t i = 0; i < f->upvals.size(); i++) {
        if (i < f->upnames.size() && f->upnames[i] && is_ident(to_string(*f->upnames[i]))) names.push_back(to_string(*f->upnames[i]));
        else names.push_back(i == 0 ? "_ENV" : "U" + std::to_string(i));
    }
    return names;
}

}

DecompileResult decompile(const LuaChunk& chunk, bool verify) {
    auto run = [&](const std::set<const Proto*>& force) {
        DecompileResult res;
        Chunk c(chunk);
        c.force_flat = force;
        FD fd(c, chunk.main.get(), main_upnames(chunk.main.get()), true, 0);
        bool fl = false, fa = false;
        res.source = fd.decompile(fl, fa) + "\n";
        res.functions = c.functions;
        res.structured = c.structured;
        res.flat = c.flat;
        res.failed = c.failed;
        res.notes = c.notes;
        if (verify && have_embedded_lua()) {
            try {
                compile_lua(to_bytes(res.source), "=decompiled");
                res.compiles = true;
            } catch (const CompileError& e) {
                res.compile_error = e.what();
            }
        } else {
            res.compiles = !verify;
        }
        return res;
    };
    DecompileResult res = run({});
    if (res.compiles || !verify || !have_embedded_lua()) return res;
    std::vector<const Proto*> all;
    for (auto& fp : chunk.functions()) all.push_back(fp.second);
    if (all.size() <= 64) {
        for (const Proto* f : all) {
            DecompileResult r = run({f});
            if (r.compiles) {
                r.notes.push_back("one function was switched to flat mode due to a compile error: " + res.compile_error);
                return r;
            }
        }
    }
    DecompileResult r = run(std::set<const Proto*>(all.begin(), all.end()));
    if (r.compiles) {
        r.notes.push_back("all functions are in flat mode due to a compile error: " + res.compile_error);
        return r;
    }
    return res;
}

DecompileResult decompile_function(const LuaChunk& chunk, const std::string& path) {
    DecompileResult res;
    Proto* f = chunk.find(path);
    Chunk c(chunk);
    std::vector<std::string> names;
    for (size_t i = 0; i < f->upvals.size(); i++) {
        if (i < f->upnames.size() && f->upnames[i] && is_ident(to_string(*f->upnames[i]))) names.push_back(to_string(*f->upnames[i]));
        else names.push_back("U" + std::to_string(i));
    }
    FD fd(c, f, names, path == "main", 0);
    bool fl = false, fa = false;
    res.source = fd.decompile(fl, fa) + "\n";
    res.functions = c.functions;
    res.structured = c.structured;
    res.flat = c.flat;
    res.failed = c.failed;
    res.notes = c.notes;
    return res;
}

}
}
