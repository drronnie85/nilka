#pragma once
// Хеші, шифрування, кодування. ESP — mbedTLS (AES апаратний), симулятор — Windows CNG (bcrypt).
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace nilka {
namespace crypto {

void md5(const void* data, size_t n, uint8_t out[16]);
void sha256(const void* data, size_t n, uint8_t out[32]);
uint32_t crc32(const void* data, size_t n, uint32_t crc = 0); // як zlib/IEEE

// Хеш частинами: файл будь-якого розміру не тримаємо в пам'яті
class Hash {
public:
    enum Kind { Md5, Sha256, Crc32 };
    explicit Hash(Kind kind);
    ~Hash();
    Hash(const Hash&) = delete;
    Hash& operator=(const Hash&) = delete;
    void update(const void* data, size_t n);
    std::string hex(); // кінець: далі update не діє, повторний виклик — той самий рядок

private:
    struct Impl;
    Impl* d;
    Kind kind;
    uint32_t crc = 0;
    std::string result;
};

void random(void* buf, size_t n); // криптографічно стійкі байти

// AES-CBC без доповнення: n кратне 16, ключ 16/24/32 байти; iv не змінюється. false — неправильний ключ/довжина
bool aesCbc(bool encrypt, const uint8_t* key, size_t keyLen, const uint8_t iv[16], const uint8_t* in, uint8_t* out,
            size_t n);

std::string toHex(const void* data, size_t n);
bool fromHex(const std::string& hex, std::string& out); // false — не hex
std::string base64Encode(const void* data, size_t n);
bool base64Decode(const std::string& s, std::string& out);

} // namespace crypto
} // namespace nilka
