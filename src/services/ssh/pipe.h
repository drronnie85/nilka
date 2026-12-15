#pragma once
// Канал сеансу між таском SSH (сокет, шифрування) і таском команди: байти в обидва боки. Тримають обидва (shared_ptr) —
// команда може пережити з'єднання.
#include <stdint.h>
#include <string.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <nilka.h>

#include "system/shell/shell.h"

namespace ssh {

struct Pipe {
    static constexpr size_t HIGH_WATER = 16 * 1024; // більше — команда чекає, поки клієнт забере

    std::mutex m;
    std::string out, errOut; // до клієнта: stdout, stderr
    std::string in; // від клієнта
    size_t taken = 0; // прочитано з in після останнього WINDOW_ADJUST
    bool eof = false; // клієнт закрив stdin
    std::atomic<bool> closed{false}; // з'єднання немає
    std::atomic<bool> done{false}; // команда закінчилась
    std::atomic<int> status{0};
    std::atomic<bool> killed{false}; // kill, сигнал від клієнта

    bool stop() const {
        return closed || killed;
    }
    void write(const char* s, size_t n, bool err) {
        std::lock_guard<std::mutex> l(m);
        if (!closed)
            (err ? errOut : out).append(s, n);
    }
    void throttle() { // з таску команди (не сеансу: забирає саме він)
        while (!closed) {
            {
                std::lock_guard<std::mutex> l(m);
                if (out.size() + errOut.size() < HIGH_WATER)
                    return;
            }
            nilka::os::sleepMs(5);
        }
    }
    // До n байт; 0 — поки немає, -1 — кінець вводу або розрив
    int read(void* p, size_t n) {
        std::lock_guard<std::mutex> l(m);
        if (in.empty())
            return eof || closed ? -1 : 0;
        n = n < in.size() ? n : in.size();
        memcpy(p, in.data(), n);
        in.erase(0, n);
        taken += n;
        return int(n);
    }
    // Чекати рівно n байт; false — кінець вводу
    bool readAll(void* p, size_t n) {
        auto* b = static_cast<char*>(p);
        while (n) {
            const int r = stop() ? -1 : read(b, n);
            if (r < 0)
                return false;
            if (r == 0)
                nilka::os::sleepMs(5);
            b += r;
            n -= size_t(r);
        }
        return true;
    }
};

// Вивід команди. crlf — \n -> \r\n (є pty); wait — чекати повільного клієнта (запис — з таску команди)
class PipeOutput : public shell::Output {
public:
    PipeOutput(std::shared_ptr<Pipe> p, bool err, bool crlf, bool wait) : p(std::move(p)), err(err), crlf(crlf), wait(wait) {
    }
    void write(const char* s, size_t n) override {
        if (crlf) {
            std::string b;
            b.reserve(n + 8);
            for (size_t i = 0; i < n; i++) {
                if (s[i] == '\n')
                    b += '\r';
                b += s[i];
            }
            p->write(b.data(), b.size(), err);
        } else {
            p->write(s, n, err);
        }
        if (wait)
            p->throttle();
    }
    std::function<void()> throttle() override { // Terminal кличе поза своїм м'ютексом, з таску команди
        return [q = p] { q->throttle(); };
    }

private:
    std::shared_ptr<Pipe> p;
    bool err, crlf, wait;
};

// Віддалений бік scp -O (-t прийняти, -f віддати): args — вже розгорнуті слова після "scp". -> код завершення
int scp(Pipe& p, const std::vector<std::string>& args, const std::string& cwd);
// Підсистема sftp, поки клієнт не закриє канал; home — від неї відносні шляхи
int sftp(Pipe& p, const std::string& home);

} // namespace ssh
