#ifdef NILKA_SIM
// Хеші й AES симулятора — Windows CNG (bcrypt.lib).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <bcrypt.h>

#include <algorithm>
#include <vector>

#include "../crypto.h"
#include "../pkcrypto.h"

namespace nilka {
namespace crypto {

namespace {

void hash(LPCWSTR alg, const void* data, size_t n, uint8_t* out, ULONG outLen) {
    BCRYPT_ALG_HANDLE a = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    if (BCryptOpenAlgorithmProvider(&a, alg, nullptr, 0) != 0)
        return;
    if (BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        BCryptHashData(h, static_cast<PUCHAR>(const_cast<void*>(data)), ULONG(n), 0);
        BCryptFinishHash(h, out, outLen, 0);
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(a, 0);
}

} // namespace

void md5(const void* data, size_t n, uint8_t out[16]) {
    hash(BCRYPT_MD5_ALGORITHM, data, n, out, 16);
}

void sha256(const void* data, size_t n, uint8_t out[32]) {
    hash(BCRYPT_SHA256_ALGORITHM, data, n, out, 32);
}

struct Hash::Impl {
    BCRYPT_ALG_HANDLE a = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
};

Hash::Hash(Kind k) : d(new Impl), kind(k) {
    if (kind != Crc32 && BCryptOpenAlgorithmProvider(&d->a, kind == Md5 ? BCRYPT_MD5_ALGORITHM : BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0)
        BCryptCreateHash(d->a, &d->h, nullptr, 0, nullptr, 0, 0);
}

Hash::~Hash() {
    if (d->h)
        BCryptDestroyHash(d->h);
    if (d->a)
        BCryptCloseAlgorithmProvider(d->a, 0);
    delete d;
}

void Hash::update(const void* data, size_t n) {
    if (!result.empty() || !n)
        return;
    if (kind == Crc32)
        crc = crc32(data, n, crc);
    else
        BCryptHashData(d->h, static_cast<PUCHAR>(const_cast<void*>(data)), ULONG(n), 0);
}

std::string Hash::hex() {
    if (!result.empty())
        return result;
    uint8_t h[32];
    const size_t n = kind == Md5 ? 16 : kind == Sha256 ? 32 : 4;
    if (kind == Crc32)
        for (int i = 0; i < 4; i++)
            h[i] = uint8_t(crc >> (24 - 8 * i));
    else
        BCryptFinishHash(d->h, h, ULONG(n), 0);
    return result = toHex(h, n);
}

void random(void* buf, size_t n) {
    BCryptGenRandom(nullptr, static_cast<PUCHAR>(buf), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
}

bool aesCbc(bool encrypt, const uint8_t* key, size_t keyLen, const uint8_t iv[16], const uint8_t* in, uint8_t* out,
            size_t n) {
    if ((keyLen != 16 && keyLen != 24 && keyLen != 32) || n % 16)
        return false;
    BCRYPT_ALG_HANDLE a = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0)
        return false;
    BCryptSetProperty(a, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_CBC)),
                      sizeof(BCRYPT_CHAIN_MODE_CBC), 0);
    bool ok = BCryptGenerateSymmetricKey(a, &k, nullptr, 0, const_cast<PUCHAR>(key), ULONG(keyLen), 0) == 0;
    if (ok) {
        UCHAR v[16];
        memcpy(v, iv, 16);
        ULONG got = 0;
        std::vector<UCHAR> src(in, in + n);
        ok = (encrypt ? BCryptEncrypt(k, src.data(), ULONG(n), nullptr, v, 16, out, ULONG(n), &got, 0)
                      : BCryptDecrypt(k, src.data(), ULONG(n), nullptr, v, 16, out, ULONG(n), &got, 0)) == 0;
        BCryptDestroyKey(k);
    }
    BCryptCloseAlgorithmProvider(a, 0);
    return ok;
}

// ---------------------------------------------------------------- pkcrypto.h

void sha512(const void* data, size_t n, uint8_t out[64]) {
    hash(BCRYPT_SHA512_ALGORITHM, data, n, out, 64);
}

void hmacSha256(const uint8_t* key, size_t keyLen, const void* data, size_t n, uint8_t out[32]) {
    uint8_t k[64] = {0};
    if (keyLen > 64)
        sha256(key, keyLen, k);
    else
        memcpy(k, key, keyLen);
    std::vector<uint8_t> b(64 + n);
    for (int i = 0; i < 64; i++)
        b[i] = k[i] ^ 0x36;
    memcpy(b.data() + 64, data, n);
    uint8_t o[96];
    for (int i = 0; i < 64; i++)
        o[i] = k[i] ^ 0x5c;
    sha256(b.data(), b.size(), o + 64);
    sha256(o, sizeof(o), out);
}

namespace {

struct Alg {
    BCRYPT_ALG_HANDLE h = nullptr;
    explicit Alg(LPCWSTR name) {
        BCryptOpenAlgorithmProvider(&h, name, nullptr, 0);
    }
    ~Alg() {
        BCryptCloseAlgorithmProvider(h, 0);
    }
};

// Ключ P-256 у форматі CNG: заголовок, X, Y [, d]
BCRYPT_KEY_HANDLE eccKey(BCRYPT_ALG_HANDLE a, ULONG magic, const uint8_t pub[65], const uint8_t* priv) {
    uint8_t b[sizeof(BCRYPT_ECCKEY_BLOB) + 96];
    BCRYPT_ECCKEY_BLOB head = {magic, 32};
    memcpy(b, &head, sizeof(head));
    memcpy(b + sizeof(head), pub + 1, 64);
    if (priv)
        memcpy(b + sizeof(head) + 64, priv, 32);
    BCRYPT_KEY_HANDLE k = nullptr;
    BCryptImportKeyPair(a, nullptr, priv ? BCRYPT_ECCPRIVATE_BLOB : BCRYPT_ECCPUBLIC_BLOB, &k, b,
                        ULONG(sizeof(head) + (priv ? 96 : 64)), 0);
    return k;
}

} // namespace

bool p256Generate(P256Key& k) {
    Alg a(BCRYPT_ECDSA_P256_ALGORITHM);
    BCRYPT_KEY_HANDLE h = nullptr;
    if (BCryptGenerateKeyPair(a.h, &h, 256, 0) != 0)
        return false;
    uint8_t b[sizeof(BCRYPT_ECCKEY_BLOB) + 96];
    ULONG n = 0;
    const bool ok = BCryptFinalizeKeyPair(h, 0) == 0 && BCryptExportKey(h, nullptr, BCRYPT_ECCPRIVATE_BLOB, b, sizeof(b), &n, 0) == 0;
    BCryptDestroyKey(h);
    k.pub[0] = 4;
    memcpy(k.pub + 1, b + sizeof(BCRYPT_ECCKEY_BLOB), 64);
    memcpy(k.priv, b + sizeof(BCRYPT_ECCKEY_BLOB) + 64, 32);
    return ok;
}

bool p256Ecdh(const P256Key& k, const uint8_t peer[65], uint8_t secret[32]) {
    if (peer[0] != 4)
        return false;
    Alg a(BCRYPT_ECDH_P256_ALGORITHM);
    BCRYPT_KEY_HANDLE mine = eccKey(a.h, BCRYPT_ECDH_PRIVATE_P256_MAGIC, k.pub, k.priv);
    BCRYPT_KEY_HANDLE other = eccKey(a.h, BCRYPT_ECDH_PUBLIC_P256_MAGIC, peer, nullptr);
    BCRYPT_SECRET_HANDLE s = nullptr;
    uint8_t le[32];
    ULONG n = 0;
    const bool ok = mine && other && BCryptSecretAgreement(mine, other, &s, 0) == 0 &&
                    BCryptDeriveKey(s, BCRYPT_KDF_RAW_SECRET, nullptr, le, 32, &n, 0) == 0 && n == 32;
    for (int i = 0; i < 32; i++)
        secret[i] = le[31 - i];
    if (s)
        BCryptDestroySecret(s);
    if (mine)
        BCryptDestroyKey(mine);
    if (other)
        BCryptDestroyKey(other);
    return ok;
}

bool p256Sign(const P256Key& k, const uint8_t hash[32], uint8_t sig[64]) {
    Alg a(BCRYPT_ECDSA_P256_ALGORITHM);
    BCRYPT_KEY_HANDLE h = eccKey(a.h, BCRYPT_ECDSA_PRIVATE_P256_MAGIC, k.pub, k.priv);
    ULONG n = 0;
    const bool ok = h && BCryptSignHash(h, nullptr, const_cast<PUCHAR>(hash), 32, sig, 64, &n, 0) == 0 && n == 64;
    if (h)
        BCryptDestroyKey(h);
    return ok;
}

bool p256Verify(const uint8_t pub[65], const uint8_t hash[32], const uint8_t sig[64]) {
    if (pub[0] != 4)
        return false;
    Alg a(BCRYPT_ECDSA_P256_ALGORITHM);
    BCRYPT_KEY_HANDLE h = eccKey(a.h, BCRYPT_ECDSA_PUBLIC_P256_MAGIC, pub, nullptr);
    const bool ok = h && BCryptVerifySignature(h, nullptr, const_cast<PUCHAR>(hash), 32, const_cast<PUCHAR>(sig), 64, 0) == 0;
    if (h)
        BCryptDestroyKey(h);
    return ok;
}

namespace {

BCRYPT_KEY_HANDLE rsaKey(BCRYPT_ALG_HANDLE a, const RsaKey& k) {
    auto trim = [](const std::string& s) { return s.substr(std::min(s.find_first_not_of('\0'), s.size())); };
    const bool priv = !k.d.empty();
    const std::string n = trim(k.n), e = trim(k.e), p = priv ? trim(k.p) : "", q = priv ? trim(k.q) : "";
    BCRYPT_RSAKEY_BLOB head = {ULONG(priv ? BCRYPT_RSAPRIVATE_MAGIC : BCRYPT_RSAPUBLIC_MAGIC), ULONG(k.bits()), ULONG(e.size()),
                               ULONG(n.size()), ULONG(p.size()), ULONG(q.size())};
    std::string b(reinterpret_cast<char*>(&head), sizeof(head));
    b += e + n + p + q;
    BCRYPT_KEY_HANDLE h = nullptr;
    BCryptImportKeyPair(a, nullptr, priv ? BCRYPT_RSAPRIVATE_BLOB : BCRYPT_RSAPUBLIC_BLOB, &h, reinterpret_cast<PUCHAR>(&b[0]), ULONG(b.size()), 0);
    return h;
}

} // namespace

std::string rsaSign(const RsaKey& k, const uint8_t hash[32]) {
    Alg a(BCRYPT_RSA_ALGORITHM);
    BCRYPT_KEY_HANDLE h = rsaKey(a.h, k);
    BCRYPT_PKCS1_PADDING_INFO pad = {BCRYPT_SHA256_ALGORITHM};
    std::string sig((k.bits() + 7) / 8, '\0');
    ULONG n = 0;
    const bool ok = h && BCryptSignHash(h, &pad, const_cast<PUCHAR>(hash), 32, reinterpret_cast<PUCHAR>(&sig[0]), ULONG(sig.size()), &n, BCRYPT_PAD_PKCS1) == 0;
    if (h)
        BCryptDestroyKey(h);
    return ok ? sig : "";
}

bool rsaVerify(const RsaKey& k, bool sha512, const uint8_t* hash, const std::string& sig) {
    Alg a(BCRYPT_RSA_ALGORITHM);
    BCRYPT_KEY_HANDLE h = rsaKey(a.h, k);
    BCRYPT_PKCS1_PADDING_INFO pad = {sha512 ? BCRYPT_SHA512_ALGORITHM : BCRYPT_SHA256_ALGORITHM};
    const bool ok = h && BCryptVerifySignature(h, &pad, const_cast<PUCHAR>(hash), sha512 ? 64 : 32,
                                               reinterpret_cast<PUCHAR>(const_cast<char*>(sig.data())), ULONG(sig.size()), BCRYPT_PAD_PKCS1) == 0;
    if (h)
        BCryptDestroyKey(h);
    return ok;
}

namespace {

struct AesKey {
    Alg a{BCRYPT_AES_ALGORITHM};
    BCRYPT_KEY_HANDLE k = nullptr;
    AesKey(const wchar_t* mode, size_t modeBytes, const uint8_t* key, size_t n) {
        BCryptSetProperty(a.h, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(mode)), ULONG(modeBytes), 0);
        BCryptGenerateSymmetricKey(a.h, &k, nullptr, 0, const_cast<PUCHAR>(key), ULONG(n), 0);
    }
    ~AesKey() {
        BCryptDestroyKey(k);
    }
};

} // namespace

struct AesCtr::Impl {
    AesKey key;
    size_t off = 0;
    uint8_t counter[16], stream[16];
    Impl(const uint8_t* k, size_t n) : key(BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB), k, n) {}
};

AesCtr::AesCtr(const uint8_t* key, size_t keyLen, const uint8_t iv[16]) : d(new Impl(key, keyLen)) {
    memcpy(d->counter, iv, 16);
}

AesCtr::~AesCtr() = default;

void AesCtr::crypt(const uint8_t* in, uint8_t* out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (d->off == 0) {
            ULONG got = 0;
            BCryptEncrypt(d->key.k, d->counter, 16, nullptr, nullptr, 0, d->stream, 16, &got, 0);
            for (int j = 15; j >= 0 && ++d->counter[j] == 0; j--) {
            }
        }
        out[i] = in[i] ^ d->stream[d->off];
        d->off = (d->off + 1) & 15;
    }
}

struct AesGcm::Impl {
    AesKey key;
    Impl(const uint8_t* k, size_t n) : key(BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), k, n) {}
};

AesGcm::AesGcm(const uint8_t* key, size_t keyLen) : d(new Impl(key, keyLen)) {
}

AesGcm::~AesGcm() = default;

static void gcmInfo(BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO& i, const uint8_t* nonce, const uint8_t* aad, size_t aadLen, uint8_t* tag) {
    BCRYPT_INIT_AUTH_MODE_INFO(i);
    i.pbNonce = const_cast<PUCHAR>(nonce);
    i.cbNonce = 12;
    i.pbAuthData = const_cast<PUCHAR>(aad);
    i.cbAuthData = ULONG(aadLen);
    i.pbTag = tag;
    i.cbTag = 16;
}

bool AesGcm::seal(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO i;
    gcmInfo(i, nonce, aad, aadLen, out + n);
    ULONG got = 0;
    return BCryptEncrypt(d->key.k, const_cast<PUCHAR>(in), ULONG(n), &i, nullptr, 0, out, ULONG(n), &got, 0) == 0 && got == n;
}

bool AesGcm::open(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO i;
    gcmInfo(i, nonce, aad, aadLen, const_cast<uint8_t*>(in) + n);
    ULONG got = 0;
    return BCryptDecrypt(d->key.k, const_cast<PUCHAR>(in), ULONG(n), &i, nullptr, 0, out, ULONG(n), &got, 0) == 0 && got == n;
}

} // namespace crypto
} // namespace nilka
#endif
