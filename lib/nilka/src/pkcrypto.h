#pragma once
// Криптографія для SSH: еліптичні криві, HMAC, потоковий AES-CTR, AES-GCM.
// ESP — PSA / апаратний AES (mbedTLS), симулятор — Windows CNG; Ed25519 — спільний код (ed25519.cpp): mbedTLS його не має.
#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>

namespace nilka {
namespace crypto {

void sha512(const void* data, size_t n, uint8_t out[64]);
void hmacSha256(const uint8_t* key, size_t keyLen, const void* data, size_t n, uint8_t out[32]);
bool equal(const void* a, const void* b, size_t n); // за сталий час

// X25519 (RFC 7748). false — спільний секрет нульовий (неправильний ключ співрозмовника)
void x25519Public(const uint8_t priv[32], uint8_t pub[32]);
bool x25519(const uint8_t priv[32], const uint8_t peer[32], uint8_t secret[32]);

// NIST P-256: pub — нестиснена точка 04 || X || Y; підпис — r || s
struct P256Key {
    uint8_t priv[32];
    uint8_t pub[65];
};
bool p256Generate(P256Key& k);
bool p256Ecdh(const P256Key& k, const uint8_t peer[65], uint8_t secret[32]);
bool p256Sign(const P256Key& k, const uint8_t hash[32], uint8_t sig[64]);
bool p256Verify(const uint8_t pub[65], const uint8_t hash[32], const uint8_t sig[64]);

// Ed25519 (RFC 8032): seed — закритий ключ
void ed25519Public(const uint8_t seed[32], uint8_t pub[32]);
void ed25519Sign(const uint8_t seed[32], const uint8_t pub[32], const void* msg, size_t n, uint8_t sig[64]);
bool ed25519Verify(const uint8_t pub[32], const void* msg, size_t n, const uint8_t sig[64]);

// RSA, підпис PKCS#1 v1.5. Числа — старші байти першими; лише n та e — відкритий ключ
struct RsaKey {
    std::string n, e, d, p, q, iqmp;
    size_t bits() const;
    std::string der() const; // RSAPrivateKey або RSAPublicKey
    ~RsaKey();
};
std::string rsaSign(const RsaKey& k, const uint8_t hash[32]); // SHA-256; "" — не вдалося
bool rsaVerify(const RsaKey& k, bool sha512, const uint8_t* hash, const std::string& sig);

// Ключ із пароля, як у закритих ключах OpenSSH. На платі — секунди (rounds 16..24)
bool bcryptPbkdf(const std::string& pass, const std::string& salt, uint32_t rounds, uint8_t* key, size_t n);

// AES-CTR, лічильник триває між викликами (шматки будь-якої довжини)
class AesCtr {
public:
    AesCtr(const uint8_t* key, size_t keyLen, const uint8_t iv[16]);
    ~AesCtr();
    void crypt(const uint8_t* in, uint8_t* out, size_t n); // in == out можна
    AesCtr(const AesCtr&) = delete;
    AesCtr& operator=(const AesCtr&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// AES-GCM з тегом 16 і nonce 12 байт; in і out — різні буфери
class AesGcm {
public:
    AesGcm(const uint8_t* key, size_t keyLen);
    ~AesGcm();
    // out — n байт шифру + 16 байт тегу
    bool seal(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out);
    // in — n байт шифру + 16 байт тегу; false — підроблено
    bool open(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out);
    AesGcm(const AesGcm&) = delete;
    AesGcm& operator=(const AesGcm&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace crypto
} // namespace nilka
