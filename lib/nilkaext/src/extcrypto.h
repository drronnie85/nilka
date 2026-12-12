// Сполучення extbridge: X25519 (ECDH) + SHA-256 -> ключ LMK для шифрованого ESP-NOW. Лише ESP (mbedtls).
#pragma once

#include <cstddef>
#include <cstdint>

namespace extp {

// Спільний для всіх модулів PMK ESP-NOW (ним шифруються LMK у кадрах керування); секрет — LMK кожної пари.
constexpr uint8_t PMK[16] = {'n', 'i', 'l', 'k', 'a', '-', 'e', 'x', 't', '-', 'p', 'm', 'k', '-', '0', '1'};

struct KeyPair {
    uint8_t priv[32];
    uint8_t pub[32];
};

#if defined(ESP_PLATFORM)
bool genKey(KeyPair& k);
// LMK = SHA256(спільний секрет | "nilka-ext-lmk" | hostMac | modMac)[0..15]
bool deriveLmk(const KeyPair& mine, const uint8_t peerPub[32], const uint8_t hostMac[6], const uint8_t modMac[6],
               uint8_t lmk[16]);
#endif

} // namespace extp
