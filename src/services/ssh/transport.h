#pragma once
// Транспортний шар SSH-2 (RFC 4253), сервер і клієнт: пакети, обмін ключами (повторний — за запитом іншого боку), шифрування.
//   обмін: curve25519-sha256, ecdh-sha2-nistp256 (+ strict kex — захист від Terrapin); ключі хоста: ssh-ed25519,
//   ecdsa-sha2-nistp256, чужі — ще й RSA (від 2048 біт, rsa-sha2-256/512); шифри: aes128/256-gcm@openssh.com, aes128/256-ctr з hmac-sha2-256 (і -etm)
// Усе — з одного таску (сеансу).
#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include <pkcrypto.h>

namespace ssh {

using Bytes = std::string;

// Номери повідомлень (RFC 4250)
constexpr uint8_t MSG_DISCONNECT = 1, MSG_IGNORE = 2, MSG_UNIMPLEMENTED = 3, MSG_DEBUG = 4, MSG_SERVICE_REQUEST = 5,
                  MSG_SERVICE_ACCEPT = 6, MSG_KEXINIT = 20, MSG_NEWKEYS = 21, MSG_ECDH_INIT = 30, MSG_ECDH_REPLY = 31,
                  MSG_AUTH_REQUEST = 50, MSG_AUTH_FAILURE = 51, MSG_AUTH_SUCCESS = 52, MSG_AUTH_BANNER = 53, MSG_AUTH_PK_OK = 60,
                  MSG_AUTH_INFO_REQUEST = 60, MSG_AUTH_INFO_RESPONSE = 61,
                  MSG_GLOBAL_REQUEST = 80, MSG_REQUEST_FAILURE = 82, MSG_OPEN = 90, MSG_OPEN_OK = 91, MSG_OPEN_FAILURE = 92,
                  MSG_WINDOW_ADJUST = 93, MSG_DATA = 94, MSG_EXT_DATA = 95, MSG_EOF = 96, MSG_CLOSE = 97,
                  MSG_CHANNEL_REQUEST = 98, MSG_CHANNEL_SUCCESS = 99, MSG_CHANNEL_FAILURE = 100;

// Складання повідомлення
class Writer {
public:
    Bytes b;
    Writer() = default;
    explicit Writer(uint8_t msg) {
        u8(msg);
    }
    Writer& u8(uint8_t v) {
        b += char(v);
        return *this;
    }
    Writer& u32(uint32_t v) {
        return u8(uint8_t(v >> 24)).u8(uint8_t(v >> 16)).u8(uint8_t(v >> 8)).u8(uint8_t(v));
    }
    Writer& str(const void* p, size_t n) {
        u32(uint32_t(n));
        b.append(static_cast<const char*>(p), n);
        return *this;
    }
    Writer& str(const Bytes& s) {
        return str(s.data(), s.size());
    }
    Writer& mpint(const uint8_t* be, size_t n); // додатне число, старші байти першими
};

// Розбір: вихід за межі — ok = false, далі лише порожні значення
class Reader {
public:
    bool ok = true;
    explicit Reader(const Bytes& b, size_t at = 0) : b(b), p(at) {
    }
    uint8_t u8();
    uint32_t u32();
    Bytes str();
    bool mpint32(uint8_t out[32]); // додатне, до 256 біт

private:
    const Bytes& b;
    size_t p;
};

// Ключі хоста (NVS, простір "ssh"; створюються при першому запуску)
struct HostKeys {
    uint8_t edSeed[32], edPub[32];
    nilka::crypto::P256Key ec;
    Bytes edBlob() const;
    Bytes ecBlob() const;
};

bool supportedKey(const Bytes& alg); // алгоритм підпису: ssh-ed25519, ecdsa-sha2-nistp256, rsa-sha2-256, rsa-sha2-512
Bytes keyType(const Bytes& alg); // його тип ключа: для rsa-sha2-* — ssh-rsa
std::string fingerprint(const Bytes& blob); // "SHA256:..."
// Підпис відкритим ключем у форматі SSH (вхід за ключем). false — чужий тип або підпис не той
bool verifySignature(const Bytes& alg, const Bytes& keyBlob, const Bytes& sigBlob, const Bytes& data);

class Transport {
public:
    Transport(int sock, const HostKeys& keys); // сервер
    Transport(int sock, const std::string& hostAlgs); // клієнт: типи ключа хоста за перевагою ("" — звичайні)
    ~Transport();
    bool pump(bool& active); // прочитати сокет; false — з'єднання закрито
    // Наступне повідомлення для верхнього рівня (kex, ignore, debug — оброблено всередині). false — поки немає
    bool next(Bytes& msg);
    void send(const Bytes& msg); // під час обміну ключами — відкладається
    void disconnect(uint32_t code, const char* text);
    bool dead() const {
        return dead_;
    }
    bool ready() const { // можна слати дані каналу
        return established && !kexing;
    }
    const Bytes& sessionId() const {
        return sid;
    }
    const std::string& error() const {
        return err;
    }
    // Клієнт: ключ хоста (підпис уже перевірено). Чи він той самий, що раніше, — вирішує верхній рівень, до входу
    const Bytes& hostKey() const {
        return hostBlob;
    }

private:
    struct Cipher;
    struct Ephemeral;
    void start();
    void raw(const Bytes& payload); // зашифрувати й надіслати
    bool decode(Bytes& payload); // пакет з inBuf; false — ще не весь (або dead)
    void fail(uint32_t code, const char* text);
    void sendKexInit();
    void onKexInit(const Bytes& m);
    void onEcdhInit(const Bytes& m); // сервер
    void sendEcdhInit(); // клієнт
    void onEcdhReply(const Bytes& m);
    void newKeys(); // K і H готові: NEWKEYS і нові шифри
    Bytes derive(char id, size_t n) const;

    int sock;
    const HostKeys* keys; // nullptr — клієнт
    std::string hostAlgs;
    Bytes hostBlob;
    bool dead_ = false, established = false, kexing = false, gotVersion = false;
    bool closing = false; // сокет закрито, лишилось розібрати буфер
    bool strict = false, skipGuess = false, needInit = false, needNewKeys = false;
    std::string err;
    Bytes inBuf, peerVersion, sid, myInit, peerInit;
    size_t inPos = 0;
    uint32_t seqIn = 0, seqOut = 0;
    bool curve = true;
    std::string hostAlg;
    std::string encIn, encOut, macIn, macOut;
    Bytes kexK, kexH; // K (mpint) і H поточного обміну
    std::unique_ptr<Cipher> rx, tx, nextRx;
    std::unique_ptr<Ephemeral> eph; // клієнт: свій тимчасовий ключ, поки чекаємо відповіді
    size_t pendingLen = 0; // довжина поточного пакета, вже розшифрована (ctr без etm)
    Bytes head; // його перший блок
    std::vector<Bytes> held; // send під час обміну ключами
};

} // namespace ssh
