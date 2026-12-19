// ShizukaProtect - small SHA-1 used only to name the per-file analysis sidecar (renames/comments).
#pragma once

#include <string>

#include "common.hpp"

namespace shzx {

class Sha1 {
public:
    Sha1();
    void update(const uint8_t* p, size_t n);
    void update(const Bytes& b) { update(b.data(), b.size()); }
    void update(const std::string& s) { update(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
    Bytes digest();

private:
    void block(const uint8_t* p);
    uint32_t h_[5];
    uint8_t buf_[64];
    size_t len_ = 0;
    uint64_t total_ = 0;
};

Bytes sha1(const uint8_t* p, size_t n);
inline Bytes sha1(const Bytes& b) { return sha1(b.data(), b.size()); }
std::string sha1_hex(const uint8_t* p, size_t n);
inline std::string sha1_hex(const Bytes& b) { return sha1_hex(b.data(), b.size()); }

}
