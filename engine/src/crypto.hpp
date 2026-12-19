// ShizukaProtect - cryptographic primitives (SHA-256, HMAC, PBKDF2, AES-256-GCM).
// Self-contained, no external crypto dependency. Used by the .lhc capsule format.
#pragma once

#include <cstdint>
#include <string>

namespace shz {

using Bytes = std::string;

struct Sha256 {
    uint32_t h[8];
    uint64_t len = 0;
    unsigned char buf[64];
    size_t n = 0;
    Sha256();
    void update(const void* data, size_t size);
    void final(unsigned char out[32]);
};

Bytes sha256(const Bytes& data);
Bytes hmacSha256(const Bytes& key, const Bytes& msg);
Bytes pbkdf2Sha256(const Bytes& password, const Bytes& salt, uint32_t iterations, size_t keyLen);
Bytes randomBytes(size_t n);
std::string toHex(const Bytes& b);

class Aes256 {
public:
    explicit Aes256(const Bytes& key);
    void encryptBlock(const unsigned char in[16], unsigned char out[16]) const;

private:
    unsigned char rk[240];
};

Bytes gcmSeal(const Bytes& key, const Bytes& nonce, const Bytes& plain, const Bytes& aad);
bool gcmOpen(const Bytes& key, const Bytes& nonce, const Bytes& sealed, const Bytes& aad, Bytes& plain);

}
