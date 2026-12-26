#ifdef NILKA_SIM
// Вигаданий міст btbridge для симулятора: розбирає кадри від S3 і відповідає подіями, як справжній.
// Пошук знаходить дві «колонки»; підключення — будь-яка адреса. PCM, що приходить на «колонку», грає через waveOut.
#include "../audio_backend.h"
#include "../btaudio_link.h"
#include "../config.h"
#include "../os.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace nilka {
namespace btaudio {
namespace link {

namespace {
std::mutex m;
std::deque<uint8_t> out; // міст -> S3
std::string peer;
bool streaming = false;
constexpr uint32_t TARGET = 12 * 1024;

void frame(uint8_t type, const void* d, size_t n) {
    std::lock_guard<std::mutex> l(m);
    const uint8_t h[5] = {0xA5, 0x5A, type, uint8_t(n), uint8_t(n >> 8)};
    out.insert(out.end(), h, h + 5);
    uint8_t sum = 0;
    for (size_t i = 0; i < n; i++) {
        out.push_back(static_cast<const uint8_t*>(d)[i]);
        sum += static_cast<const uint8_t*>(d)[i];
    }
    out.push_back(sum);
}

void event(const std::string& s) {
    frame('E', s.data(), s.size());
}

void grant(uint32_t n) {
    frame('G', &n, 4);
}

void later(int ms, void (*fn)()) {
    std::thread([ms, fn] {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        fn();
    }).detach();
}

void command(std::string c) {
    const size_t sp = c.find(' ');
    const std::string arg = sp == std::string::npos ? "" : c.substr(sp + 1);
    c = c.substr(0, sp);
    if (c == "status") {
        event(std::string("state ") + (streaming ? "streaming " : "idle ") + peer);
    } else if (c == "scan") {
        later(2500, [] {
            event("found 11:22:33:44:55:66 -52 JBL Flip 5");
            event("found aa:bb:cc:00:11:22 -71 Kitchen Speaker");
        });
        later(5000, [] { event("scan done"); });
    } else if (c == "connect") {
        if (!arg.empty())
            peer = arg;
        if (peer.empty()) {
            event("error no speaker");
            return;
        }
        event("state connecting " + peer);
        later(1200, [] {
            event("state connected " + peer);
            streaming = true;
            event("state streaming " + peer);
            grant(TARGET);
        });
    } else if (c == "disconnect") {
        streaming = false;
        event("state idle " + peer);
    } else if (c == "forget") {
        streaming = false;
        peer.clear();
        event("state idle");
        event("forgotten");
    }
}

// Розбір кадрів S3 -> міст
struct Parser {
    int st = 0;
    uint8_t type = 0, sum = 0;
    uint16_t len = 0;
    std::string buf;
    void feed(uint8_t b) {
        switch (st) {
            case 0:
                st = b == 0xA5 ? 1 : 0;
                break;
            case 1:
                st = b == 0x5A ? 2 : (b == 0xA5 ? 1 : 0);
                break;
            case 2:
                type = b;
                st = 3;
                break;
            case 3:
                len = b;
                st = 4;
                break;
            case 4:
                len |= uint16_t(b) << 8;
                buf.clear();
                sum = 0;
                st = len ? 5 : 6;
                break;
            case 5:
                buf.push_back(char(b));
                sum += b;
                if (buf.size() == len)
                    st = 6;
                break;
            default:
                st = 0;
                if (b != sum)
                    break;
                if (type == 'C') {
                    command(buf);
                } else if (type == 'P' && streaming) {
                    audio::backend::write(reinterpret_cast<const int16_t*>(buf.data()), buf.size() / 4); // «колонка» = колонки ПК
                    grant(uint32_t(buf.size()));
                }
        }
    }
} parser;
} // namespace

bool begin() {
    later(800, [] { event("ready"); });
    return true;
}

void end() {
    std::lock_guard<std::mutex> l(m);
    out.clear();
}

void write(const uint8_t* data, size_t n) {
    for (size_t i = 0; i < n; i++)
        parser.feed(data[i]);
}

size_t read(uint8_t* data, size_t max) {
    std::lock_guard<std::mutex> l(m);
    size_t n = 0;
    while (n < max && !out.empty()) {
        data[n++] = out.front();
        out.pop_front();
    }
    return n;
}

} // namespace link
} // namespace btaudio
} // namespace nilka

#endif // NILKA_SIM
