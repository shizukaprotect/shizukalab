#pragma once

#include <chrono>
#include <cstdint>
#include <string>

namespace shzx {
namespace con {

void set_machine(bool on);
bool machine();
void set_quiet(bool on);
void line(const std::string& s);
void info(const std::string& s);
void ok(const std::string& s);
void warn(const std::string& s);
void fail(const std::string& s);
void error(const std::string& s);
void raw(const std::string& s);

}

class Progress {
public:
    Progress(const std::string& stage, uint64_t total, const std::string& unit = "file");
    ~Progress();
    void update(uint64_t n = 1);
    void post(const std::string& text);
    void close();

private:
    void draw(bool force);
    std::string stage_, unit_, post_;
    uint64_t total_, n_ = 0;
    bool closed_ = false;
    std::chrono::steady_clock::time_point start_, last_;
};

}
