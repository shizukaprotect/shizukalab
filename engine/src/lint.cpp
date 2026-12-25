// ShizukaProtect - structural checks for Lua source. See lint.hpp.
//
// A recursive-descent parser over the grammar of Lua 5.1 to 5.4 that checks each construct as it
// closes it. Expressions are kept only until their statement ends, so memory follows nesting and
// not the size of the file.
#include "lint.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace shz {

namespace {

struct SyntaxError : std::runtime_error {
    SyntaxError() : std::runtime_error("syntax") {}
};

// ---------------------------------------------------------------------------------- lexer

enum class Tok { Name, Keyword, Number, String, Op, End };

struct Token {
    Tok kind = Tok::End;
    std::string text;  // a string's value, not its spelling
    double number = 0;
    int line = 1;
};

bool isAlpha(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

class Lexer {
public:
    explicit Lexer(const std::string& s) : s_(s) {}

    Token next() {
        skipSpace();
        Token t;
        t.line = line_;
        if (pos_ >= s_.size()) return t;
        char c = s_[pos_];
        if (isAlpha(c)) {
            static const std::set<std::string> kKeywords = {
                "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local",
                "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
            size_t from = pos_;
            while (isAlpha(at(pos_)) || isDigit(at(pos_))) pos_++;
            t.text = s_.substr(from, pos_ - from);
            t.kind = kKeywords.count(t.text) ? Tok::Keyword : Tok::Name;
        } else if (isDigit(c) || (c == '.' && isDigit(at(pos_ + 1)))) {
            number(t);
        } else if (c == '"' || c == '\'') {
            quoted(t);
        } else if (c == '[' && longBracket(t.text)) {
            t.kind = Tok::String;
        } else {
            static const char* kOps[] = {"...", "..", "==", "~=", "<=", ">=", "//", "<<", ">>", "::"};
            t.kind = Tok::Op;
            for (const char* o : kOps)
                if (s_.compare(pos_, std::char_traits<char>::length(o), o) == 0) {
                    t.text = o;
                    break;
                }
            if (t.text.empty()) t.text = std::string(1, c);
            if (t.text.size() == 1 && std::string("+-*/%^#&~|<>=(){}[];:,.").find(c) == std::string::npos) throw SyntaxError();
            pos_ += t.text.size();
        }
        return t;
    }

private:
    const std::string& s_;
    size_t pos_ = 0;
    int line_ = 1;

    char at(size_t i) const { return i < s_.size() ? s_[i] : '\0'; }

    // Reads [[...]] or [=[...]=] at the current position into `text`; false if there is none.
    bool longBracket(std::string& text) {
        size_t j = pos_ + 1;
        while (at(j) == '=') j++;
        if (at(pos_) != '[' || at(j) != '[') return false;
        std::string close = "]" + std::string(j - pos_ - 1, '=') + "]";
        size_t e = s_.find(close, j + 1);
        if (e == std::string::npos) throw SyntaxError();
        text = s_.substr(j + 1, e - j - 1);
        for (char c : text) line_ += c == '\n';
        if (!text.empty() && text[0] == '\r') text.erase(0, 1);
        if (!text.empty() && text[0] == '\n') text.erase(0, 1);
        pos_ = e + close.size();
        return true;
    }

    void skipSpace() {
        for (;;) {
            char c = at(pos_);
            if (pos_ < s_.size() && isSpace(c)) {
                line_ += c == '\n';
                pos_++;
            } else if (c == '-' && at(pos_ + 1) == '-') {
                pos_ += 2;
                std::string text;
                if (longBracket(text)) continue;
                while (pos_ < s_.size() && s_[pos_] != '\n') pos_++;
            } else {
                return;
            }
        }
    }

    void number(Token& t) {
        size_t from = pos_;
        bool hex = at(pos_) == '0' && (at(pos_ + 1) == 'x' || at(pos_ + 1) == 'X');
        while (isAlpha(at(pos_)) || isDigit(at(pos_)) || at(pos_) == '.') {
            char c = at(pos_++), sign = at(pos_);
            bool exponent = hex ? c == 'p' || c == 'P' : c == 'e' || c == 'E';
            if (exponent && (sign == '+' || sign == '-')) pos_++;
        }
        t.kind = Tok::Number;
        t.text = s_.substr(from, pos_ - from);
        char* end = nullptr;
        t.number = std::strtod(t.text.c_str(), &end);
        std::string rest = end;
        // LuaJIT marks 64-bit and imaginary numbers with letters; their value is not compared.
        if (rest == "LL" || rest == "ULL" || rest == "ll" || rest == "ull" || rest == "i") t.number = NAN;
        else if (!rest.empty()) throw SyntaxError();
    }

    static int hexDigit(char c) {
        if (isDigit(c)) return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    }

    void quoted(Token& t) {
        t.kind = Tok::String;
        char q = s_[pos_++];
        for (;;) {
            if (pos_ >= s_.size() || s_[pos_] == '\n') throw SyntaxError();
            char c = s_[pos_++];
            if (c == q) return;
            if (c != '\\') {
                t.text += c;
                continue;
            }
            if (pos_ >= s_.size()) throw SyntaxError();
            char d = s_[pos_++];
            static const std::string kFrom = "abfnrtv", kTo = "\a\b\f\n\r\t\v";
            size_t known = kFrom.find(d);
            if (known != std::string::npos) {
                t.text += kTo[known];
            } else if (d == 'x' && hexDigit(at(pos_)) >= 0 && hexDigit(at(pos_ + 1)) >= 0) {
                t.text += char(hexDigit(at(pos_)) * 16 + hexDigit(at(pos_ + 1)));
                pos_ += 2;
            } else if (d == 'z') {
                while (pos_ < s_.size() && isSpace(s_[pos_])) line_ += s_[pos_++] == '\n';
            } else if (isDigit(d)) {
                int v = d - '0';
                for (int i = 0; i < 2 && isDigit(at(pos_)); i++) v = v * 10 + (s_[pos_++] - '0');
                t.text += char(v);
            } else if (d == '\r' || d == '\n') {
                if (d == '\r' && at(pos_) == '\n') pos_++;
                line_++;
                t.text += '\n';
            } else {
                if (d == 'u') t.text += '\\';  // kept as spelled: \u{41} is compared as text
                t.text += d;
            }
        }
    }
};

// ---------------------------------------------------------------------------------- parser

struct Local {
    std::string name;
    int line;
    int scope, statement;
    bool sole;          // the only name its statement declares
    bool read = false;
};

struct Node {
    enum Kind { Nil, True, False, Number, String, Vararg, Function, Name, Index, Call, Method, Paren, Unary, Binary, Table } kind;
    int line;
    std::string text;            // name, string value, operator, or method name
    double number = 0;
    const Local* local = nullptr;
    Node *a = nullptr, *b = nullptr;
    std::vector<Node*> args;
    int chain = -1;              // for and / or: index into chains_
};

// Operands seen so far in a run of the same and / or.
struct Chain {
    std::map<std::string, int> seen;
    int repeated = 0;  // line of a repeat that matters only if another operand follows
};

struct Leave {  // how a statement keeps the next one from running
    bool leaves = false;
    bool switchedOff = false;        // "do return end": put there to disable what follows
    std::string how;
    std::set<std::string> globals;  // true only as long as the source leaves these alone
};

class Checker {
public:
    explicit Checker(const std::string& s) : lexer_(s) {
        cur_ = lexer_.next();
        ahead_ = lexer_.next();
    }

    std::vector<Finding> run() {
        open();
        block();
        close();
        if (cur_.kind != Tok::End) throw SyntaxError();
        std::vector<Finding> out;
        for (Pending& p : found_) {
            bool stands = p.globals.empty() || !ownEnv_;
            for (const std::string& g : p.globals) stands = stands && !replaced_.count(g);
            if (stands) out.push_back(std::move(p.finding));
        }
        return out;
    }

private:
    struct Pending {
        Finding finding;
        std::set<std::string> globals;
    };

    Lexer lexer_;
    Token cur_, ahead_;
    std::deque<Node> nodes_;
    std::deque<Chain> chains_;
    std::vector<Pending> found_;
    std::deque<Local> locals_;                                    // active ones, innermost last
    std::unordered_map<std::string, std::vector<Local*>> byName_;
    std::vector<size_t> scopes_;                                  // locals_.size() when each opened
    std::vector<int> scopeIds_;
    std::vector<int> loops_{0};                                   // 1: something jumps out; 0 at the bottom of a function
    std::set<std::string> replaced_;                              // globals and their fields that the source sets
    bool ownEnv_ = false;
    int nextScope_ = 0, statement_ = 0, depth_ = 0;

    struct Deeper {
        Checker& c;
        explicit Deeper(Checker& owner) : c(owner) {
            if (++c.depth_ > 400) throw SyntaxError();
        }
        ~Deeper() { c.depth_--; }
    };

    void report(int line, bool warn, const char* code, std::string msg, std::set<std::string> globals = {}) {
        if (found_.size() < 1000) found_.push_back({{line, warn, code, std::move(msg)}, std::move(globals)});
    }

    // ------------------------------------------------------------------ tokens

    void advance() {
        cur_ = std::move(ahead_);
        ahead_ = lexer_.next();
    }
    bool op(const char* s) const { return cur_.kind == Tok::Op && cur_.text == s; }
    bool kw(const char* s) const { return cur_.kind == Tok::Keyword && cur_.text == s; }
    bool nextOp(const char* s) const { return ahead_.kind == Tok::Op && ahead_.text == s; }
    bool acceptOp(const char* s) {
        if (!op(s)) return false;
        advance();
        return true;
    }
    void expectOp(const char* s) {
        if (!acceptOp(s)) throw SyntaxError();
    }
    void expectKw(const char* s) {
        if (!kw(s)) throw SyntaxError();
        advance();
    }
    std::string name() {
        if (cur_.kind != Tok::Name) throw SyntaxError();
        std::string s = cur_.text;
        advance();
        return s;
    }

    // ------------------------------------------------------------------ scopes

    void open() {
        scopes_.push_back(locals_.size());
        scopeIds_.push_back(++nextScope_);
    }
    void close() {
        while (locals_.size() > scopes_.back()) {
            byName_[locals_.back().name].pop_back();
            locals_.pop_back();
        }
        scopes_.pop_back();
        scopeIds_.pop_back();
    }
    Local* resolve(const std::string& name) {
        auto it = byName_.find(name);
        return it == byName_.end() || it->second.empty() ? nullptr : it->second.back();
    }
    // `known`: nothing is to be said about this one being unread or taking the place of another.
    void declare(const std::string& name, int line, bool sole, bool known = false) {
        if (name == "_ENV") ownEnv_ = true;
        const Local* old = resolve(name);
        bool lost = old && !known && old->scope == scopeIds_.back() && !old->read && name[0] != '_' && name != "self";
        if (lost && (old->sole || old->statement == statement_))
            report(line, false, "redeclared-local", "'" + name + "' is declared again before the one on line " + std::to_string(old->line) + " was read");
        locals_.push_back({name, line, scopeIds_.back(), statement_, sole, known});
        byName_[name].push_back(&locals_.back());
    }

    // ------------------------------------------------------------------ expressions

    Node* make(Node::Kind kind, int line) {
        nodes_.emplace_back();
        nodes_.back().kind = kind;
        nodes_.back().line = line;
        return &nodes_.back();
    }
    static const Node* bare(const Node* n) {
        while (n->kind == Node::Paren) n = n->a;
        return n;
    }
    static bool isMulti(const Node* n) { return n->kind == Node::Call || n->kind == Node::Method || n->kind == Node::Vararg; }
    static bool isGlobal(const Node* n, const char* name) { return n->kind == Node::Name && !n->local && n->text == name; }
    static bool isLibrary(const Node* n, const char* library, const char* field) {
        return n->kind == Node::Index && isGlobal(n->a, library) && n->b->kind == Node::String && n->b->text == field;
    }
    static bool isLiteral(const Node* n) { return n->kind <= Node::String; }
    static bool isComparison(const std::string& o) { return o == "==" || o == "~=" || o == "<" || o == "<=" || o == ">" || o == ">="; }
    static bool isComparison(const Node* n) { return n->kind == Node::Binary && isComparison(n->text); }

    static bool numberValue(const Node* n, double& v) {
        double sign = 1;
        n = bare(n);
        if (n->kind == Node::Unary && n->text == "-") {
            sign = -1;
            n = bare(n->a);
        }
        v = sign * n->number;
        return n->kind == Node::Number && v == v;
    }

    // Spells out an expression that has no side effects, so that two of them can be compared.
    // Gives "" for calls, new objects and anything long.
    static std::string same(const Node* n) {
        int budget = 200;
        bool variable = false;
        std::string s;
        return spell(n, s, budget, variable) && variable ? s : "";
    }
    static bool spell(const Node* n, std::string& s, int& budget, bool& variable) {
        n = bare(n);
        if (--budget < 0) return false;
        s += char('A' + n->kind);
        switch (n->kind) {
            case Node::Nil: case Node::True: case Node::False:
                return true;
            case Node::Number: case Node::String:
                s += std::to_string(n->text.size()) + ":" + n->text;
                return n->text.size() < 1000;
            case Node::Name:
                variable = true;
                s += n->text + "@" + (n->local ? std::to_string(n->local->statement) + "." + std::to_string(n->local->scope) : "") + ";";
                return true;
            case Node::Index:
                return spell(n->a, s, budget, variable) && spell(n->b, s, budget, variable);
            case Node::Unary:
                s += n->text;
                return spell(n->a, s, budget, variable);
            case Node::Binary:
                s += n->text + " ";
                return spell(n->a, s, budget, variable) && spell(n->b, s, budget, variable);
            default:
                return false;
        }
    }

    // A name or a string as it can be shown in a message.
    static std::string shown(const std::string& s) {
        for (char c : s)
            if (c < 32 || c > 126) return "a string";
        return "'" + (s.size() > 40 ? s.substr(0, 37) + "..." : s) + "'";
    }

    Node* expr(int limit = 0) {
        Deeper guard(*this);
        Node* left;
        int line = cur_.line;
        if (kw("not") || op("-") || op("#") || op("~")) {
            left = make(Node::Unary, line);
            left->text = cur_.text;
            advance();
            left->a = expr(12);
        } else {
            left = simple();
        }
        int lp, rp;
        while (priority(lp, rp) && lp > limit) {
            std::string o = cur_.text;
            line = cur_.line;
            advance();
            left = binary(o, left, expr(rp), line);
        }
        return left;
    }

    bool priority(int& left, int& right) const {
        static const std::map<std::string, std::pair<int, int>> kPriority = {
            {"or", {1, 1}}, {"and", {2, 2}}, {"<", {3, 3}}, {">", {3, 3}}, {"<=", {3, 3}}, {">=", {3, 3}}, {"~=", {3, 3}}, {"==", {3, 3}},
            {"|", {4, 4}}, {"~", {5, 5}}, {"&", {6, 6}}, {"<<", {7, 7}}, {">>", {7, 7}}, {"..", {9, 8}}, {"+", {10, 10}}, {"-", {10, 10}},
            {"*", {11, 11}}, {"/", {11, 11}}, {"//", {11, 11}}, {"%", {11, 11}}, {"^", {14, 13}}};
        if (cur_.kind != Tok::Op && cur_.kind != Tok::Keyword) return false;
        auto it = kPriority.find(cur_.text);
        if (it == kPriority.end()) return false;
        left = it->second.first;
        right = it->second.second;
        return true;
    }

    Node* simple() {
        int line = cur_.line;
        if (cur_.kind == Tok::Number || cur_.kind == Tok::String) {
            Node* n = make(cur_.kind == Tok::Number ? Node::Number : Node::String, line);
            n->text = cur_.text;
            n->number = cur_.number;
            advance();
            return n;
        }
        if (kw("nil") || kw("true") || kw("false") || op("...")) {
            Node* n = make(kw("nil") ? Node::Nil : kw("true") ? Node::True : kw("false") ? Node::False : Node::Vararg, line);
            advance();
            return n;
        }
        if (op("{")) return table();
        if (kw("function")) {
            advance();
            Node* n = make(Node::Function, line);
            functionBody(false);
            return n;
        }
        return prefix(false);
    }

    // `target`: a bare name is about to be assigned, not read.
    Node* prefix(bool target) {
        Node* n;
        int line = cur_.line;
        if (acceptOp("(")) {
            n = make(Node::Paren, line);
            n->a = expr();
            expectOp(")");
        } else {
            n = make(Node::Name, line);
            n->text = name();
            Local* l = resolve(n->text);
            n->local = l;
            if (l && !target) l->read = true;
        }
        for (;;) {
            line = cur_.line;
            if (op(".") || op("[")) {
                Node* index = make(Node::Index, line);
                index->a = n;
                if (acceptOp(".")) {
                    index->b = make(Node::String, line);
                    index->b->text = name();
                } else {
                    advance();
                    index->b = expr();
                    expectOp("]");
                }
                n = index;
            } else if (op(":") || op("(") || op("{") || cur_.kind == Tok::String) {
                bool method = acceptOp(":");
                Node* call = make(method ? Node::Method : Node::Call, line);
                call->a = n;
                if (method) call->text = name();
                args(call);
                checkFormat(call);
                n = call;
            } else {
                return n;
            }
        }
    }

    void args(Node* call) {
        if (cur_.kind == Tok::String || op("{")) {
            call->args.push_back(simple());
            return;
        }
        expectOp("(");
        if (!op(")")) call->args = exprList();
        expectOp(")");
    }

    std::vector<Node*> exprList() {
        std::vector<Node*> out{expr()};
        while (acceptOp(",")) out.push_back(expr());
        return out;
    }

    Node* table() {
        Node* n = make(Node::Table, cur_.line);
        expectOp("{");
        std::map<std::string, int> keys;
        std::vector<std::pair<double, int>> numbers;  // [n] = keys, to be set against the items without a key
        double items = 0;
        while (!op("}")) {
            size_t mark = nodes_.size(), chains = chains_.size();
            Node* key = nullptr;
            int line = cur_.line;
            if (acceptOp("[")) {
                key = expr();
                expectOp("]");
                expectOp("=");
            } else if (cur_.kind == Tok::Name && nextOp("=")) {
                key = make(Node::String, line);
                key->text = name();
                advance();
            }
            if (key) {
                double v;
                std::string id, what;
                if (bare(key)->kind == Node::String) {
                    id = "s" + bare(key)->text;
                    what = "key " + shown(bare(key)->text);
                } else if (numberValue(key, v)) {
                    char buf[40];
                    std::snprintf(buf, sizeof buf, "%.17g", v + 0.0);
                    id = std::string("n") + buf;
                    what = std::string("key ") + buf;
                    numbers.emplace_back(v, line);
                } else {
                    id = same(key);
                    what = "the same key";
                }
                if (!id.empty()) {
                    auto at = keys.emplace(id, line);
                    if (!at.second) report(line, true, "duplicate-key", what + " is already set in this table, on line " + std::to_string(at.first->second));
                }
            } else {
                items++;
            }
            expr();
            nodes_.resize(mark);
            chains_.resize(chains);
            if (!acceptOp(",") && !acceptOp(";")) break;
        }
        expectOp("}");
        for (const auto& k : numbers) {
            if (k.first < 1 || k.first > items || k.first != std::floor(k.first)) continue;
            char buf[40];
            std::snprintf(buf, sizeof buf, "%.17g", k.first);
            report(k.second, true, "duplicate-key", std::string("key ") + buf + " is also taken by an item without a key, which wins");
        }
        return n;
    }

    // ------------------------------------------------------------------ checks on expressions

    Node* binary(const std::string& o, Node* left, Node* right, int line) {
        Node* n = make(Node::Binary, line);
        n->text = o;
        n->a = left;
        n->b = right;
        if (o == "and" || o == "or") checkLogic(n);
        else if (isComparison(o)) checkComparison(n);
        return n;
    }

    void checkLogic(Node* n) {
        const Node *left = bare(n->a), *right = bare(n->b);
        if (n->text == "or" && left->kind == Node::Binary && left->text == "and") {
            const Node* middle = bare(left->b);
            if (middle->kind == Node::Nil || middle->kind == Node::False)
                report(n->line, true, "and-or-falsy", std::string("'x and ") + (middle->kind == Node::Nil ? "nil" : "false") + " or y' always gives y; use an if");
        }
        if (n->a->kind == Node::Binary && n->a->text == n->text) {
            n->chain = n->a->chain;
        } else {
            n->chain = int(chains_.size());
            chains_.emplace_back();
            std::string first = same(left);
            if (!first.empty()) chains_.back().seen[first] = left->line;
        }
        Chain& chain = chains_[size_t(n->chain)];
        if (chain.repeated) {
            repeatedOperand(n, chain.repeated);
            chain.repeated = 0;
        }
        std::string id = same(right);
        if (id.empty()) {
            chain.seen.clear();  // a call may change what the operands before it gave
            return;
        }
        if (chain.seen.emplace(id, right->line).second) return;
        // "a and a.b and a" gives a at the end, which is meant.
        bool adjacent = n->a->chain < 0 || same(n->a->b) == id;
        if (n->text == "or" || adjacent || isComparison(right)) repeatedOperand(n, right->line);
        else chain.repeated = right->line;
    }
    void repeatedOperand(const Node* n, int line) {
        report(line, true, "identical-operands", "this operand appears twice in the same '" + n->text + "' chain");
    }

    // The type a value is bound to have, or "".
    static std::string fixedType(const Node* n) {
        n = bare(n);
        double v;
        switch (n->kind) {
            case Node::Nil: return "nil";
            case Node::True: case Node::False: return "boolean";
            case Node::String: return "string";
            case Node::Number: return "number";
            case Node::Table: return "table";
            case Node::Function: return "function";
            case Node::Unary: return n->text == "not" ? "boolean" : n->text == "#" || numberValue(n, v) ? "number" : "";
            default: return isComparison(n) ? "boolean" : "";
        }
    }

    void checkComparison(Node* n) {
        const std::string& o = n->text;
        const Node *left = bare(n->a), *right = bare(n->b);
        bool equality = o == "==" || o == "~=";
        std::string lt = fixedType(left), rt = fixedType(right);
        if (n->a->kind == Node::Unary && n->a->text == "not" && rt != "boolean") {
            std::string hint = o == "==" ? "write a ~= b" : o == "~=" ? "write a == b" : "put brackets around the comparison";
            report(n->line, true, "not-precedence", "'not a " + o + " b' means '(not a) " + o + " b'; " + hint);
            return;
        }
        // x ~= x and x == x are how Lua code tests for NaN.
        bool nanTest = equality && (left->kind == Node::Name || (left->kind == Node::Index && o == "~="));
        std::string id = nanTest ? "" : same(left);
        if (!id.empty() && id == same(right)) {
            report(n->line, true, "identical-operands", "both sides of '" + o + "' are the same");
            return;
        }
        if (isLiteral(left) && isLiteral(right)) return;  // written out like this, it is a test or a switch
        if (checkTypeName(n, left, right) || checkTypeName(n, right, left)) return;
        if (!lt.empty() && !rt.empty()) checkTypes(n, lt, rt);
        else if (equality && (lt == "table" || rt == "table")) checkTypes(n, "table", "table");
    }

    static std::string a(const std::string& type) { return type == "nil" ? type : "a " + type; }

    void checkTypes(const Node* n, const std::string& lt, const std::string& rt) {
        const std::string& o = n->text;
        if (o != "==" && o != "~=") {
            if (lt != rt) report(n->line, true, "type-mismatch", "'" + o + "' between " + a(lt) + " and " + a(rt) + " fails when it runs");
            return;
        }
        std::string outcome = o == "==" ? "false" : "true";
        if (lt == "table" && rt == "table") report(n->line, true, "type-mismatch", "a table written here is new, so this is always " + outcome);
        else if (lt != rt) report(n->line, true, "type-mismatch", a(lt) + " is compared with " + a(rt) + ", so this is always " + outcome);
    }

    // type(x) == "int". True if one side is a call of type().
    bool checkTypeName(const Node* n, const Node* call, const Node* other) {
        static const std::set<std::string> kTypes = {"nil", "number", "string", "boolean", "table", "function", "thread", "userdata", "cdata"};
        if (call->kind != Node::Call || !isGlobal(call->a, "type")) return false;
        if (n->text != "==" && n->text != "~=") return true;
        if (other->kind == Node::String) {
            if (!kTypes.count(other->text)) report(n->line, true, "unknown-type-name", "type() never returns " + shown(other->text), {"type"});
        } else if (!fixedType(other).empty()) {
            report(n->line, true, "type-mismatch", "type() returns a string, never " + a(fixedType(other)), {"type"});
        }
        return true;
    }

    // string.format("...", ...) and ("..."):format(...)
    void checkFormat(const Node* call) {
        const Node* text = nullptr;
        size_t first = 0;
        std::set<std::string> globals;
        if (call->kind == Node::Method) {
            if (call->text != "format") return;
            text = bare(call->a);
        } else {
            if (!isLibrary(call->a, "string", "format") || call->args.empty()) return;
            text = bare(call->args[0]);
            first = 1;
            globals = {"string", "string.format"};
        }
        if (text->kind != Node::String) return;
        const std::string& s = text->text;
        size_t wanted = 0;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] != '%') continue;
            size_t from = i++;
            if (i < s.size() && s[i] == '%') continue;
            while (i < s.size() && std::string("-+ #0").find(s[i]) != std::string::npos) i++;
            size_t digits = i;
            while (i < s.size() && isDigit(s[i])) i++;
            bool tooLong = i - digits > 2;
            if (i < s.size() && s[i] == '.') {
                digits = ++i;
                while (i < s.size() && isDigit(s[i])) i++;
                tooLong = tooLong || i - digits > 2;
            }
            // %* is Luau's, and only without flags.
            bool known = i < s.size() && (std::string("cdiouxXaAeEfFgGpqs").find(s[i]) != std::string::npos || (s[i] == '*' && i == from + 1));
            if (!known || tooLong) {
                report(call->line, true, "format-string", i < s.size() ? shown(s.substr(from, i - from + 1)) + " is not a format that string.format knows; a plain % is written %%"
                                                                       : "the format string ends in the middle of a %", globals);
                return;
            }
            wanted++;
        }
        size_t given = call->args.size() - first;
        bool open = given > 0 && isMulti(call->args.back());
        if (given < wanted && !open)
            report(call->line, true, "format-string", "the format string needs " + count(wanted, "value") + " but gets " + std::to_string(given), globals);
        else if (given > wanted + open)
            report(call->line, false, "format-string", "the format string uses " + count(wanted, "value") + " but gets " + std::to_string(given), globals);
    }
    static std::string count(size_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

    // ------------------------------------------------------------------ functions and blocks

    void functionBody(bool method) {
        Deeper guard(*this);
        expectOp("(");
        open();
        ++statement_;
        std::set<std::string> params;
        if (method) params.insert("self");
        while (!op(")")) {
            if (acceptOp("...")) break;
            int line = cur_.line;
            std::string p = name();
            bool again = !params.insert(p).second && p[0] != '_';
            if (again) report(line, true, "duplicate-param", "two parameters are called '" + p + "', and only the last one can be reached");
            declare(p, line, !again, again);
            if (!acceptOp(",")) break;
        }
        expectOp(")");
        loops_.push_back(0);
        block();
        loops_.pop_back();
        close();
        expectKw("end");
    }

    bool blockEnds() const { return cur_.kind == Tok::End || kw("end") || kw("else") || kw("elseif") || kw("until"); }

    // Reads statements in the scope that is open. Gives the way out if the end is never reached.
    Leave block() {
        Deeper guard(*this);
        Leave leave;
        int count = 0;
        bool told = false, jump = false;
        while (!blockEnds()) {
            if (op("::")) leave = Leave();  // a goto may land here
            // "error(...) return" and the like only please a reader or an older compiler.
            else if (leave.leaves && !told && !kw("return") && !kw("break") && !op(";")) {
                told = true;
                report(cur_.line, true, "unreachable-code", "this never runs: " + leave.how, leave.globals);
            }
            bool semicolon = op(";"), last = kw("return");
            jump = last || kw("break");
            size_t nodes = nodes_.size(), chains = chains_.size();
            Leave now = statement();
            nodes_.resize(nodes);
            chains_.resize(chains);
            if (now.leaves && !leave.leaves) leave = now;
            count += !semicolon;
            acceptOp(";");
            if (last && !blockEnds()) throw SyntaxError();
        }
        leave.switchedOff = count == 1 && jump;
        return leave;
    }
    Leave scopedBlock() {
        open();
        Leave leave = block();
        close();
        return leave;
    }
    // The body of a loop; tells whether something in it jumps out.
    bool loopBody() {
        loops_.push_back(0);
        scopedBlock();
        bool out = loops_.back() != 0;
        loops_.pop_back();
        return out;
    }
    static Leave leaving(const std::string& what, int line, const std::string& does = " comes first", std::set<std::string> globals = {}) {
        Leave l;
        l.leaves = true;
        l.how = what + std::to_string(line) + does;
        l.globals = std::move(globals);
        return l;
    }

    // ------------------------------------------------------------------ statements

    Leave statement() {
        Deeper guard(*this);
        int line = cur_.line;
        ++statement_;
        if (op(";")) return Leave();
        if (acceptOp("::")) {
            name();
            expectOp("::");
            return Leave();
        }
        if (cur_.kind == Tok::Name && cur_.text == "goto" && ahead_.kind == Tok::Name) {
            advance();
            name();
            for (int& l : loops_) l = 1;
            return leaving("the 'goto' on line ", line);
        }
        if (kw("break")) {
            advance();
            loops_.back() = 1;
            return leaving("the 'break' on line ", line);
        }
        if (kw("return")) {
            advance();
            if (!blockEnds() && !op(";")) exprList();
            return leaving("the 'return' on line ", line);
        }
        if (kw("do")) {
            advance();
            Leave leave = scopedBlock();
            expectKw("end");
            return leave.switchedOff ? Leave() : leave;
        }
        if (kw("if")) return ifStatement();
        if (kw("while")) {
            advance();
            const Node* cond = bare(expr());
            bool endless = cond->kind == Node::True || cond->kind == Node::Number;
            expectKw("do");
            bool out = loopBody();
            expectKw("end");
            return endless && !out ? leaving("the loop on line ", line, " never ends") : Leave();
        }
        if (kw("repeat")) {
            advance();
            loops_.push_back(0);
            open();
            block();
            expectKw("until");
            const Node* cond = bare(expr());
            close();
            bool out = loops_.back() != 0;
            loops_.pop_back();
            return cond->kind == Node::False && !out ? leaving("the loop on line ", line, " never ends") : Leave();
        }
        if (kw("for")) return forStatement();
        if (kw("function")) return functionStatement();
        if (kw("local")) return localStatement();
        return expressionStatement();
    }

    Leave ifStatement() {
        int line = cur_.line;
        std::map<std::string, int> seen;
        Leave all = leaving("the 'if' on line ", line, " leaves on every branch");
        do {
            advance();  // if, elseif
            Node* cond = expr();
            std::string id = same(cond);
            if (id.empty()) {
                seen.clear();
            } else {
                auto at = seen.emplace(id, cond->line);
                if (!at.second)
                    report(cond->line, true, "duplicate-condition", "this condition was already tested on line " + std::to_string(at.first->second) + ", so this branch never runs");
            }
            expectKw("then");
            branch(all);
        } while (kw("elseif"));
        if (kw("else")) {
            advance();
            branch(all);
        } else {
            all = Leave();
        }
        expectKw("end");
        return all;
    }
    void branch(Leave& all) {
        Leave one = scopedBlock();
        all.leaves = all.leaves && one.leaves;
        all.globals.insert(one.globals.begin(), one.globals.end());
        if (!all.leaves) all = Leave();
    }

    Leave forStatement() {
        int line = cur_.line;
        advance();
        std::vector<std::pair<std::string, int>> names;
        do {
            names.emplace_back("", cur_.line);
            names.back().first = name();
        } while (acceptOp(","));
        if (acceptOp("=")) {
            if (names.size() != 1) throw SyntaxError();
            std::vector<Node*> range = exprList();
            if (range.size() < 2 || range.size() > 3) throw SyntaxError();
            checkRange(line, range);
        } else {
            expectKw("in");
            exprList();
        }
        expectKw("do");
        open();
        std::set<std::string> seen;
        for (const auto& n : names) {
            bool again = !seen.insert(n.first).second && n.first[0] != '_';
            if (again) report(n.second, true, "duplicate-param", "two variables of this loop are called '" + n.first + "', and only the last one can be reached");
            declare(n.first, n.second, false, true);
        }
        loopBody();
        close();
        expectKw("end");
        return Leave();
    }

    // for i = #t, 1 do
    void checkRange(int line, const std::vector<Node*>& range) {
        double from = 0, to = 0, step = 1;
        if (range.size() == 3 && !numberValue(range[2], step)) return;
        bool fixedFrom = numberValue(range[0], from), fixedTo = numberValue(range[1], to);
        if (step == 0) {
            report(line, true, "loop-range", "a step of 0 never gets anywhere");
        } else if (fixedFrom && fixedTo) {
            if (step > 0 ? from > to : from < to) report(line, true, "loop-range", std::string("this loop never runs: with this step it cannot get ") + (step > 0 ? "down" : "up") + " to its end");
        } else if (isLength(range[0]) && fixedTo && to <= 1 && step > 0) {
            report(line, true, "loop-range", "this loop counts up from a length; to walk backwards it needs a step of -1");
        } else if (fixedFrom && from <= 1 && isLength(range[1]) && step < 0) {
            report(line, true, "loop-range", "this loop counts down towards a length; to walk forwards it needs a positive step");
        }
    }
    static bool isLength(const Node* n) {
        n = bare(n);
        double v;
        if (n->kind == Node::Binary && (n->text == "-" || n->text == "+") && numberValue(n->b, v)) n = bare(n->a);
        return n->kind == Node::Unary && n->text == "#";
    }

    Leave functionStatement() {
        advance();
        std::string head = cur_.text;
        name();
        Local* l = resolve(head);
        if (l && (op(".") || op(":"))) l->read = true;
        std::string path = head;
        bool method = false;
        while (!method && (op(".") || op(":"))) {
            method = op(":");
            advance();
            path += "." + name();
        }
        if (!l) replaced_.insert(path);
        functionBody(method);
        return Leave();
    }

    Leave localStatement() {
        advance();
        int id = statement_, line = cur_.line;
        if (kw("function")) {
            advance();
            line = cur_.line;
            declare(name(), line, true);
            functionBody(false);
            return Leave();
        }
        struct Declared {
            std::string name;
            int line;
            bool attribute;
        };
        std::vector<Declared> names;
        do {
            names.push_back({"", cur_.line, false});
            names.back().name = name();
            if (acceptOp("<")) {
                name();
                expectOp(">");
                names.back().attribute = true;
            }
        } while (acceptOp(","));
        if (acceptOp("=")) {
            std::vector<Node*> values = exprList();
            size_t wanted = names.size();
            while (wanted > 0 && names[wanted - 1].name[0] == '_') wanted--;
            checkCount(line, wanted, values);
        }
        statement_ = id;  // functions among the values have counted on
        for (const Declared& d : names) declare(d.name, d.line, names.size() == 1, d.attribute);
        return Leave();
    }

    // a, b = 1 leaves b without a value. "a, b = nil" says so itself.
    void checkCount(int line, size_t targets, const std::vector<Node*>& values) {
        const Node* last = values.back();
        if (values.size() >= targets || isMulti(last) || last->kind == Node::Nil) return;
        report(line, true, "missing-value", count(targets, "variable") + " but only " + count(values.size(), "value") + ": the rest become nil");
    }

    Leave expressionStatement() {
        int line = cur_.line;
        Node* first = prefix(nextOp("=") || nextOp(","));
        if (!op("=") && !op(",")) {
            if (first->kind != Node::Call && first->kind != Node::Method) throw SyntaxError();
            if (first->kind == Node::Call && isGlobal(first->a, "error")) return leaving("error() on line ", line, " comes first", {"error"});
            if (first->kind == Node::Call && isLibrary(first->a, "os", "exit")) return leaving("os.exit() on line ", line, " comes first", {"os", "os.exit"});
            return Leave();
        }
        size_t targets = 1;
        assigned(first);
        while (acceptOp(",")) {
            assigned(prefix(nextOp("=") || nextOp(",")));
            targets++;
        }
        expectOp("=");
        checkCount(line, targets, exprList());
        return Leave();
    }
    void assigned(const Node* n) {
        if (n->kind == Node::Name) {
            if (!n->local) replaced_.insert(n->text);
            if (n->text == "_ENV") ownEnv_ = true;
        } else if (n->kind == Node::Index) {
            if (n->a->kind == Node::Name && !n->a->local && n->b->kind == Node::String) replaced_.insert(n->a->text + "." + n->b->text);
        } else {
            throw SyntaxError();
        }
    }
};

}  // namespace

std::vector<Finding> findMistakes(const std::string& src) {
    try {
        return Checker(src).run();
    } catch (const SyntaxError&) {
        return {};
    }
}

}  // namespace shz
