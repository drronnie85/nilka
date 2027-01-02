#ifndef NILKA_SIM
// IDF 6 / mbedtls 4: старі mbedtls_aes/md5/sha256 приватні -> апаратний AES (esp_aes), MD5 з ROM, SHA-256 через PSA
#include <aes/esp_aes.h>
#include <esp_random.h>
#include <esp_rom_md5.h>
#include <psa/crypto.h>

#include <string.h>

#include "crypto.h"
#include "pkcrypto.h"

namespace nilka {
namespace crypto {

void md5(const void* data, size_t n, uint8_t out[16]) {
    md5_context_t ctx;
    esp_rom_md5_init(&ctx);
    esp_rom_md5_update(&ctx, data, uint32_t(n));
    esp_rom_md5_final(out, &ctx);
}

void sha256(const void* data, size_t n, uint8_t out[32]) {
    psa_crypto_init(); // повторний виклик — нічого не робить
    size_t len = 0;
    psa_hash_compute(PSA_ALG_SHA_256, static_cast<const uint8_t*>(data), n, out, 32, &len);
}

struct Hash::Impl {
    md5_context_t md5;
    psa_hash_operation_t sha;
};

Hash::Hash(Kind k) : d(new Impl), kind(k) {
    d->sha = psa_hash_operation_init();
    if (kind == Md5) {
        esp_rom_md5_init(&d->md5);
    } else if (kind == Sha256) {
        psa_crypto_init();
        psa_hash_setup(&d->sha, PSA_ALG_SHA_256);
    }
}

Hash::~Hash() {
    psa_hash_abort(&d->sha);
    delete d;
}

void Hash::update(const void* data, size_t n) {
    if (!result.empty() || !n)
        return;
    if (kind == Md5)
        esp_rom_md5_update(&d->md5, data, uint32_t(n));
    else if (kind == Sha256)
        psa_hash_update(&d->sha, static_cast<const uint8_t*>(data), n);
    else
        crc = crc32(data, n, crc);
}

std::string Hash::hex() {
    if (!result.empty())
        return result;
    uint8_t h[32];
    size_t n = 4;
    if (kind == Md5) {
        esp_rom_md5_final(h, &d->md5);
        n = 16;
    } else if (kind == Sha256) {
        psa_hash_finish(&d->sha, h, sizeof(h), &n);
    } else {
        for (int i = 0; i < 4; i++)
            h[i] = uint8_t(crc >> (24 - 8 * i));
    }
    return result = toHex(h, n);
}

void random(void* buf, size_t n) {
    esp_fill_random(buf, n);
}

bool aesCbc(bool encrypt, const uint8_t* key, size_t keyLen, const uint8_t iv[16], const uint8_t* in, uint8_t* out,
            size_t n) {
    if ((keyLen != 16 && keyLen != 24 && keyLen != 32) || n % 16)
        return false;
    esp_aes_context ctx;
    esp_aes_init(&ctx);
    int r = esp_aes_setkey(&ctx, key, unsigned(keyLen * 8));
    uint8_t v[16];
    for (int i = 0; i < 16; i++)
        v[i] = iv[i];
    if (r == 0)
        r = esp_aes_crypt_cbc(&ctx, encrypt ? ESP_AES_ENCRYPT : ESP_AES_DECRYPT, n, v, in, out);
    esp_aes_free(&ctx);
    return r == 0;
}

// ---------------------------------------------------------------- pkcrypto.h

void sha512(const void* data, size_t n, uint8_t out[64]) {
    psa_crypto_init();
    size_t len = 0;
    psa_hash_compute(PSA_ALG_SHA_512, static_cast<const uint8_t*>(data), n, out, 64, &len);
}

namespace {

psa_key_id_t importKey(psa_key_type_t type, size_t bits, psa_key_usage_t usage, psa_algorithm_t alg, const uint8_t* k, size_t n) {
    psa_crypto_init();
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, type);
    psa_set_key_bits(&a, bits);
    psa_set_key_usage_flags(&a, usage);
    psa_set_key_algorithm(&a, alg);
    psa_key_id_t id = 0;
    return psa_import_key(&a, k, n, &id) == PSA_SUCCESS ? id : 0;
}

constexpr psa_key_type_t P256_PAIR = PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1);
constexpr psa_key_type_t P256_PUB = PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1);
constexpr psa_algorithm_t ECDSA256 = PSA_ALG_ECDSA(PSA_ALG_SHA_256);

} // namespace

void hmacSha256(const uint8_t* key, size_t keyLen, const void* data, size_t n, uint8_t out[32]) {
    memset(out, 0, 32);
    const psa_key_id_t id = importKey(PSA_KEY_TYPE_HMAC, keyLen * 8, PSA_KEY_USAGE_SIGN_MESSAGE, PSA_ALG_HMAC(PSA_ALG_SHA_256), key, keyLen);
    size_t len = 0;
    psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_256), static_cast<const uint8_t*>(data), n, out, 32, &len);
    psa_destroy_key(id);
}

bool p256Generate(P256Key& k) {
    psa_crypto_init();
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, P256_PAIR);
    psa_set_key_bits(&a, 256);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_EXPORT);
    psa_key_id_t id = 0;
    if (psa_generate_key(&a, &id) != PSA_SUCCESS)
        return false;
    size_t n1 = 0, n2 = 0;
    const bool ok = psa_export_key(id, k.priv, 32, &n1) == PSA_SUCCESS && n1 == 32 &&
                    psa_export_public_key(id, k.pub, 65, &n2) == PSA_SUCCESS && n2 == 65;
    psa_destroy_key(id);
    return ok;
}

bool p256Ecdh(const P256Key& k, const uint8_t peer[65], uint8_t secret[32]) {
    const psa_key_id_t id = importKey(P256_PAIR, 256, PSA_KEY_USAGE_DERIVE, PSA_ALG_ECDH, k.priv, 32);
    size_t n = 0;
    const bool ok = id && psa_raw_key_agreement(PSA_ALG_ECDH, id, peer, 65, secret, 32, &n) == PSA_SUCCESS && n == 32;
    psa_destroy_key(id);
    return ok;
}

bool p256Sign(const P256Key& k, const uint8_t hash[32], uint8_t sig[64]) {
    const psa_key_id_t id = importKey(P256_PAIR, 256, PSA_KEY_USAGE_SIGN_HASH, ECDSA256, k.priv, 32);
    size_t n = 0;
    const bool ok = id && psa_sign_hash(id, ECDSA256, hash, 32, sig, 64, &n) == PSA_SUCCESS && n == 64;
    psa_destroy_key(id);
    return ok;
}

bool p256Verify(const uint8_t pub[65], const uint8_t hash[32], const uint8_t sig[64]) {
    const psa_key_id_t id = importKey(P256_PUB, 256, PSA_KEY_USAGE_VERIFY_HASH, ECDSA256, pub, 65);
    const bool ok = id && psa_verify_hash(id, ECDSA256, hash, 32, sig, 64) == PSA_SUCCESS;
    psa_destroy_key(id);
    return ok;
}

std::string rsaSign(const RsaKey& k, const uint8_t hash[32]) {
    constexpr psa_algorithm_t alg = PSA_ALG_RSA_PKCS1V15_SIGN(PSA_ALG_SHA_256);
    std::string der = k.der();
    const psa_key_id_t id = importKey(PSA_KEY_TYPE_RSA_KEY_PAIR, 0, PSA_KEY_USAGE_SIGN_HASH, alg,
                                      reinterpret_cast<const uint8_t*>(der.data()), der.size());
    memset(&der[0], 0, der.size());
    std::string sig((k.bits() + 7) / 8, '\0');
    size_t n = 0;
    const bool ok = id && psa_sign_hash(id, alg, hash, 32, reinterpret_cast<uint8_t*>(&sig[0]), sig.size(), &n) == PSA_SUCCESS &&
                    n == sig.size();
    psa_destroy_key(id);
    return ok ? sig : "";
}

bool rsaVerify(const RsaKey& k, bool sha512, const uint8_t* hash, const std::string& sig) {
    const psa_algorithm_t alg = PSA_ALG_RSA_PKCS1V15_SIGN(sha512 ? PSA_ALG_SHA_512 : PSA_ALG_SHA_256);
    const std::string der = k.der();
    const psa_key_id_t id = importKey(PSA_KEY_TYPE_RSA_PUBLIC_KEY, 0, PSA_KEY_USAGE_VERIFY_HASH, alg,
                                      reinterpret_cast<const uint8_t*>(der.data()), der.size());
    const bool ok = id && psa_verify_hash(id, alg, hash, sha512 ? 64 : 32, reinterpret_cast<const uint8_t*>(sig.data()), sig.size()) == PSA_SUCCESS;
    psa_destroy_key(id);
    return ok;
}

struct AesCtr::Impl {
    esp_aes_context ctx;
    size_t off = 0;
    uint8_t counter[16], stream[16];
};

AesCtr::AesCtr(const uint8_t* key, size_t keyLen, const uint8_t iv[16]) : d(new Impl) {
    esp_aes_init(&d->ctx);
    esp_aes_setkey(&d->ctx, key, unsigned(keyLen * 8));
    memcpy(d->counter, iv, 16);
    memset(d->stream, 0, 16);
}

AesCtr::~AesCtr() {
    esp_aes_free(&d->ctx);
}

void AesCtr::crypt(const uint8_t* in, uint8_t* out, size_t n) {
    esp_aes_crypt_ctr(&d->ctx, n, &d->off, d->counter, d->stream, in, out);
}

struct AesGcm::Impl {
    psa_key_id_t id;
};

AesGcm::AesGcm(const uint8_t* key, size_t keyLen) : d(new Impl) {
    d->id = importKey(PSA_KEY_TYPE_AES, keyLen * 8, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT, PSA_ALG_GCM, key, keyLen);
}

AesGcm::~AesGcm() {
    psa_destroy_key(d->id);
}

bool AesGcm::seal(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
    size_t len = 0;
    return psa_aead_encrypt(d->id, PSA_ALG_GCM, nonce, 12, aad, aadLen, in, n, out, n + 16, &len) == PSA_SUCCESS && len == n + 16;
}

bool AesGcm::open(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
    size_t len = 0;
    return psa_aead_decrypt(d->id, PSA_ALG_GCM, nonce, 12, aad, aadLen, in, n + 16, out, n, &len) == PSA_SUCCESS && len == n;
}

} // namespace crypto
} // namespace nilka
#endif
