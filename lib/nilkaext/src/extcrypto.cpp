// IDF 6 / mbedtls 4: старий mbedtls_ecdh_* приватний -> PSA Crypto (X25519, SHA-256).
#include "extcrypto.h"

#if defined(ESP_PLATFORM)

#include <cstring>
#include <psa/crypto.h>

namespace extp {

namespace {
psa_key_attributes_t x25519Attrs() {
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_MONTGOMERY));
    psa_set_key_bits(&a, 255);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_DERIVE | PSA_KEY_USAGE_EXPORT);
    psa_set_key_algorithm(&a, PSA_ALG_ECDH);
    return a;
}
} // namespace

bool genKey(KeyPair& k) {
    if (psa_crypto_init() != PSA_SUCCESS)
        return false;
    psa_key_attributes_t a = x25519Attrs();
    psa_key_id_t id = 0;
    if (psa_generate_key(&a, &id) != PSA_SUCCESS)
        return false;
    size_t n1 = 0, n2 = 0;
    const bool ok = psa_export_key(id, k.priv, 32, &n1) == PSA_SUCCESS && n1 == 32 &&
                    psa_export_public_key(id, k.pub, 32, &n2) == PSA_SUCCESS && n2 == 32;
    psa_destroy_key(id);
    return ok;
}

bool deriveLmk(const KeyPair& mine, const uint8_t peerPub[32], const uint8_t hostMac[6], const uint8_t modMac[6],
               uint8_t lmk[16]) {
    if (psa_crypto_init() != PSA_SUCCESS)
        return false;
    psa_key_attributes_t a = x25519Attrs();
    psa_key_id_t id = 0;
    if (psa_import_key(&a, mine.priv, 32, &id) != PSA_SUCCESS)
        return false;
    uint8_t buf[32 + 13 + 12];
    size_t n = 0;
    bool ok = psa_raw_key_agreement(PSA_ALG_ECDH, id, peerPub, 32, buf, 32, &n) == PSA_SUCCESS && n == 32;
    psa_destroy_key(id);
    if (ok) {
        memcpy(buf + 32, "nilka-ext-lmk", 13);
        memcpy(buf + 45, hostMac, 6);
        memcpy(buf + 51, modMac, 6);
        uint8_t h[32];
        size_t hl = 0;
        ok = psa_hash_compute(PSA_ALG_SHA_256, buf, sizeof buf, h, sizeof h, &hl) == PSA_SUCCESS && hl == 32;
        memcpy(lmk, h, 16);
    }
    memset(buf, 0, sizeof buf);
    return ok;
}

} // namespace extp

#endif
