// ShizukaProtect - small SHA-1 implementation.
#include "hashutil.hpp"

#include <algorithm>
#include <cstring>

namespace shzx {

static inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

Sha1::Sha1() {
    h_[0] = 0x67452301; h_[1] = 0xEFCDAB89; h_[2] = 0x98BADCFE; h_[3] = 0x10325476; h_[4] = 0xC3D2E1F0;
}

void Sha1::block(const uint8_t* p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = rd32be(p + 4 * i);
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e;
}

void Sha1::update(const uint8_t* p, size_t n) {
    total_ += n;
    if (len_) {
        size_t take = std::min(n, 64 - len_);
        std::memcpy(buf_ + len_, p, take);
        len_ += take; p += take; n -= take;
        if (len_ == 64) { block(buf_); len_ = 0; }
    }
    while (n >= 64) { block(p); p += 64; n -= 64; }
    if (n) { std::memcpy(buf_, p, n); len_ = n; }
}

Bytes Sha1::digest() {
    uint64_t bits = total_ * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    uint8_t z = 0;
    while (len_ != 56) update(&z, 1);
    uint8_t lb[8];
    for (int i = 0; i < 8; i++) lb[i] = uint8_t(bits >> (56 - 8 * i));
    update(lb, 8);
    Bytes out(20);
    for (int i = 0; i < 5; i++) wr32be(&out[size_t(4 * i)], h_[i]);
    return out;
}

Bytes sha1(const uint8_t* p, size_t n) {
    Sha1 h;
    h.update(p, n);
    return h.digest();
}

std::string sha1_hex(const uint8_t* p, size_t n) { return hex(sha1(p, n)); }

}
