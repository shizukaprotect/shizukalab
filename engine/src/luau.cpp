// ShizukaProtect - Luau source to standard Lua. See luau.hpp.
//
// A lexer and a recursive-descent parser that writes the program back out as it reads it. Each
// token keeps the white space and comments in front of it, so untouched code is copied verbatim
// and a dropped construct leaves its line breaks behind.
#include "luau.hpp"
#include "luau_library.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <stdexcept>

namespace shz {

namespace {

struct PortError : std::runtime_error {
    PortError(int line, const std::string& msg) : std::runtime_error("line " + std::to_string(line) + ": " + msg) {}
};

enum class Tok { Name, Keyword, Number, String, Interp, Op, End };

struct Token;
struct Piece {  // one part of an interpolated string: literal text, then an expression
    std::string text;
    std::vector<Token> code;
};
struct Token {
    Tok kind = Tok::End;
    std::string lead, text;
    int line = 1;
    std::vector<Piece> pieces;
};

const std::set<std::string> kKeywords = {
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local",
    "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};

bool isAlpha(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// ---------------------------------------------------------------------------------- lexer

class Lexer {
public:
    explicit Lexer(const std::string& s) : s_(s), pos_(0), line_(1) {}

    // Reads up to the end of the text or, inside an interpolated string, to the closing brace.
    std::vector<Token> run(bool nested) {
        // An error abandons the lexer, so only a normal return has to restore the counter.
        if (++depth_ > 100) throw PortError(line_, "strings are nested too deeply");
        std::vector<Token> out;
        int braces = 0;
        for (;;) {
            Token t = next();
            if (t.kind == Tok::End) {
                if (nested) throw PortError(line_, "unfinished interpolated string");
                out.push_back(t);
                break;
            }
            if (nested && t.kind == Tok::Op) {
                if (t.text == "{") braces++;
                if (t.text == "}" && braces-- == 0) {
                    t.kind = Tok::End;
                    t.text.clear();
                    out.push_back(t);
                    break;
                }
            }
            out.push_back(std::move(t));
        }
        depth_--;
        return out;
    }

    // Every name in the source, so that generated ones can stay clear of them.
    const std::set<std::string>& names() const { return names_; }
    // Whether a number was written in a way that only Luau knows.
    bool isLuau() const { return luau_; }

private:
    const std::string& s_;
    size_t pos_;
    int line_;
    int depth_ = 0;  // interpolated strings around the current one
    std::set<std::string> names_;
    bool luau_ = false;

    char at(size_t i) const { return i < s_.size() ? s_[i] : '\0'; }

    std::string take(size_t end) {
        std::string t = s_.substr(pos_, end - pos_);
        for (char c : t) line_ += c == '\n';
        pos_ = end;
        return t;
    }

    // End of a [[...]] / [=[...]=] that starts at i, or 0 if there is none there.
    size_t longBracket(size_t i) const {
        size_t j = i + 1;
        while (at(j) == '=') j++;
        if (at(i) != '[' || at(j) != '[') return 0;
        std::string close = "]" + std::string(j - i - 1, '=') + "]";
        size_t e = s_.find(close, j + 1);
        if (e == std::string::npos) throw PortError(line_, "unfinished long string or comment");
        return e + close.size();
    }

    std::string lead() {
        size_t i = pos_;
        for (;;) {
            if (i < s_.size() && isSpace(s_[i])) i++;
            else if (at(i) == '-' && at(i + 1) == '-') {
                size_t e = longBracket(i + 2);
                if (!e) e = s_.find('\n', i);
                i = e == std::string::npos ? s_.size() : e;
            } else break;
        }
        return take(i);
    }

    Token next() {
        Token t;
        t.lead = lead();
        t.line = line_;
        if (pos_ >= s_.size()) return t;
        char c = s_[pos_];
        if (isAlpha(c)) {
            size_t e = pos_;
            while (e < s_.size() && (isAlpha(s_[e]) || isDigit(s_[e]))) e++;
            t.text = take(e);
            t.kind = kKeywords.count(t.text) ? Tok::Keyword : Tok::Name;
            if (t.kind == Tok::Name) names_.insert(t.text);
        } else if (isDigit(c) || (c == '.' && isDigit(at(pos_ + 1)))) {
            t.kind = Tok::Number;
            t.text = number(t.line);
        } else if (c == '"' || c == '\'') {
            t.kind = Tok::String;
            t.text = quoted(c);
        } else if (c == '`') {
            t.kind = Tok::Interp;
            interpolated(t);
        } else if (size_t e = longBracket(pos_)) {
            t.kind = Tok::String;
            t.text = take(e);
        } else {
            t.kind = Tok::Op;
            t.text = op();
        }
        return t;
    }

    std::string op() {
        // ">>" is never one token: Luau has no shifts, and Array<Array<T>> ends that way.
        static const char* kOps[] = {"...", "..=", "//=", "::", "->", "==", "~=", "<=", ">=", "..", "+=", "-=", "*=", "/=", "%=", "^=", "//"};
        for (const char* o : kOps)
            if (s_.compare(pos_, std::char_traits<char>::length(o), o) == 0) return take(pos_ + std::char_traits<char>::length(o));
        char c = s_[pos_];
        if (std::string("+-*/%^#<>=(){}[];:,.?|&~@").find(c) == std::string::npos) {
            char code[8];
            std::snprintf(code, sizeof code, "\\x%02X", (unsigned char)c);
            throw PortError(line_, "unexpected character " + (c > ' ' && c < 127 ? "'" + std::string(1, c) + "'" : std::string(code)));
        }
        return take(pos_ + 1);
    }

    std::string number(int line) {
        size_t e = pos_;
        bool hex = at(e) == '0' && (at(e + 1) == 'x' || at(e + 1) == 'X');
        bool bin = at(e) == '0' && (at(e + 1) == 'b' || at(e + 1) == 'B');
        while (e < s_.size()) {
            char c = s_[e], prev = e > pos_ ? s_[e - 1] : '\0';
            bool exponent = !hex && !bin && (prev == 'e' || prev == 'E') && (c == '+' || c == '-');
            if (!(isAlpha(c) || isDigit(c) || exponent || (c == '.' && at(e + 1) != '.'))) break;
            e++;
        }
        std::string text;
        for (char c : take(e))
            if (c != '_') text += c;
            else luau_ = true;
        if (!bin) return text;
        luau_ = true;
        uint64_t v = 0;
        if (text.size() < 3 || text.size() > 66) throw PortError(line, "malformed binary number");
        for (char c : text.substr(2)) {
            if (c != '0' && c != '1') throw PortError(line, "malformed binary number");
            v = v << 1 | uint64_t(c - '0');
        }
        char buf[40];
        // Luau's number is a double. From 2^63 on, Lua would read the hex form as a negative integer.
        if (v >> 63) std::snprintf(buf, sizeof buf, "%.17g", double(v));
        else std::snprintf(buf, sizeof buf, "0x%llX", (unsigned long long)v);
        return buf;
    }

    // Reads one backslash escape. Lua rejects the escapes it does not know, where Luau takes the
    // character as it is.
    std::string escape() {
        char d = at(pos_ + 1);
        if (pos_ + 1 >= s_.size()) throw PortError(line_, "unfinished string");
        if (d == 'u' && at(pos_ + 2) == '{') {
            size_t e = pos_ + 3;
            while (e < pos_ + 16 && at(e) != '}') e++;
            if (at(e) != '}') throw PortError(line_, "malformed \\u{...} escape");
            return take(e + 1);
        }
        std::string text = take(pos_ + (d == '\r' && at(pos_ + 2) == '\n' ? 3 : 2));
        if (d == 'z') {
            size_t e = pos_;
            while (e < s_.size() && isSpace(s_[e])) e++;
            return text + take(e);
        }
        if (isDigit(d) || std::string("abfnrtvxu\\\"'\r\n").find(d) != std::string::npos) return text;
        return std::string(1, d);
    }

    std::string quoted(char q) {
        std::string out = take(pos_ + 1);
        for (;;) {
            if (pos_ >= s_.size() || s_[pos_] == '\n') throw PortError(line_, "unfinished string");
            if (s_[pos_] == q) return out + take(pos_ + 1);
            if (s_[pos_] == '\\') {
                out += escape();
                continue;
            }
            size_t e = pos_;
            while (e < s_.size() && s_[e] != q && s_[e] != '\\' && s_[e] != '\n') e++;
            out += take(e);
        }
    }

    // `a {x} b` : the text parts become the inside of a "..." literal.
    void interpolated(Token& t) {
        take(pos_ + 1);
        Piece piece;
        for (;;) {
            char c = at(pos_);
            if (pos_ >= s_.size() || c == '\n') throw PortError(line_, "unfinished interpolated string");
            if (c == '`') {
                take(pos_ + 1);
                t.pieces.push_back(piece);
                return;
            }
            if (c == '{') {
                if (at(pos_ + 1) == '{') throw PortError(line_, "'{{' is not allowed in an interpolated string");
                take(pos_ + 1);
                piece.code = run(true);
                t.pieces.push_back(piece);
                piece = Piece();
            } else if (c == '\\') {
                piece.text += escape();
            } else {
                piece.text += c == '"' ? "\\\"" : c == '\r' ? "\\r" : std::string(1, c);
                take(pos_ + 1);
            }
        }
    }
};

// ---------------------------------------------------------------------------------- parser

struct Expr {
    enum Kind { Name, Index, Call, Paren, Truthy, Other } kind = Other;
    std::string lead, text;
    size_t object = 0;        // for Index: how much of the text is the "a" of a.b or a[i]
    std::string again;        // the text without white space and comments, if it may be evaluated twice
    std::string library;      // the library name it is: "table.create", "unpack"
    bool multi = false;       // may yield several values
    std::string all() const { return lead + text; }
};

struct Loop {
    int id;
    bool continued = false;
};

struct Scope {
    std::map<std::string, std::string> names;  // the global a name stands for, as in local f = f, or ""
    bool gone = false;                  // the condition of the repeat loop around it cannot see it
};

class Porter {
public:
    // `own` holds library names that the source replaces somewhere; null leaves the library alone.
    Porter(std::vector<Token> toks, const std::set<std::string>& used, const std::set<std::string>* own, std::vector<PortNote>& notes)
        : toks_(std::move(toks)), used_(used), own_(own), notes_(notes) {
        for (size_t i = 0; i + 1 < toks_.size(); i++) {
            if (toks_[i].kind != Tok::Name || toks_[i].text != "split") continue;
            size_t head = i;
            while (head >= 2 && (isOp(toks_[head - 1], ".") || isOp(toks_[head - 1], ":")) && toks_[head - 2].kind == Tok::Name) head -= 2;
            if (isOp(toks_[i + 1], "=") || (head > 0 && toks_[head - 1].text == "function")) ownSplit_ = true;
        }
    }

    std::string program() {
        std::string lead = takeLead(), out = block();
        if (cur().kind != Tok::End) unexpected();
        std::string added = standInCode(standIns_);
        // On the line of the first statement: comments at the top stay there, and no line moves.
        return lead + added + (added.empty() ? "" : " ") + out + cur().lead;
    }

    // Library names that the source assigns to, wherever that is.
    const std::set<std::string>& replaced() const { return replaced_; }
    bool usesLibrary() const { return !standIns_.empty() || !noted_.empty(); }
    // Whether the source has syntax that only Luau has.
    bool isLuau() const { return rewrites_ > members_; }
    std::vector<std::string> standIns() const {
        std::vector<std::string> out;
        for (const auto& s : standIns_) out.push_back(s.first);
        return out;
    }

private:
    std::vector<Token> toks_;
    size_t pos_ = 0;
    const std::set<std::string>& used_;
    const std::set<std::string>* own_;
    std::vector<PortNote>& notes_;
    std::map<std::string, std::string> standIns_;  // library name -> local that stands in for it
    std::set<std::string> replaced_, noted_;
    bool ownSplit_ = false;  // the source defines a "split" of its own
    std::vector<Loop*> loops_{nullptr};       // innermost loop of the current function
    std::vector<Scope> scopes_{Scope()};      // globals the source sets, then each open block
    int nextId_ = 1;
    int depth_ = 0;
    size_t varargs_ = 0;  // how many "..." were written so far
    size_t rewrites_ = 0;  // how many places were changed so far
    size_t members_ = 0;   // those of them where only a library name was

    // Deep nesting must end in an error, not in a stack overflow.
    struct Deeper {
        Porter& p;
        explicit Deeper(Porter& owner) : p(owner) {
            if (++p.depth_ > 600) throw PortError(p.cur().line, "code is nested too deeply");
        }
        ~Deeper() { p.depth_--; }
    };

    const Token& cur() const { return toks_[pos_]; }
    const Token& peek(size_t n = 1) const { return toks_[std::min(pos_ + n, toks_.size() - 1)]; }
    static bool isOp(const Token& t, const char* s) { return t.kind == Tok::Op && t.text == s; }
    bool op(const char* s) const { return isOp(cur(), s); }
    bool kw(const char* s) const { return cur().kind == Tok::Keyword && cur().text == s; }
    bool word(const char* s) const { return cur().kind == Tok::Name && cur().text == s; }

    [[noreturn]] void unexpected() const {
        throw PortError(cur().line, cur().kind == Tok::End ? "unexpected end of the code" : "unexpected '" + cur().text + "'");
    }

    std::string take() {
        std::string s = cur().lead + cur().text;
        if (pos_ + 1 < toks_.size()) pos_++;
        return s;
    }
    std::string expectOp(const char* s) {
        if (!op(s)) unexpected();
        return take();
    }
    std::string expectKw(const char* s) {
        if (!kw(s)) unexpected();
        return take();
    }
    std::string name() {
        if (cur().kind != Tok::Name) unexpected();
        return take();
    }
    void note(int line, const std::string& msg) { notes_.push_back({line, msg}); }

    // The line that the white space in front of the current token starts on.
    int here() const { return cur().line - int(std::count(cur().lead.begin(), cur().lead.end(), '\n')); }
    // What is left of the code since line `from` once it is dropped: its line breaks, or a space
    // where the words around it would run together.
    std::string dropped(int from) {
        rewrites_++;
        std::string out(size_t(std::max(0, here() - from)), '\n');
        bool sticks = cur().kind == Tok::Name || cur().kind == Tok::Keyword || cur().kind == Tok::Number || op("..");
        return out.empty() && cur().lead.empty() && sticks ? " " : out;
    }
    std::string takeLead() {
        std::string lead;
        lead.swap(toks_[pos_].lead);
        return lead;
    }
    // White space worth keeping when code is moved onto one line.
    static std::string gap(const std::string& lead) {
        return lead.find('\n') == std::string::npos && lead.find("--") == std::string::npos ? "" : lead;
    }

    // ------------------------------------------------------------------ names

    std::string fresh(const std::string& base) const {
        std::string name = base;
        for (int n = 2; used_.count(name); n++) name = base + std::to_string(n);
        return name;
    }
    void declare(const std::string& name, const std::string& global = "") { scopes_.back().names[name] = global; }
    const Scope* resolve(const std::string& name) const {
        for (size_t i = scopes_.size(); i-- > 0;)
            if (scopes_[i].names.count(name)) return &scopes_[i];
        return nullptr;
    }
    // The generated code calls tostring and pairs, which the source may have replaced.
    void needs(const std::string& name, int line) {
        const Scope* s = resolve(name);
        if (s && s->names.at(name) != name) note(line, "the code added here calls " + name + ", which this source redefines");
    }

    // ------------------------------------------------------------------ library

    // The global that a name in the source stands for, or "".
    std::string standsFor(const std::string& name) const {
        if (own_ && own_->count(name)) return "";
        const Scope* s = resolve(name);
        return s ? s->names.at(name) : name;
    }
    void noteLibrary(const std::string& library) {
        std::string text = libraryNote(library);
        if (!text.empty() && noted_.insert(library).second) note(cur().line, text);
    }
    // The local that stands in for a library name, or "" if the name stays as it is.
    std::string standInFor(const std::string& library) {
        if (!own_ || own_->count(library)) return "";
        noteLibrary(library);
        if (!hasStandIn(library)) return "";
        std::string& local = standIns_[library];
        if (local.empty()) {
            local = library;
            size_t dot = local.find('.');
            if (dot != std::string::npos) {
                local[dot] = '_';
                local = fresh(local);
            }
        }
        return local;
    }
    // table.unpack or unpack, unpack or table.unpack: works in Lua as it is.
    bool eitherUnpack() const {
        if (pos_ >= 2 && toks_[pos_ - 1].text == "or" && toks_[pos_ - 2].text == "unpack") return true;
        return peek().text == "or" && peek(2).text == "table";
    }
    // Called on a name that begins an expression, before it is taken.
    void libraryName(Expr& e) {
        std::string global = standsFor(cur().text);
        if (global == "bit32" && own_ && !isOp(peek(), ".") && peek().text != "or") noteLibrary(global);
        if (cur().text != global || !hasStandIn(global)) return;
        e.library = global;
        if (global != "unpack" || !eitherUnpack()) standInFor(global);
    }
    // Called on the dot after the name of a library. True if a local took the place of both.
    bool libraryMember(Expr& e) {
        if (e.kind != Expr::Name || peek().kind != Tok::Name) return false;
        std::string global = standsFor(e.text);
        if (global.empty()) return false;
        e.library = global + "." + peek().text;
        std::string local = standInFor(e.library);
        if (local.empty()) return false;
        rewrites_++;
        members_++;
        e.text = e.again = local;
        e.text += takeLead();  // white space and comments around the dot
        take();
        e.text += takeLead();
        take();
        return true;
    }
    void replaces(const Expr& target) {
        if (!target.library.empty()) replaced_.insert(target.library);
        if (target.kind == Expr::Name) assigned(target.again);
    }

    // ------------------------------------------------------------------ types, read and dropped

    void skipBalanced(const char* open, const char* close) {
        int level = 0;
        do {
            if (cur().kind == Tok::End) unexpected();
            if (op(open)) level++;
            else if (op(close)) level--;
            take();
        } while (level > 0);
    }

    // <...>, where the last '>' may be glued to the '=' that follows it.
    void skipGenerics() {
        int level = 0;
        do {
            if (cur().kind == Tok::End) unexpected();
            if (op("(")) { skipBalanced("(", ")"); continue; }
            if (op("{")) { skipBalanced("{", "}"); continue; }
            if (op("<")) level++;
            else if (op(">")) level--;
            else if (op(">=") && level == 1) {
                toks_[pos_].text = "=";
                toks_[pos_].lead.clear();
                return;
            }
            take();
        } while (level > 0);
    }

    void simpleType() {
        Deeper guard(*this);
        if (op("<")) {
            skipGenerics();
            if (!op("(")) unexpected();
        }
        if (op("(")) {
            skipBalanced("(", ")");
            if (op("->")) {
                take();
                type();
            }
        } else if (op("{")) {
            skipBalanced("{", "}");
        } else if (op("...")) {
            take();
            type();
        } else if (cur().kind == Tok::String || kw("nil") || kw("true") || kw("false")) {
            take();
        } else if (word("typeof") && isOp(peek(), "(")) {
            take();
            skipBalanced("(", ")");
        } else {
            name();
            if (op(".")) {
                take();
                name();
            }
            if (op("<")) skipGenerics();
            if (op("...")) take();
        }
    }

    void type() {
        Deeper guard(*this);
        if (op("|") || op("&")) take();
        for (;;) {
            simpleType();
            while (op("?")) take();
            if (!op("|") && !op("&")) return;
            take();
        }
    }

    std::string annotation() {
        if (!op(":")) return "";
        int from = here();
        take();
        type();
        return dropped(from);
    }

    std::string generics() {
        if (!op("<")) return "";
        int from = here();
        skipGenerics();
        return dropped(from);
    }

    // ------------------------------------------------------------------ expressions

    // The expression of an interpolated string is read by the same parser over other tokens. An
    // error leaves the tokens swapped, which is fine: it ends the whole port.
    Expr nested(std::vector<Token>& code) {
        size_t at = pos_;
        code.swap(toks_);
        pos_ = 0;
        Expr e = expr();
        if (cur().kind != Tok::End) unexpected();
        e.text += gap(cur().lead);
        code.swap(toks_);
        pos_ = at;
        return e;
    }

    static std::string spaced(const std::string& s) { return !s.empty() && isSpace(s[0]) ? s : " " + s; }
    static std::string bracketed(const Expr& e) { return spaced(e.lead) + "(" + e.text + ")"; }
    // e as an operand of a new operator.
    static std::string operandText(const Expr& e) { return e.kind == Expr::Other ? bracketed(e) : spaced(e.all()); }
    static std::string returned(const Expr& e) { return " return" + (e.multi ? bracketed(e) : spaced(e.all())); }

    Expr interpolated() {
        rewrites_++;
        int line = cur().line;
        std::vector<Piece> pieces = std::move(toks_[pos_].pieces);
        Expr e;
        e.lead = takeLead();
        e.kind = Expr::Truthy;
        take();
        if (pieces.size() == 1) {
            e.text = "\"" + pieces[0].text + "\"";
            return e;
        }
        needs("tostring", line);
        std::string out;
        for (Piece& p : pieces) {
            if (!p.text.empty()) out += (out.empty() ? "\"" : " .. \"") + p.text + "\"";
            if (p.code.empty()) continue;
            Expr inner = nested(p.code);
            // tostring(f()) fails if f gives nothing: brackets make it one value.
            out += (out.empty() ? "tostring(" : " .. tostring(") + (inner.multi ? inner.lead + "(" + inner.text + ")" : inner.all()) + ")";
        }
        e.text = "(" + out + ")";
        return e;
    }

    // if a then b else c
    Expr conditional() {
        rewrites_++;
        Expr e;
        e.lead = takeLead();
        size_t varargsBefore = varargs_;
        // "a and b or c" gives the same as long as b counts as true; otherwise it takes a function.
        bool asLogic = true;
        std::string logic, code = "if";
        for (;;) {
            take();
            Expr cond = expr();
            if (!kw("then")) unexpected();
            std::string before = spaced(takeLead());
            take();
            Expr value = expr();
            asLogic = asLogic && value.kind == Expr::Truthy;
            logic += operandText(cond) + before + "and" + operandText(value);
            code += spaced(cond.all()) + before + "then" + returned(value);
            if (!kw("elseif") && !kw("else")) unexpected();
            before = spaced(takeLead());
            logic += before + "or";
            code += before + cur().text;
            if (kw("elseif")) continue;
            take();
            Expr last = expr();
            logic += operandText(last);
            code += returned(last) + " end";
            e.kind = asLogic && last.kind == Expr::Truthy ? Expr::Truthy : Expr::Paren;
            break;
        }
        const char* pass = varargs_ != varargsBefore ? "..." : "";
        e.text = asLogic ? "(" + logic.substr(logic[0] == ' ') + ")" : std::string("(function(") + pass + ") " + code + " end)(" + pass + ")";
        return e;
    }

    std::string table() {
        std::string out = take();
        while (!op("}")) {
            if (op("[")) {
                out += take();
                out += expr().all();
                out += expectOp("]");
                out += expectOp("=");
                out += expr().all();
            } else if (cur().kind == Tok::Name && isOp(peek(), "=")) {
                out += take();
                out += take();
                out += expr().all();
            } else {
                out += expr().all();
            }
            if (op(",") || op(";")) out += take();
            else break;
        }
        return out + expectOp("}");
    }

    std::string args() {
        if (cur().kind == Tok::String) return take();
        if (op("{")) return table();
        std::string out = expectOp("(");
        if (!op(")")) out += exprList();
        return out + expectOp(")");
    }

    // f<<T>>(x): how many tokens the types take, or 0. A shift is the same two signs, so the types
    // must follow the name directly and a call must follow them.
    size_t instantiation() const {
        if (!op("<") || !isOp(peek(), "<") || !cur().lead.empty() || !peek().lead.empty()) return 0;
        int level = 0;
        for (size_t n = 0; n < 1000 && peek(n).kind != Tok::End; n++) {
            if (isOp(peek(n), "<")) level++;
            else if (isOp(peek(n), ">") && --level == 0) return isOp(peek(n + 1), "(") && peek(n).lead.empty() ? n + 1 : 0;
        }
        return 0;
    }
    std::string instantiated() {
        size_t skip = instantiation();
        if (!skip) return "";
        int from = here();
        while (skip--) take();
        return dropped(from);
    }

    Expr prefix() {
        Expr e;
        e.lead = takeLead();
        if (op("(")) {
            e.text = take();
            e.text += expr().all();
            e.text += expectOp(")");
            e.kind = Expr::Paren;
        } else {
            int line = cur().line;
            libraryName(e);
            e.text = name();
            e.again = e.text;
            e.kind = Expr::Name;
            const Scope* s = resolve(e.text);
            // Luau refuses this as well: "continue" would jump over the declaration.
            if (s && s->gone)
                throw PortError(line, "the condition of this 'repeat' loop reads the local '" + e.text + "', which a 'continue' may skip");
        }
        for (;;) {
            e.text += instantiated();
            if (op(".") && libraryMember(e)) continue;
            if (op(".") || op("[")) {
                std::string key, again;
                if (op(".")) {
                    key = take();
                    again = "." + cur().text;
                    key += name();
                } else {
                    bool constant = isOp(peek(2), "]") && (peek().kind == Tok::Name || peek().kind == Tok::Number || peek().kind == Tok::String);
                    key = take();
                    if (constant) again = (cur().text[0] == '[' ? "[ " : "[") + cur().text + "]";
                    key += expr().all();
                    key += expectOp("]");
                }
                if (e.kind != Expr::Name || key[0] == '[') e.library.clear();
                e.object = e.text.size();
                e.text += key;
                if (e.again.empty() || again.empty() || again.find('\n') != std::string::npos) e.again.clear();
                else e.again += again;
                e.kind = Expr::Index;
                e.multi = false;
            } else if (op(":") || op("(") || op("{") || cur().kind == Tok::String) {
                if (op(":")) {
                    if (own_ && !ownSplit_ && peek().text == "split" && noted_.insert(":split").second)
                        note(cur().line, "strings have no split method in Lua; if this value is a string, write string.split(value, ...)");
                    e.text += take();
                    e.text += name();
                    e.text += instantiated();
                }
                e.text += args();
                e.kind = Expr::Call;
                e.library.clear();
                e.again.clear();
                e.multi = true;
            } else {
                return e;
            }
        }
    }

    Expr simple() {
        Deeper guard(*this);
        Expr e;
        const Token& t = cur();
        if (t.kind == Tok::Number || t.kind == Tok::String || kw("true")) {
            e.kind = Expr::Truthy;
        } else if (t.kind == Tok::Interp) {
            return interpolated();
        } else if (kw("if")) {
            return conditional();
        } else if (op("{")) {
            e.kind = Expr::Truthy;
            e.lead = takeLead();
            e.text = table();
            return e;
        } else if (kw("function") || op("@")) {
            e.kind = Expr::Truthy;
            e.lead = attributes();
            e.lead += takeLead();
            e.text = expectKw("function");
            e.text += functionBody();
            return e;
        } else if (op("...")) {
            varargs_++;
            e.multi = true;
        } else if (!kw("nil") && !kw("false")) {
            return prefix();
        }
        e.lead = t.lead;
        e.text = t.text;
        take();
        return e;
    }

    Expr operand() {
        Deeper guard(*this);
        if (kw("not") || op("-") || op("#") || op("~")) {
            Expr e;
            e.lead = cur().lead;
            e.text = cur().text;
            take();
            Expr inner = operand();
            e.text += inner.all();
            return e;
        }
        Expr e = simple();
        // x ::name:: is not a cast but a Lua label after the expression.
        if (op("::") && !isOp(peek(2), "::")) {
            int from = here();
            take();
            type();
            // f() :: T is one value, like (f()).
            if (e.multi) {
                e.text = "(" + e.text + ")";
                e.multi = false;
            }
            e.text += dropped(from);
            if (e.kind != Expr::Truthy) e.kind = Expr::Other;
            e.again.clear();
        }
        return e;
    }

    // How many tokens the binary operator here takes, or 0. Lua's bitwise operators are not Luau,
    // but a file may be Lua already.
    int binary() const {
        static const std::set<std::string> kOps = {"+", "-", "*", "/", "//", "%", "^", "..", "==", "~=", "<", "<=", ">", ">=", "&", "|", "~"};
        if (kw("and") || kw("or")) return 1;
        if (cur().kind != Tok::Op || !kOps.count(cur().text)) return 0;
        return (op("<") || op(">")) && isOp(peek(), cur().text.c_str()) && peek().lead.empty() ? 2 : 1;
    }

    Expr expr() {
        Deeper guard(*this);
        Expr e = operand();
        while (int n = binary()) {
            while (n--) e.text += take();
            e.text += operand().all();
            e.kind = Expr::Other;
            e.again.clear();
            e.multi = false;
        }
        return e;
    }

    std::string exprList() {
        std::string out = expr().all();
        while (op(",")) {
            out += take();
            out += expr().all();
        }
        return out;
    }

    // ------------------------------------------------------------------ functions

    // @native and the like. A comment in front of them stays.
    std::string attributes() {
        if (!op("@")) return "";
        std::string lead = takeLead();
        int from = here();
        while (op("@")) {
            take();
            if (op("[")) skipBalanced("[", "]");
            else name();
        }
        return lead + dropped(from);
    }

    std::string functionBody() {
        std::string out = generics();
        out += expectOp("(");
        scopes_.emplace_back();
        while (!op(")")) {
            if (op("...")) {
                out += take();
                out += annotation();
                break;
            }
            declare(cur().text);
            out += name();
            out += annotation();
            if (!op(",")) break;
            out += take();
        }
        out += expectOp(")");
        out += annotation();
        loops_.push_back(nullptr);
        size_t outer = varargs_;     // a "..." in here belongs to this function
        out += block();
        varargs_ = outer;
        loops_.pop_back();
        scopes_.pop_back();
        return out + expectKw("end");
    }

    // ------------------------------------------------------------------ statements

    bool blockEnds() const { return cur().kind == Tok::End || kw("end") || kw("else") || kw("elseif") || kw("until"); }

    // The body of a loop gets a label for "continue" to jump to. An inner block, opened at the
    // first statement that continues, keeps the jump out of the scope of the locals after it and
    // lets the body end in "return". `locals` is for the condition of a repeat loop: what the body
    // declares outside the inner block, then inside.
    std::string block(Loop* loop = nullptr, std::vector<Scope>* locals = nullptr) {
        Deeper guard(*this);
        size_t open = scopes_.size();
        scopes_.emplace_back();
        std::string out;
        while (!blockEnds()) {
            bool last = kw("return") || atContinue(), inner = scopes_.size() > open + 1;
            size_t before = rewrites_;
            std::string lead = takeLead(), code = statement();
            if (loop && loop->continued && !inner) {
                lead = spaced(lead) + "do ";
                scopes_.emplace_back();
            }
            out += lead + code;
            if (op(";")) out += take();
            // Luau ended the statement here; what replaced it might go on as a call.
            else if (op("(") && rewrites_ != before) out += ";";
            if (last && !blockEnds()) unexpected();
        }
        if (locals) locals->assign(scopes_.begin() + long(open), scopes_.end());
        scopes_.resize(open);
        return out;
    }

    std::string loopBody(std::vector<Scope>* locals = nullptr) {
        while (used_.count("continue_" + std::to_string(nextId_))) nextId_++;
        Loop loop{nextId_++};
        loops_.push_back(&loop);
        std::string body = block(&loop, locals);
        loops_.pop_back();
        return loop.continued ? body + closing() + "end ::" + label(loop) + ":: " : body;
    }
    static std::string label(const Loop& l) { return "continue_" + std::to_string(l.id); }

    // A comment at the end of a block sits in front of its closing word. Anything written before
    // that word must come after the comment, so it is moved into the output here.
    std::string closing() {
        std::string lead = takeLead();
        return lead.empty() ? " " : lead;
    }

    std::string doBlock() {
        std::string out = expectKw("do");
        out += loopBody();
        return out + expectKw("end");
    }

    std::string statement() {
        Deeper guard(*this);
        if (op(";")) return "";
        if (op("::")) {  // a Lua label
            std::string out = take();
            out += name();
            return out + expectOp("::");
        }
        if (word("goto") && peek().kind == Tok::Name) {
            std::string out = take();
            return out + name();
        }
        if ((kw("if") || kw("while")) && peek().text == "local") throw PortError(cur().line, "a 'local' in the condition of '" + cur().text + "' is not supported; declare it before");
        if (word("class") && peek().kind == Tok::Name) throw PortError(cur().line, "'class' declarations are not supported");
        if (kw("if")) return ifStatement();
        if (kw("while")) {
            std::string out = take();
            out += expr().all();
            return out + doBlock();
        }
        if (kw("do")) {
            std::string out = take();
            out += block();
            return out + expectKw("end");
        }
        if (kw("for")) return forStatement();
        if (kw("repeat")) return repeatStatement();
        if (kw("function") || op("@")) {
            std::string out = attributes();
            if (kw("local") || atConst()) return out + localStatement();
            out += expectKw("function");
            if (!isOp(peek(), ".") && !isOp(peek(), ":")) assigned(cur().text);
            else if (!isOp(peek(3), ".") && !isOp(peek(3), ":") && !standsFor(cur().text).empty()) replaced_.insert(standsFor(cur().text) + "." + peek(2).text);
            out += name();
            while (op(".") || op(":")) {
                out += take();
                out += name();
            }
            return out + functionBody();
        }
        if (kw("local") || atConst()) return localStatement();
        if (kw("return")) {
            std::string out = take();
            if (!blockEnds() && !op(";")) out += exprList();
            return out;
        }
        if (kw("break")) return take();
        if (atContinue()) {
            if (!loops_.back()) throw PortError(cur().line, "'continue' outside a loop");
            rewrites_++;
            loops_.back()->continued = true;
            std::string out = takeLead() + "goto " + label(*loops_.back());
            take();
            return out;
        }
        if (typeDeclaration()) return dropDeclaration();
        if (word("export") && (peek().kind == Tok::Name || peek().kind == Tok::Keyword))
            throw PortError(cur().line, "'export' of a value has no counterpart in Lua; return it from the module");
        return expressionStatement();
    }

    // const x = 1 and const function f() are locals that the compiler watches over.
    bool atConst() const { return word("const") && (peek().kind == Tok::Name || (peek().kind == Tok::Keyword && peek().text == "function")); }
    bool atContinue() const { return word("continue") && !continuesExpression(peek()); }
    static bool continuesExpression(const Token& t) {
        static const std::set<std::string> kOps = {"=", ",", ".", ":", "(", "[", "{", "+=", "-=", "*=", "/=", "//=", "%=", "^=", "..="};
        return t.kind == Tok::String || t.kind == Tok::Interp || (t.kind == Tok::Op && kOps.count(t.text));
    }

    bool typeDeclaration() const {
        size_t skip = word("export") ? 1 : 0;
        const Token &type = peek(skip), &after = peek(skip + 1);
        return type.kind == Tok::Name && type.text == "type" && (after.kind == Tok::Name || (after.kind == Tok::Keyword && after.text == "function"));
    }

    std::string dropDeclaration() {
        std::string lead = takeLead();
        int from = here();
        if (word("export")) take();
        take();
        if (kw("function")) {
            take();
            name();
            size_t kept = notes_.size();
            auto standIns = standIns_;
            auto noted = noted_;
            functionBody();
            notes_.resize(kept);  // about code that is gone
            standIns_.swap(standIns);
            noted_.swap(noted);
        } else {
            name();
            if (op("<")) skipGenerics();
            expectOp("=");
            type();
        }
        return lead + dropped(from);
    }

    std::string ifStatement() {
        std::string out = take();
        out += expr().all();
        out += expectKw("then");
        out += block();
        while (kw("elseif")) {
            out += take();
            out += expr().all();
            out += expectKw("then");
            out += block();
        }
        if (kw("else")) {
            out += take();
            out += block();
        }
        return out + expectKw("end");
    }

    std::string forStatement() {
        int line = cur().line;
        Scope vars;
        std::string out = take();
        vars.names[cur().text] = "";
        out += name();
        out += annotation();
        if (op("=")) {
            out += take();
            out += exprList();
        } else {
            while (op(",")) {
                out += take();
                vars.names[cur().text] = "";
                out += name();
                out += annotation();
            }
            out += expectKw("in");
            out += iterator(line);
        }
        scopes_.push_back(std::move(vars));
        out += doBlock();
        scopes_.pop_back();
        return out;
    }

    // Luau walks a table given on its own; Lua wants an iterator.
    std::string iterator(int line) {
        bool isTable = op("{");
        std::string callee = calleeName();
        Expr first = expr();
        if (op(",") || first.multi) {
            static const std::set<std::string> kIterators = {"pairs", "ipairs", "gmatch", "wrap", "next", "codes", "lines"};
            if (!op(",") && !kIterators.count(callee))
                note(line, "this loop runs over the result of a call, which must be an iterator; if it is a table, put pairs() around it");
            std::string out = first.all();
            while (op(",")) {
                out += take();
                out += expr().all();
            }
            return out;
        }
        rewrites_++;
        if (!isTable) note(line, "this loop has no iterator, so its value is taken to be a table and pairs() was added; if it is a function, remove pairs()");
        needs("pairs", line);
        return spaced(first.lead) + "pairs(" + first.text + ")";
    }

    // The last name before the arguments of a call such as string.gmatch(...) or s:gmatch(...).
    std::string calleeName() const {
        size_t n = 0;
        while (peek(n).kind == Tok::Name && (isOp(peek(n + 1), ".") || isOp(peek(n + 1), ":"))) n += 2;
        return peek(n).text;
    }

    std::string repeatStatement() {
        std::string out = take();
        std::vector<Scope> locals;
        out += loopBody(&locals);
        if (locals.size() > 1) locals[1].gone = true;
        out += expectKw("until");
        size_t open = scopes_.size();
        scopes_.insert(scopes_.end(), locals.begin(), locals.end());
        out += expr().all();
        scopes_.resize(open);
        return out;
    }

    std::string localStatement() {
        std::string out;
        if (word("const")) {
            rewrites_++;
            out = takeLead() + "local";
            take();
        } else {
            out = take();
        }
        if (kw("function")) {
            out += take();
            declare(cur().text);
            out += name();
            return out + functionBody();
        }
        std::vector<std::string> names;
        for (;;) {
            names.push_back(cur().text);
            out += name();
            if (op("<")) {  // Lua's <const> and <close>
                out += take();
                out += name();
                out += expectOp(">");
            }
            out += annotation();
            if (!op(",")) break;
            out += take();
        }
        std::vector<std::string> globals;  // what each value stands for
        if (op("=")) {
            do {
                out += take();
                size_t notes = notes_.size();
                Expr value = expr();
                out += value.all();
                bool alias = value.kind == Expr::Name;
                if (alias && notes_.size() > notes && noted_.erase("bit32")) notes_.resize(notes);  // the new name is followed
                globals.push_back(alias ? standsFor(value.again) : "");
            } while (op(","));
        }
        globals.resize(std::max(globals.size(), names.size()));
        for (size_t i = 0; i < names.size(); i++) declare(names[i], globals[i]);
        return out;
    }
    void assigned(const std::string& name) {
        if (!standsFor(name).empty()) replaced_.insert(name);
        if (!resolve(name)) scopes_.front().names[name] = "";
    }

    std::string expressionStatement() {
        Expr target = prefix();
        static const std::set<std::string> kCompound = {"+=", "-=", "*=", "/=", "//=", "%=", "^=", "..="};
        if (cur().kind == Tok::Op && kCompound.count(cur().text)) return compound(target);
        if (op("=") || op(",")) {
            replaces(target);
            std::string out = target.all();
            while (op(",")) {
                out += take();
                Expr next = prefix();
                replaces(next);
                out += next.all();
            }
            out += expectOp("=");
            return out + exprList();
        }
        if (target.kind != Expr::Call) unexpected();
        return target.all();
    }

    std::string compound(const Expr& target) {
        if (target.kind != Expr::Name && target.kind != Expr::Index) unexpected();
        replaces(target);
        rewrites_++;
        std::string before = spaced(cur().lead), oper = cur().text;
        oper.pop_back();
        take();
        std::string value = " " + oper + operandText(expr());
        if (!target.again.empty()) return target.all() + before + "= " + target.again + value;
        // f().n += 1 calls f once, so its result is kept.
        std::string object = fresh("lhs_"), key = fresh("key_"), index = target.text.substr(target.object), place = object + index;
        std::string out = target.lead + "do local " + object + " = " + target.text.substr(0, target.object);
        if (index[0] == '[') {
            out += "; local " + key + " =" + spaced(index.substr(1, index.size() - 2));
            place = object + "[" + key + "]";
        }
        return out + "; " + place + before + "= " + place + value + " end";
    }
};

}  // namespace

bool portLuau(const std::string& src, std::string& out, std::vector<PortNote>& notes, std::string& err,
              Library library, LibraryUse* use) {
    LibraryUse found;
    try {
        std::set<std::string> own;
        for (;;) {
            notes.clear();
            Lexer lexer(src);
            std::vector<Token> toks = lexer.run(false);
            Porter porter(std::move(toks), lexer.names(), library == Library::Keep ? nullptr : &own, notes);
            out = porter.program();
            if (library == Library::Keep) break;
            found.added = porter.standIns();
            // A function may use a name that is only replaced further down, so what the source
            // replaces is known at the end. The second time round those names are left alone.
            size_t known = own.size();
            if (porter.usesLibrary()) own.insert(porter.replaced().begin(), porter.replaced().end());
            if (own.size() != known) continue;
            if (library == Library::Add || !porter.usesLibrary() || lexer.isLuau() || porter.isLuau()) break;
            library = Library::Keep;
            found.held.swap(found.added);
        }
        if (!found.held.empty()) {
            std::string names;
            for (const std::string& h : found.held) names += (names.empty() ? "" : ", ") + h;
            notes.insert(notes.begin(), {1, "not in Lua 5.3 or 5.4: " + names + ". Nothing was added for them, because the rest of this source is plain Lua"});
        }
        if (use) *use = found;
        return true;
    } catch (const PortError& e) {
        err = e.what();
        return false;
    }
}

}  // namespace shz
