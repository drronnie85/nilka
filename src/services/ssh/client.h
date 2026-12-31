#pragma once
// SSH-клієнт: команди ssh, ssh-keygen, ssh-copy-id (cmd_ssh.cpp). Працює в таску команди оболонки, від її користувача.
//   ~/.ssh/config      — збережені хости (Host, HostName, User, Port, IdentityFile; решту рядків пропускаємо)
//   ~/.ssh/known_hosts — ключі хостів, формат OpenSSH (хешовані імена |1|... не читаємо)
//   ~/.ssh/id_ed25519, id_ecdsa — свої ключі, формат OpenSSH, без пароля
#include <string>

#include <pkcrypto.h>

#include "system/shell/shell.h"
#include "transport.h"

namespace ssh {

struct Target {
    std::string alias, host, user, identity; // identity — шлях до ключа; "" — звичайні
    int port = 0;
    enum Check { Ask, AcceptNew, Strict } check = Ask; // незнайомий хост: спитати, прийняти, відмовити
};

// Доповнити target з ~/.ssh/config і типовими значеннями; вже задане (прапорці команди) — лишається
void configure(shell::Shell& sh, Target& t);

// Ключ користувача
struct UserKey {
    bool ed = true;
    uint8_t seed[32], pub[32];
    nilka::crypto::P256Key ec;
    std::string comment;
    ~UserKey();
    const char* type() const {
        return ed ? "ssh-ed25519" : "ecdsa-sha2-nistp256";
    }
    Bytes blob() const;
    Bytes sign(const Bytes& data) const; // "" — не вдалося
    std::string line() const; // рядок для authorized_keys (.pub)
};
void generate(UserKey& k); // ed25519
bool load(const std::string& path, UserKey& k, std::string& err); // err порожній — файлу немає
bool save(const std::string& path, const UserKey& k); // і path.pub
int forget(shell::Shell& sh, const std::string& host); // прибрати з known_hosts -> скільки рядків, -1 — помилка запису

// З'єднатися й виконати cmd ("" — оболонка). tty — термінал на тому боці. -> код завершення, 255 — помилка (повідомлено)
int run(shell::Shell& sh, const Target& t, const std::string& cmd, bool tty);

} // namespace ssh
