#pragma once
// Keys for Nearby (docs/NETWORK.md#nearby), a port of runtime/nearby_crypto.py: Ed25519 signatures and X25519 key
// agreement through the OpenSSL EVP API already in the image (loaded with dlopen, as the Python helper loads it with
// ctypes), HMAC-SHA256 here (the standard library's part in Python) for rotating ids and sealing a friend's presence.
// Everything returns nullopt or false on a failure instead of throwing, so a peer's bad bytes never end the helper.
// Bytes are std::string throughout.
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <optional>
#include <string>
#include <unistd.h>

namespace rgds::run::nearby::crypto {

using Bytes = std::string;

// ---- SHA-256 and HMAC-SHA256 (FIPS 180-4, RFC 2104) ----------------------------------------------------------------

class Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block[64] = {};
    size_t used = 0;
    uint64_t total = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void compress(const unsigned char* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++) {
            w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        }
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

public:
    void update(const void* data, size_t size) {
        auto p = static_cast<const unsigned char*>(data);
        total += size;
        while (size) {
            size_t n = std::min(size, sizeof block - used);
            std::memcpy(block + used, p, n);
            used += n;
            p += n;
            size -= n;
            if (used == sizeof block) {
                compress(block);
                used = 0;
            }
        }
    }

    void update(const Bytes& b) { update(b.data(), b.size()); }

    Bytes digest() {
        uint64_t bits = total * 8;
        unsigned char pad = 0x80;
        update(&pad, 1);
        unsigned char zero = 0;
        while (used != 56) {
            update(&zero, 1);
        }
        unsigned char length[8];
        for (int i = 0; i < 8; i++) {
            length[i] = static_cast<unsigned char>(bits >> (56 - 8 * i));
        }
        update(length, 8);
        Bytes out(32, '\0');
        for (int i = 0; i < 8; i++) {
            for (int j = 0; j < 4; j++) {
                out[size_t(4 * i + j)] = char(h[i] >> (24 - 8 * j));
            }
        }
        return out;
    }
};

class Hmac {
    Sha256 inner, outer;

public:
    explicit Hmac(Bytes key) {
        if (key.size() > 64) {
            Sha256 s;
            s.update(key);
            key = s.digest();
        }
        key.resize(64, '\0');
        Bytes ipad(64, '\0'), opad(64, '\0');
        for (size_t i = 0; i < 64; i++) {
            ipad[i] = char(key[i] ^ 0x36);
            opad[i] = char(key[i] ^ 0x5c);
        }
        inner.update(ipad);
        outer.update(opad);
    }

    void update(const Bytes& b) { inner.update(b); }

    Bytes digest() {
        outer.update(inner.digest());
        return outer.digest();
    }
};

inline Bytes be(uint64_t value, int size) {
    Bytes out(size_t(size), '\0');
    for (int i = 0; i < size; i++) {
        out[size_t(i)] = char(value >> (8 * (size - 1 - i)));
    }
    return out;
}

// mac(key, *parts): each part with its length (2 bytes, big-endian) in front.
template <typename... Parts> Bytes mac(const Bytes& key, const Parts&... parts) {
    Hmac h(key);
    for (const Bytes* part : {static_cast<const Bytes*>(&parts)...}) {
        h.update(be(part->size(), 2));
        h.update(*part);
    }
    return h.digest();
}

inline bool equal_constant_time(const Bytes& a, const Bytes& b) {
    if (a.size() != b.size()) {
        return false;
    }
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); i++) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

inline Bytes keystream(const Bytes& stream_key, const Bytes& nonce, size_t size) {
    Bytes stream;
    for (uint32_t i = 0; i < (size + 31) / 32; i++) {
        stream += mac(stream_key, nonce, be(i, 4));
    }
    return stream;
}

// Encrypt-then-MAC with two keys derived from `key`: an HMAC-SHA256 keystream (a PRF in counter mode) and a 16-byte
// tag over the nonce and the cipher text. For short presence records, never more than a few hundred bytes.
inline std::optional<Bytes> seal(const Bytes& key, const Bytes& nonce, const Bytes& plain) {
    if (plain.size() > 4096) {
        return std::nullopt;
    }
    Bytes stream_key = mac(key, Bytes("stream")), tag_key = mac(key, Bytes("tag"));
    Bytes stream = keystream(stream_key, nonce, plain.size()), body(plain.size(), '\0');
    for (size_t i = 0; i < plain.size(); i++) {
        body[i] = char(plain[i] ^ stream[i]);
    }
    return body + mac(tag_key, nonce, body).substr(0, 16);
}

inline std::optional<Bytes> unseal(const Bytes& key, const Bytes& nonce, const Bytes& sealed) {
    if (sealed.size() < 16 || sealed.size() > 4096 + 16) {
        return std::nullopt;
    }
    Bytes body = sealed.substr(0, sealed.size() - 16), tag = sealed.substr(sealed.size() - 16);
    Bytes stream_key = mac(key, Bytes("stream")), tag_key = mac(key, Bytes("tag"));
    if (!equal_constant_time(mac(tag_key, nonce, body).substr(0, 16), tag)) {
        return std::nullopt;
    }
    Bytes stream = keystream(stream_key, nonce, body.size()), plain(body.size(), '\0');
    for (size_t i = 0; i < body.size(); i++) {
        plain[i] = char(body[i] ^ stream[i]);
    }
    return plain;
}

// ---- randomness ---------------------------------------------------------------------------------------------------

// os.urandom. The descriptor is opened on first use (before the helper drops root) and kept.
inline Bytes random_bytes(size_t size) {
    static int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    Bytes out(size, '\0');
    size_t done = 0;
    while (done < size && fd >= 0) {
        auto n = ::read(fd, &out[done], size - done);
        if (n <= 0) {
            break;
        }
        done += size_t(n);
    }
    if (done < size) {
        ::abort(); // os.urandom raises; nothing here may run on predictable keys
    }
    return out;
}

// ---- OpenSSL EVP (libcrypto 3) ------------------------------------------------------------------------------------

struct Lib {
    using NewKey = void* (*)(void*, const char*, const char*, const unsigned char*, size_t);
    NewKey new_private = nullptr, new_public = nullptr;
    int (*get_public)(const void*, unsigned char*, size_t*) = nullptr;
    void (*free_key)(void*) = nullptr;
    void* (*md_new)() = nullptr;
    void (*md_free)(void*) = nullptr;
    int (*sign_init)(void*, void*, const void*, void*, void*) = nullptr;
    int (*sign)(void*, unsigned char*, size_t*, const unsigned char*, size_t) = nullptr;
    int (*verify_init)(void*, void*, const void*, void*, void*) = nullptr;
    int (*verify)(void*, const unsigned char*, size_t, const unsigned char*, size_t) = nullptr;
    void* (*ctx_new)(void*, void*) = nullptr;
    void (*ctx_free)(void*) = nullptr;
    int (*derive_init)(void*) = nullptr;
    int (*derive_peer)(void*, void*) = nullptr;
    int (*derive)(void*, unsigned char*, size_t*) = nullptr;
};

inline const Lib* library() {
    static const Lib* loaded = []() -> const Lib* {
        void* handle = nullptr;
#ifdef __APPLE__
        // Development hosts only: Apple's /usr/lib/libcrypto.dylib aborts the process that loads it.
        for (auto name :
             {"/opt/homebrew/opt/openssl@3/lib/libcrypto.dylib", "/usr/local/opt/openssl@3/lib/libcrypto.dylib"})
            if (::access(name, F_OK) == 0 && (handle = ::dlopen(name, RTLD_NOW | RTLD_LOCAL)))
                break;
#else
        for (auto name : {"libcrypto.so.3", "libcrypto.so"})
            if ((handle = ::dlopen(name, RTLD_NOW | RTLD_LOCAL)))
                break;
#endif
        if (!handle)
            return nullptr;
        static Lib lib;
        bool ok = true;
        auto sym = [&](auto& slot, const char* name) {
            void* f = ::dlsym(handle, name);
            if (!f)
                ok = false;
            slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(f);
        };
        sym(lib.new_private, "EVP_PKEY_new_raw_private_key_ex");
        sym(lib.new_public, "EVP_PKEY_new_raw_public_key_ex");
        sym(lib.get_public, "EVP_PKEY_get_raw_public_key");
        sym(lib.free_key, "EVP_PKEY_free");
        sym(lib.md_new, "EVP_MD_CTX_new");
        sym(lib.md_free, "EVP_MD_CTX_free");
        sym(lib.sign_init, "EVP_DigestSignInit");
        sym(lib.sign, "EVP_DigestSign");
        sym(lib.verify_init, "EVP_DigestVerifyInit");
        sym(lib.verify, "EVP_DigestVerify");
        sym(lib.ctx_new, "EVP_PKEY_CTX_new");
        sym(lib.ctx_free, "EVP_PKEY_CTX_free");
        sym(lib.derive_init, "EVP_PKEY_derive_init");
        sym(lib.derive_peer, "EVP_PKEY_derive_set_peer");
        sym(lib.derive, "EVP_PKEY_derive");
        return ok ? &lib : nullptr;
    }();
    return loaded;
}

inline bool available() {
    return library() != nullptr;
}

inline const unsigned char* u(const Bytes& b) {
    return reinterpret_cast<const unsigned char*>(b.data());
}

struct Key {
    void* p = nullptr;

    explicit Key(void* k) : p(k) {}

    ~Key() {
        if (p) {
            library()->free_key(p);
        }
    }

    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
};

inline void* private_key(const char* kind, const Bytes& secret) {
    auto lib = library();
    if (!lib || secret.size() != 32) {
        return nullptr;
    }
    return lib->new_private(nullptr, kind, nullptr, u(secret), 32);
}

inline void* public_key(const char* kind, const Bytes& pub) {
    auto lib = library();
    if (!lib || pub.size() != 32) {
        return nullptr;
    }
    return lib->new_public(nullptr, kind, nullptr, u(pub), 32);
}

inline std::optional<Bytes> raw_public(const char* kind, const Bytes& secret) {
    Key key(private_key(kind, secret));
    if (!key.p) {
        return std::nullopt;
    }
    unsigned char out[32];
    size_t size = 32;
    if (library()->get_public(key.p, out, &size) != 1 || size != 32) {
        return std::nullopt;
    }
    return Bytes(reinterpret_cast<char*>(out), 32);
}

// Ed25519: the public key of a 32-byte secret, a signature, a check.
inline std::optional<Bytes> sign_public(const Bytes& secret) {
    return raw_public("ED25519", secret);
}

inline std::optional<Bytes> sign(const Bytes& secret, const Bytes& message) {
    Key key(private_key("ED25519", secret));
    if (!key.p) {
        return std::nullopt;
    }
    auto lib = library();
    void* ctx = lib->md_new();
    std::optional<Bytes> result;
    unsigned char out[64];
    size_t size = 64;
    if (ctx && lib->sign_init(ctx, nullptr, nullptr, nullptr, key.p) == 1 &&
        lib->sign(ctx, out, &size, u(message), message.size()) == 1 && size == 64) {
        result = Bytes(reinterpret_cast<char*>(out), 64);
    }
    if (ctx) {
        lib->md_free(ctx);
    }
    return result;
}

inline bool verify(const Bytes& pub, const Bytes& signature, const Bytes& message) {
    if (signature.size() != 64) {
        return false;
    }
    Key key(public_key("ED25519", pub));
    if (!key.p) {
        return false;
    }
    auto lib = library();
    void* ctx = lib->md_new();
    bool ok = ctx && lib->verify_init(ctx, nullptr, nullptr, nullptr, key.p) == 1 &&
              lib->verify(ctx, u(signature), 64, u(message), message.size()) == 1;
    if (ctx) {
        lib->md_free(ctx);
    }
    return ok;
}

// X25519: the public half, and the shared secret (nullopt for an all-zero result, which OpenSSL refuses too).
inline std::optional<Bytes> agree_public(const Bytes& secret) {
    return raw_public("X25519", secret);
}

inline std::optional<Bytes> agree(const Bytes& secret, const Bytes& peer) {
    auto lib = library();
    if (!lib) {
        return std::nullopt;
    }
    Key mine(private_key("X25519", secret)), theirs(public_key("X25519", peer));
    void* ctx = mine.p && theirs.p ? lib->ctx_new(mine.p, nullptr) : nullptr;
    std::optional<Bytes> result;
    unsigned char out[32];
    size_t size = 32;
    if (ctx && lib->derive_init(ctx) == 1 && lib->derive_peer(ctx, theirs.p) == 1 &&
        lib->derive(ctx, out, &size) == 1 && size == 32) {
        Bytes shared(reinterpret_cast<char*>(out), 32);
        if (shared != Bytes(32, '\0')) {
            result = shared;
        }
    }
    if (ctx) {
        lib->ctx_free(ctx);
    }
    return result;
}

} // namespace rgds::run::nearby::crypto
