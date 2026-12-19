// ShizukaProtect - cryptographic primitives implementation.
#include "crypto.hpp"

#include <cstdio>
#include <cstring>
#include <random>
#include <stdexcept>

namespace shz {

namespace {

const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void compress(uint32_t h[8], const unsigned char* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

const unsigned char SBOX[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

inline unsigned char xtime(unsigned char x) { return (unsigned char)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

struct U128 {
    uint64_t hi = 0, lo = 0;
};

U128 load128(const unsigned char* p) {
    U128 r;
    for (int i = 0; i < 8; i++) r.hi = r.hi << 8 | p[i];
    for (int i = 8; i < 16; i++) r.lo = r.lo << 8 | p[i];
    return r;
}

void store128(U128 v, unsigned char* p) {
    for (int i = 7; i >= 0; i--) { p[i] = (unsigned char)v.hi; v.hi >>= 8; }
    for (int i = 15; i >= 8; i--) { p[i] = (unsigned char)v.lo; v.lo >>= 8; }
}

U128 gfmul(U128 x, U128 y) {
    U128 z, v = y;
    for (int i = 0; i < 128; i++) {
        uint64_t bit = i < 64 ? (x.hi >> (63 - i)) & 1 : (x.lo >> (127 - i)) & 1;
        uint64_t mask = 0 - bit;
        z.hi ^= v.hi & mask;
        z.lo ^= v.lo & mask;
        uint64_t lsb = v.lo & 1;
        v.lo = (v.lo >> 1) | (v.hi << 63);
        v.hi >>= 1;
        v.hi ^= 0xe100000000000000ULL & (0 - lsb);
    }
    return z;
}

void ghashUpdate(U128& x, U128 h, const unsigned char* data, size_t len) {
    unsigned char blk[16];
    for (size_t off = 0; off < len; off += 16) {
        size_t n = len - off < 16 ? len - off : 16;
        memset(blk, 0, 16);
        memcpy(blk, data + off, n);
        U128 b = load128(blk);
        x.hi ^= b.hi;
        x.lo ^= b.lo;
        x = gfmul(x, h);
    }
}

void inc32(unsigned char ctr[16]) {
    for (int i = 15; i >= 12; i--)
        if (++ctr[i]) break;
}

void ctrXor(const Aes256& aes, const unsigned char j0[16], const unsigned char* in, unsigned char* out, size_t len) {
    unsigned char ctr[16], ks[16];
    memcpy(ctr, j0, 16);
    for (size_t off = 0; off < len; off += 16) {
        inc32(ctr);
        aes.encryptBlock(ctr, ks);
        size_t n = len - off < 16 ? len - off : 16;
        for (size_t i = 0; i < n; i++) out[off + i] = in[off + i] ^ ks[i];
    }
}

void gcmTag(const Aes256& aes, const unsigned char j0[16], const Bytes& aad, const unsigned char* ct, size_t ctLen, unsigned char tag[16]) {
    unsigned char zero[16] = {0}, hb[16];
    aes.encryptBlock(zero, hb);
    U128 h = load128(hb), x;
    ghashUpdate(x, h, (const unsigned char*)aad.data(), aad.size());
    ghashUpdate(x, h, ct, ctLen);
    U128 lens;
    lens.hi = (uint64_t)aad.size() * 8;
    lens.lo = (uint64_t)ctLen * 8;
    x.hi ^= lens.hi;
    x.lo ^= lens.lo;
    x = gfmul(x, h);
    unsigned char s[16], ek[16];
    store128(x, s);
    aes.encryptBlock(j0, ek);
    for (int i = 0; i < 16; i++) tag[i] = s[i] ^ ek[i];
}

}

Sha256::Sha256() {
    const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h, init, sizeof h);
}

void Sha256::update(const void* data, size_t size) {
    const unsigned char* p = (const unsigned char*)data;
    len += size;
    while (size) {
        size_t take = 64 - n < size ? 64 - n : size;
        memcpy(buf + n, p, take);
        n += take; p += take; size -= take;
        if (n == 64) { compress(h, buf); n = 0; }
    }
}

void Sha256::final(unsigned char out[32]) {
    uint64_t bits = len * 8;
    unsigned char pad = 0x80;
    update(&pad, 1);
    unsigned char z = 0;
    while (n != 56) update(&z, 1);
    unsigned char lb[8];
    for (int i = 0; i < 8; i++) lb[i] = (unsigned char)(bits >> (56 - 8 * i));
    update(lb, 8);
    for (int i = 0; i < 8; i++) {
        out[i * 4] = (unsigned char)(h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)h[i];
    }
}

Bytes sha256(const Bytes& data) {
    Sha256 s;
    s.update(data.data(), data.size());
    unsigned char out[32];
    s.final(out);
    return Bytes((const char*)out, 32);
}

Bytes hmacSha256(const Bytes& key, const Bytes& msg) {
    unsigned char k[64] = {0};
    if (key.size() > 64) {
        Bytes kh = sha256(key);
        memcpy(k, kh.data(), 32);
    } else {
        memcpy(k, key.data(), key.size());
    }
    unsigned char ip[64], op[64];
    for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    Sha256 in, out;
    in.update(ip, 64);
    in.update(msg.data(), msg.size());
    unsigned char ih[32], r[32];
    in.final(ih);
    out.update(op, 64);
    out.update(ih, 32);
    out.final(r);
    return Bytes((const char*)r, 32);
}

Bytes pbkdf2Sha256(const Bytes& password, const Bytes& salt, uint32_t iterations, size_t keyLen) {
    unsigned char k[64] = {0};
    if (password.size() > 64) {
        Bytes kh = sha256(password);
        memcpy(k, kh.data(), 32);
    } else {
        memcpy(k, password.data(), password.size());
    }
    unsigned char ip[64], op[64];
    for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    Sha256 inBase, outBase;
    inBase.update(ip, 64);
    outBase.update(op, 64);

    Bytes result;
    for (uint32_t block = 1; result.size() < keyLen; block++) {
        unsigned char be[4] = {(unsigned char)(block >> 24), (unsigned char)(block >> 16), (unsigned char)(block >> 8), (unsigned char)block};
        unsigned char u[32], t[32], tmp[32];
        Sha256 a = inBase;
        a.update(salt.data(), salt.size());
        a.update(be, 4);
        a.final(tmp);
        Sha256 b = outBase;
        b.update(tmp, 32);
        b.final(u);
        memcpy(t, u, 32);
        for (uint32_t i = 1; i < iterations; i++) {
            Sha256 c = inBase;
            c.update(u, 32);
            c.final(tmp);
            Sha256 d = outBase;
            d.update(tmp, 32);
            d.final(u);
            for (int j = 0; j < 32; j++) t[j] ^= u[j];
        }
        result.append((const char*)t, 32);
    }
    result.resize(keyLen);
    return result;
}

Bytes randomBytes(size_t n) {
    Bytes out(n, '\0');
    FILE* f = fopen("/dev/urandom", "rb");
    if (f) {
        size_t got = fread(&out[0], 1, n, f);
        fclose(f);
        if (got == n) return out;
    }
    std::random_device rd;
    for (size_t i = 0; i < n; i++) out[i] = (char)(rd() & 0xff);
    return out;
}

std::string toHex(const Bytes& b) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(b.size() * 2);
    for (unsigned char c : b) { s += d[c >> 4]; s += d[c & 15]; }
    return s;
}

Aes256::Aes256(const Bytes& key) {
    if (key.size() != 32) throw std::runtime_error("AES-256 key must be 32 bytes");
    memcpy(rk, key.data(), 32);
    unsigned char rcon = 1;
    for (int i = 32; i < 240; i += 4) {
        unsigned char t[4] = {rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1]};
        if (i % 32 == 0) {
            unsigned char x = t[0];
            t[0] = SBOX[t[1]] ^ rcon; t[1] = SBOX[t[2]]; t[2] = SBOX[t[3]]; t[3] = SBOX[x];
            rcon = xtime(rcon);
        } else if (i % 32 == 16) {
            for (int j = 0; j < 4; j++) t[j] = SBOX[t[j]];
        }
        for (int j = 0; j < 4; j++) rk[i + j] = rk[i - 32 + j] ^ t[j];
    }
}

void Aes256::encryptBlock(const unsigned char in[16], unsigned char out[16]) const {
    unsigned char s[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];
    for (int round = 1; round <= 14; round++) {
        for (int i = 0; i < 16; i++) s[i] = SBOX[s[i]];
        unsigned char t;
        t = s[1]; s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
        t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
        t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
        if (round != 14) {
            for (int c = 0; c < 4; c++) {
                unsigned char* col = s + c * 4;
                unsigned char a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3], all = a0 ^ a1 ^ a2 ^ a3;
                col[0] ^= all ^ xtime(a0 ^ a1);
                col[1] ^= all ^ xtime(a1 ^ a2);
                col[2] ^= all ^ xtime(a2 ^ a3);
                col[3] ^= all ^ xtime(a3 ^ a0);
            }
        }
        for (int i = 0; i < 16; i++) s[i] ^= rk[round * 16 + i];
    }
    memcpy(out, s, 16);
}

Bytes gcmSeal(const Bytes& key, const Bytes& nonce, const Bytes& plain, const Bytes& aad) {
    if (nonce.size() != 12) throw std::runtime_error("GCM nonce must be 12 bytes");
    Aes256 aes(key);
    unsigned char j0[16] = {0};
    memcpy(j0, nonce.data(), 12);
    j0[15] = 1;
    Bytes out(plain.size() + 16, '\0');
    unsigned char* o = (unsigned char*)&out[0];
    ctrXor(aes, j0, (const unsigned char*)plain.data(), o, plain.size());
    gcmTag(aes, j0, aad, o, plain.size(), o + plain.size());
    return out;
}

bool gcmOpen(const Bytes& key, const Bytes& nonce, const Bytes& sealed, const Bytes& aad, Bytes& plain) {
    if (nonce.size() != 12 || sealed.size() < 16) return false;
    Aes256 aes(key);
    unsigned char j0[16] = {0};
    memcpy(j0, nonce.data(), 12);
    j0[15] = 1;
    size_t n = sealed.size() - 16;
    const unsigned char* ct = (const unsigned char*)sealed.data();
    unsigned char tag[16];
    gcmTag(aes, j0, aad, ct, n, tag);
    unsigned char diff = 0;
    for (int i = 0; i < 16; i++) diff |= tag[i] ^ ct[n + i];
    if (diff) return false;
    plain.assign(n, '\0');
    if (n) ctrXor(aes, j0, ct, (unsigned char*)&plain[0], n);
    return true;
}

}
