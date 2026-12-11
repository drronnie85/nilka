#ifdef NILKA_SIM
// Хеші й AES симулятора — Windows CNG (bcrypt.lib).
#include <windows.h>

#include <bcrypt.h>

#include <vector>

#include "../crypto.h"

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

} // namespace crypto
} // namespace nilka
#endif
