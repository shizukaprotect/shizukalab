// ShizukaProtect - ".lhc" encrypted capsule format.
// A capsule bundles an optional copy of the Lua source and/or its compiled bytecode,
// optionally zlib-compressed, sealed with AES-256-GCM. A password derives the key via
// PBKDF2-SHA256; without a password a fixed public key is used (integrity only, not secrecy).
#pragma once

#include <stdexcept>
#include <string>

#include "crypto.hpp"

namespace shz {

constexpr int FlagSource = 0x01;
constexpr int FlagBytecode = 0x02;
constexpr int FlagPassword = 0x04;
constexpr int FlagZlib = 0x08;

struct CapsuleError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Header {
    std::string tool, version, cipher, name, lua, sourceSha256;
    int format = 1, flags = 0, kdfIter = 0;
    long long created = 0, sourceSize = 0, bytecodeSize = 0;
    std::string raw;
    std::string json() const;
};

struct Capsule {
    Header header;
    bool hasSource = false, hasBytecode = false;
    Bytes source, bytecode;
};

struct PackOptions {
    std::string name, luaVersion, password;
    bool keepSource = true, compress = true;
};

bool isCapsule(const Bytes& data);
Bytes pack(const Bytes& source, const Bytes& bytecode, const PackOptions& o);
Header readHeader(const Bytes& data);
Capsule unpack(const Bytes& data, const std::string& password);

extern const char* const kAppName;
extern const char* const kAppVersion;

}
