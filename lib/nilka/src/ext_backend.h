#pragma once
// Внутрішнє для ext.cpp: радіо (ESP-NOW / вигаданий модуль у симуляторі) і власні піни плати.
#include <stddef.h>
#include <stdint.h>

#include "ext.h"
#include "extcrypto.h"
#include "extproto.h"
#include "os.h"

namespace nilka {
namespace ext {
namespace backend {

uint64_t nowUs();

// --- радіо: усі виклики — з таску "ext"
struct Rx {
    uint8_t mac[6];
    uint8_t len;
    uint8_t data[extp::MAX_MTU];
};
bool radioStart(os::Signal* wake); // тримає радіо WiFi увімкненим; прийом -> черга + wake
void radioStop();
bool radioReceive(Rx& rx); // неблокуюче
void radioSend(const uint8_t mac[6], const uint8_t* f, size_t n); // юнікаст (шифрований, якщо пір з LMK)
void radioBroadcast(const uint8_t* f, size_t n);
void radioSetPeer(const uint8_t mac[6], const uint8_t* lmk); // lmk == nullptr — без шифрування
void radioRemovePeer(const uint8_t mac[6]);
int radioChannel();
void radioPreferChannel(int ch); // якщо WiFi не підключений — перейти на цей канал
void ownMac(uint8_t mac[6]);
bool genKey(extp::KeyPair& k);
bool deriveLmk(const extp::KeyPair& mine, const uint8_t peerPub[32], const uint8_t hostMac[6],
               const uint8_t modMac[6], uint8_t lmk[16]);

// --- власні піни плати (Лілка): той самий набір повідомлень, відповіді — через reply
using ReplyFn = bool (*)(uint8_t id, const uint8_t* body, size_t len);
bool localSupported();
void localStart(ReplyFn reply); // ліниво при першому використанні
void localHandle(uint8_t id, const uint8_t* body, size_t len);
void localPoll();
bool localPulsing(); // іде захоплення чи відтворення імпульсів
void localStop(); // віддати пам'ять; далі — знову localStart
int64_t localUntilTimerUs();

} // namespace backend
} // namespace ext
} // namespace nilka
