// ShizukaProtect - output helpers for the luac-style listings of ml51.cpp / ml54.cpp.

struct MlOut {
    std::string& s;
    size_t max;
    bool cut = false;
    MlOut(std::string& o, size_t m) : s(o), max(m) {}
    void put(const char* fmt, ...) {
        if (cut) return;
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        if (n < 0) return;
        add(buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1);
    }
    void add(const char* p, size_t n) {
        if (cut) return;
        if (s.size() + n > max) { s.append(p, max > s.size() ? max - s.size() : 0); cut = true; return; }
        s.append(p, n);
    }
    // a quoted, escaped string constant (long strings are shortened)
    void quoted(const char* p, size_t n) {
        add("\"", 1);
        size_t lim = n > 120 ? 120 : n;
        for (size_t i = 0; i < lim; i++) {
            unsigned char c = (unsigned char)p[i];
            switch (c) {
                case '"': add("\\\"", 2); break;
                case '\\': add("\\\\", 2); break;
                case '\n': add("\\n", 2); break;
                case '\r': add("\\r", 2); break;
                case '\t': add("\\t", 2); break;
                default:
                    if (c < 32 || c == 127) put("\\%03d", c);
                    else add((const char*)&c, 1);
            }
        }
        if (lim < n) put("...(%zu bytes)", n);
        add("\"", 1);
    }
};

static const char* ml_srcname(const char* s) {
    if (!s) return "=?";
    if (*s == '@' || *s == '=') return s + 1;
    if (*s == '\033') return "(bstring)";
    return "(string)";
}
