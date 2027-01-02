#pragma once
// SSH-клієнт: команди ssh, scp, sftp, ssh-keygen, ssh-copy-id (cmd_ssh.cpp). Працює в таску команди оболонки, від її користувача.
//   ~/.ssh/config      — збережені хости (Host, HostName, User, Port, IdentityFile; решту рядків пропускаємо)
//   ~/.ssh/known_hosts — ключі хостів, формат OpenSSH (хешовані імена |1|... не читаємо)
//   ~/.ssh/id_ed25519, id_ecdsa, id_rsa — свої ключі, формат OpenSSH, можна з паролем
#include <memory>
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
    enum Kind { Ed, Ec, Rsa } kind = Ed;
    Bytes blob; // відкритий ключ
    std::string comment;
    bool locked = false; // закрита частина — під паролем (unlock)
    ~UserKey();
    const char* type() const; // "ssh-rsa"
    const char* alg() const; // алгоритм підпису: "rsa-sha2-256"
    int bits() const;
    Bytes sign(const Bytes& data) const; // "" — не вдалося
    std::string line() const; // рядок для authorized_keys (.pub)
    // Пароль ключа. На платі — секунди. false — не той (або файл зіпсовано)
    bool unlock(const std::string& pass);

private:
    friend void generate(UserKey& k);
    friend bool load(const std::string& path, UserKey& k, std::string& err);
    friend bool save(const std::string& path, const UserKey& k, const std::string& pass);
    bool parse(const Bytes& priv); // розшифрована закрита частина
    uint8_t seed[32], pub[32]; // Ed
    nilka::crypto::P256Key ec;
    nilka::crypto::RsaKey rsa;
    Bytes sealed, salt, cipher;
    uint32_t rounds = 0;
};
void generate(UserKey& k); // ed25519
bool load(const std::string& path, UserKey& k, std::string& err); // err порожній — файлу немає
bool save(const std::string& path, const UserKey& k, const std::string& pass = ""); // і path.pub; pass — зашифрувати
int forget(shell::Shell& sh, const std::string& host); // прибрати з known_hosts -> скільки рядків, -1 — помилка запису

// З'єднатися й виконати cmd ("" — оболонка). tty — термінал на тому боці. -> код завершення, 255 — помилка (повідомлено)
int run(shell::Shell& sh, const Target& t, const std::string& cmd, bool tty);

// Підсистема sftp того боку: байти в обидва боки. false — зв'язку більше немає (повідомлено)
class Link {
public:
    virtual ~Link() = default;
    virtual bool write(const Bytes& b) = 0;
    virtual bool read(size_t n, Bytes& out) = 0; // рівно n байт
};
std::unique_ptr<Link> openSftp(shell::Shell& sh, const Target& t); // nullptr — не вдалося (повідомлено)
std::string printable(const std::string& s); // текст від сервера — без керівних символів

// sftpclient.cpp. Копіювання між пристроєм і хостом: один бік — шляхи на хості (відносні — від домашньої папки). -> $?
struct Copy {
    std::vector<std::string> from;
    std::string to;
    bool upload = false, recursive = false, quiet = false;
};
int copy(shell::Shell& sh, const Target& t, const Copy& c);
int browse(shell::Shell& sh, const Target& t, const std::string& dir); // sftp: команди з термінала або stdin

} // namespace ssh
