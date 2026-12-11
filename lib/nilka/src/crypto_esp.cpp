#ifndef NILKA_SIM
// IDF 6 / mbedtls 4: старі mbedtls_aes/md5/sha256 приватні -> апаратний AES (esp_aes), MD5 з ROM, SHA-256 через PSA
#include <aes/esp_aes.h>
#include <esp_random.h>
#include <esp_rom_md5.h>
#include <psa/crypto.h>

#include "crypto.h"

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

} // namespace crypto
} // namespace nilka
#endif
