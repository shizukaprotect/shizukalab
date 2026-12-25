// Helpers shared by the test suite and the fuzzer: engine calls, and a comparison of compiled chunks.
#pragma once

#include <stdexcept>
#include <string>

#include "engine.hpp"
#include "jsonx.hpp"
#include "multilua.hpp"

namespace check {

using shzx::Json;

inline Json call(const std::string& op, const std::string& data, const std::string& opts = "{}") {
    return Json::parse(shz::engineCall(op, "test.lua", data, opts));
}

inline std::string forLua(const std::string& version) { return "{\"lua\":\"" + version + "\"}"; }

inline std::string unbase64(const std::string& text) {
    static const std::string kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    unsigned bits = 0;
    int have = 0;
    for (char c : text) {
        size_t v = kDigits.find(c);
        if (v == std::string::npos) break;  // "="
        bits = bits << 6 | unsigned(v);
        have += 6;
        if (have >= 8) out += char(bits >> (have -= 8) & 255);
    }
    return out;
}

// Reads a stripped chunk of Lua 5.1, 5.3 or 5.4 (64-bit) and copies everything except the lines
// where functions start and end. Two sources that differ only in white space and comments are the
// same program exactly if these copies are equal.
class ChunkReader {
public:
    static std::string program(const std::string& chunk) {
        ChunkReader r(chunk);
        r.function();
        if (r.pos_ != chunk.size()) throw std::runtime_error("bytes left after the main function");
        return r.out_;
    }

private:
    explicit ChunkReader(const std::string& s) : s_(s), version_(s.size() > 4 ? (unsigned char)s[4] : 0) {
        if (version_ == 0x51) pos_ = 12;
        else if (version_ == 0x53) pos_ = 34;
        else if (version_ == 0x54) pos_ = 32;
        else throw std::runtime_error("not a chunk of a known version");
    }

    const std::string& s_;
    std::string out_;
    size_t pos_ = 0;
    int version_;

    unsigned char byte() {
        if (pos_ >= s_.size()) throw std::runtime_error("chunk ends early");
        return (unsigned char)s_[pos_++];
    }
    size_t little(int bytes) {
        size_t v = 0;
        for (int i = 0; i < bytes; i++) v |= size_t(byte()) << (8 * i);
        return v;
    }
    size_t integer() {
        if (version_ != 0x54) return little(4);
        for (size_t v = 0;;) {
            unsigned char c = byte();
            v = v << 7 | (c & 127);
            if (c & 128) return v;
        }
    }
    void copy(size_t n) {
        if (n > s_.size() - pos_) throw std::runtime_error("chunk ends early");
        out_.append(s_, pos_, n);
        pos_ += n;
    }
    size_t count() {
        size_t n = integer();
        out_ += std::to_string(n) + ';';
        return n;
    }
    void string() {
        size_t n;
        if (version_ == 0x51) {
            n = little(8);
        } else {
            n = version_ == 0x54 ? integer() : byte();
            if (version_ == 0x53 && n == 255) n = little(8);
            if (n) n--;
        }
        out_ += std::to_string(n) + ':';
        copy(n);
    }
    void constant() {
        copy(1);
        int type = out_.back();
        if (type == 4 || type == 20) string();
        else if (type == 3 || type == 19) copy(8);
        else if (type == 1 && version_ != 0x54) copy(1);
    }
    void function() {
        string();                              // source name: empty once stripped
        integer(), integer();                  // first and last line
        copy(version_ == 0x51 ? 4 : 3);        // parameters, vararg, stack size (and upvalues)
        copy(count() * 4);                     // code
        for (size_t n = count(); n > 0; n--) constant();
        if (version_ != 0x51) copy(count() * (version_ == 0x54 ? 3 : 2));  // upvalues
        for (size_t n = count(); n > 0; n--) function();
        if (version_ == 0x54) {
            if (count() + count() != 0) throw std::runtime_error("line information in a stripped chunk");
        } else if (count() != 0) {
            throw std::runtime_error("line information in a stripped chunk");
        }
        if (count() + count() != 0) throw std::runtime_error("names in a stripped chunk");
    }
};

// The program a source compiles to, or "" if this version does not accept it.
inline std::string program(const shz::ml::Backend& lua, const std::string& source) {
    std::string chunk, err;
    if (!lua.compile(source, "@test.lua", true, chunk, err)) return "";
    return ChunkReader::program(chunk);
}

}  // namespace check
