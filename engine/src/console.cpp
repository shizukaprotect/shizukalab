#include "console.hpp"

#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "strutil.hpp"

#if defined(_WIN32)
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define ISATTY _isatty
#define FILENO _fileno
#else
#include <unistd.h>
#define ISATTY isatty
#define FILENO fileno
#endif

namespace shzx {
namespace con {

static std::mutex mu;
static bool g_machine = false;
static bool g_quiet = false;
static int g_color = -1;
static bool g_bar_visible = false;

static bool use_color() {
    if (g_color < 0) {
        g_color = !g_machine && std::getenv("NO_COLOR") == nullptr && ISATTY(FILENO(stdout)) ? 1 : 0;
#if defined(_WIN32)
        if (g_color) {
            HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
            DWORD mode = 0;
            if (GetConsoleMode(h, &mode)) SetConsoleMode(h, mode | 0x0004);
            SetConsoleOutputCP(65001);
        }
#endif
    }
    return g_color == 1;
}

void set_machine(bool on) {
    g_machine = on;
    g_color = on ? 0 : -1;
}

bool machine() { return g_machine; }
void set_quiet(bool on) { g_quiet = on; }

static void clear_bar() {
    if (g_bar_visible) {
        std::fputs("\r\033[K", stderr);
        g_bar_visible = false;
    }
}

static void emit(const std::string& s, const char* color) {
    if (g_quiet) return;
    std::lock_guard<std::mutex> lk(mu);
    clear_bar();
    if (color && use_color()) std::fprintf(stdout, "%s%s\033[0m\n", color, s.c_str());
    else std::fprintf(stdout, "%s\n", s.c_str());
    std::fflush(stdout);
}

void line(const std::string& s) {
    const char* c = nullptr;
    if (starts_with(s, "[+]")) c = "\033[32m";
    else if (starts_with(s, "[!]")) c = "\033[31m";
    else if (starts_with(s, "[~]")) c = "\033[33m";
    else if (starts_with(s, "[*]")) c = "\033[36m";
    emit(s, c);
}

void raw(const std::string& s) { emit(s, nullptr); }
void info(const std::string& s) { line("[*] " + s); }
void ok(const std::string& s) { line("[+] " + s); }
void warn(const std::string& s) { line("[~] Warning: " + s); }
void fail(const std::string& s) { line("[!] Failed: " + s); }
void error(const std::string& s) { line("[!] " + s); }

}

Progress::Progress(const std::string& stage, uint64_t total, const std::string& unit)
    : stage_(stage), unit_(unit), total_(total) {
    start_ = last_ = std::chrono::steady_clock::now();
    draw(true);
}

Progress::~Progress() { close(); }

void Progress::update(uint64_t n) {
    n_ += n;
    draw(false);
}

void Progress::post(const std::string& text) { post_ = text; }

void Progress::close() {
    if (closed_) return;
    closed_ = true;
    draw(true);
    if (!con::machine()) {
        std::lock_guard<std::mutex> lk(con::mu);
        if (con::g_bar_visible) {
            std::fputs("\n", stderr);
            con::g_bar_visible = false;
        }
    }
}

void Progress::draw(bool force) {
    if (con::g_quiet) return;
    auto now = std::chrono::steady_clock::now();
    double since = std::chrono::duration<double>(now - last_).count();
    if (!force && since < 0.1 && n_ < total_) return;
    last_ = now;
    std::lock_guard<std::mutex> lk(con::mu);
    if (con::machine()) {
        std::fprintf(stdout, "@@progress\t%llu\t%llu\t%s\t%s\n", (unsigned long long)n_, (unsigned long long)total_,
                     stage_.c_str(), post_.c_str());
        std::fflush(stdout);
        return;
    }
    if (!ISATTY(FILENO(stderr))) return;
    double el = std::chrono::duration<double>(now - start_).count();
    int pct = total_ ? int(100.0 * double(n_) / double(total_)) : 100;
    int width = 24, fill = total_ ? int(double(width) * double(n_) / double(total_)) : width;
    if (fill > width) fill = width;
    std::string bar(size_t(fill), '#');
    bar += std::string(size_t(width - fill), '-');
    std::fprintf(stderr, "\r\033[K[*] %s: %3d%% |%s| %llu/%llu %s [%.1fs]%s%s", stage_.c_str(), pct, bar.c_str(),
                 (unsigned long long)n_, (unsigned long long)total_, unit_.c_str(), el, post_.empty() ? "" : "  ",
                 post_.c_str());
    std::fflush(stderr);
    con::g_bar_visible = true;
}

}
