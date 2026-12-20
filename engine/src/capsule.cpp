// ShizukaProtect - ".lhc" encrypted capsule implementation.
#include "capsule.hpp"

#include <ctime>
#include <zlib.h>

#include "json.hpp"

namespace shz {

const char* const kAppName = "ShizukaProtect";
const char* const kAppVersion = "1.10.1";

namespace {

const std::string kMagic("SHZCAPS\x01", 8);
const std::string kPublicKey = "ShizukaProtect capsule public key v1";
constexpr uint32_t kKdfIterations = 600000;
constexpr size_t kMaxHeader = 64 * 1024;
// Decompressed capsule size cap (zlib bomb guard): callers send at most ~32 MB capsules.
constexpr size_t kMaxPlain = 128u << 20;

void putU32(Bytes& b, uint32_t v) {
    b += (char)(v >> 24); b += (char)(v >> 16); b += (char)(v >> 8); b += (char)v;
}

uint32_t getU32(const Bytes& b, size_t at) {
    return (uint32_t)(unsigned char)b[at] << 24 | (uint32_t)(unsigned char)b[at + 1] << 16 |
           (uint32_t)(unsigned char)b[at + 2] << 8 | (unsigned char)b[at + 3];
}

void putU64(Bytes& b, uint64_t v) {
    for (int i = 7; i >= 0; i--) b += (char)(v >> (i * 8));
}

uint64_t getU64(const Bytes& b, size_t at) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v = v << 8 | (unsigned char)b[at + i];
    return v;
}

Bytes deriveKey(const std::string& password, const Bytes& salt, int iter) {
    if (password.empty()) return sha256(kPublicKey + salt);
    return pbkdf2Sha256(password, salt, iter > 0 ? (uint32_t)iter : kKdfIterations, 32);
}

Bytes zcompress(const Bytes& in) {
    uLongf n = compressBound(in.size());
    Bytes out(n, '\0');
    if (compress2((Bytef*)&out[0], &n, (const Bytef*)in.data(), in.size(), 9) != Z_OK) return in;
    out.resize(n);
    return out;
}

Bytes zdecompress(const Bytes& in) {
    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) throw CapsuleError("file is corrupted (verification failed)");
    zs.next_in = (Bytef*)in.data();
    zs.avail_in = (uInt)in.size();
    Bytes out;
    char buf[65536];
    int rc;
    do {
        zs.next_out = (Bytef*)buf;
        zs.avail_out = sizeof buf;
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            inflateEnd(&zs);
            throw CapsuleError("file is corrupted (verification failed)");
        }
        out.append(buf, sizeof buf - zs.avail_out);
        if (out.size() > kMaxPlain) {
            inflateEnd(&zs);
            throw CapsuleError("file is corrupted (verification failed)");
        }
    } while (rc != Z_STREAM_END);
    inflateEnd(&zs);
    return out;
}

}

std::string Header::json() const {
    return JsonWriter()
        .str("tool", tool).str("version", version).num("format", format).str("cipher", cipher)
        .str("name", name).str("lua", lua).num("flags", flags).num("created", created)
        .num("kdf_iter", kdfIter).str("source_sha256", sourceSha256)
        .num("source_size", sourceSize).num("bytecode_size", bytecodeSize)
        .done();
}

bool isCapsule(const Bytes& data) {
    return data.compare(0, kMagic.size(), kMagic) == 0;
}

Bytes pack(const Bytes& source, const Bytes& bytecode, const PackOptions& o) {
    int flags = 0;
    Bytes src;
    if (o.keepSource) { flags |= FlagSource; src = source; }
    if (!bytecode.empty()) flags |= FlagBytecode;
    if (!o.password.empty()) flags |= FlagPassword;

    Bytes plain;
    putU64(plain, src.size());
    plain += src;
    plain += bytecode;
    if (o.compress) {
        Bytes z = zcompress(plain);
        if (z.size() < plain.size()) { plain = z; flags |= FlagZlib; }
    }

    Header h;
    h.tool = kAppName;
    h.version = kAppVersion;
    h.format = 1;
    h.cipher = "aes-256-gcm";
    h.name = o.name;
    h.lua = o.luaVersion;
    h.flags = flags;
    h.created = (long long)time(nullptr);
    h.kdfIter = o.password.empty() ? 0 : (int)kKdfIterations;
    h.sourceSha256 = toHex(sha256(source));
    h.sourceSize = (long long)source.size();
    h.bytecodeSize = (long long)bytecode.size();
    std::string hj = h.json();

    Bytes salt = randomBytes(16), nonce = randomBytes(12);
    Bytes out = kMagic;
    putU32(out, (uint32_t)hj.size());
    out += hj;
    out += salt;
    out += nonce;
    Bytes key = deriveKey(o.password, salt, h.kdfIter);
    return out + gcmSeal(key, nonce, plain, out);
}

Header readHeader(const Bytes& data) {
    if (!isCapsule(data)) throw CapsuleError("not a ShizukaProtect capsule");
    if (data.size() < 12) throw CapsuleError("file is corrupted (verification failed)");
    size_t hl = getU32(data, 8);
    if (hl > kMaxHeader || 12 + hl + 28 + 16 > data.size()) throw CapsuleError("file is corrupted (verification failed)");
    Header h;
    h.raw = data.substr(12, hl);
    JObject o;
    if (!parseFlatObject(h.raw, o)) throw CapsuleError("could not read capsule header");
    h.tool = getStr(o, "tool");
    h.version = getStr(o, "version");
    h.format = (int)getInt(o, "format", 1);
    h.cipher = getStr(o, "cipher");
    h.name = getStr(o, "name");
    h.lua = getStr(o, "lua");
    h.flags = (int)getInt(o, "flags");
    h.created = getInt(o, "created");
    long long iter = getInt(o, "kdf_iter");
    // The header is read before authentication: reject an absurd iteration count so it cannot stall for minutes.
    if (iter < 0 || iter > 4LL * kKdfIterations) throw CapsuleError("corrupt capsule header (kdf_iter " + std::to_string(iter) + ")");
    h.kdfIter = (int)iter;
    h.sourceSha256 = getStr(o, "source_sha256");
    h.sourceSize = getInt(o, "source_size");
    h.bytecodeSize = getInt(o, "bytecode_size");
    return h;
}

Capsule unpack(const Bytes& data, const std::string& passwordIn) {
    Capsule c;
    c.header = readHeader(data);
    const Header& h = c.header;
    if ((h.flags & FlagPassword) && passwordIn.empty()) throw CapsuleError("this file is password-protected");
    std::string password = (h.flags & FlagPassword) ? passwordIn : "";

    size_t off = 12 + getU32(data, 8);
    Bytes salt = data.substr(off, 16), nonce = data.substr(off + 16, 12);
    Bytes plain;
    if (!gcmOpen(deriveKey(password, salt, h.kdfIter), nonce, data.substr(off + 28), data.substr(0, off + 28), plain))
        throw CapsuleError(password.empty() ? "file is corrupted (verification failed)" : "wrong password or corrupted file");
    if (h.flags & FlagZlib) plain = zdecompress(plain);
    if (plain.size() < 8) throw CapsuleError("invalid source section");
    uint64_t n = getU64(plain, 0);
    if (n > plain.size() - 8) throw CapsuleError("invalid source section");
    if (h.flags & FlagSource) {
        c.hasSource = true;
        c.source = plain.substr(8, n);
        if (toHex(sha256(c.source)) != h.sourceSha256) throw CapsuleError("source hash does not match the header");
    }
    if (h.flags & FlagBytecode) {
        c.hasBytecode = true;
        c.bytecode = plain.substr(8 + n);
    }
    return c;
}

}
