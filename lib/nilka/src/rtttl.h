#pragma once
// RTTTL (рингтони Nokia): "назва:d=4,o=5,b=120:8e6,8p,c#.,2g" — тривалість, нота (a..g, h = b, p — пауза), '#',
// октава, крапка (x1.5). Типово d=4, o=6, b=63 (як у специфікації). Один рядок грає і баззер, і динамік (тон мікшера
// audio потрібної форми хвилі) — так системні звуки працюють на будь-якому пристрої.
#include <cstdint>
#include <string>
#include <vector>

#include "audio.h"

namespace nilka {
namespace rtttl {

struct Tone {
    uint16_t freq; // Гц, 0 — пауза
    uint16_t ms;
};

bool parse(const std::string& text, std::vector<Tone>& out, std::string* name = nullptr, std::string* err = nullptr);

enum class Output : uint8_t { Auto, Speaker, Buzzer }; // Auto — динамік, якщо є, інакше баззер

struct PlayOptions {
    Output output = Output::Auto;
    audio::Wave wave = audio::Wave::Sine; // лише динамік
    int volume = 60;                      // 0..100, лише динамік (поверх загальної гучності)
};

bool available(Output o = Output::Auto);

// Програвач: нова мелодія скасовує попередню того самого програвача. system — голоси мікшера позначаються
// системними (audio::markSystem: кінець скрипта їх не обриває). Баззер один на всіх — останній перемагає.
class Player {
public:
    explicit Player(bool system = false) : system_(system) {}
    // false — нічим грати (немає ні динаміка, ні баззера)
    bool play(const std::vector<Tone>& tones, const PlayOptions& o = {});
    bool play(const std::string& text, const PlayOptions& o = {}, std::string* err = nullptr);
    void stop();
    bool playing() const;

    // для таску програвача
    struct State;
    State* state_ = nullptr;

private:
    bool system_;
    bool usedBuzzer_ = false;
};

// Типовий програвач (Lua rtttl.*)
bool play(const std::vector<Tone>& tones, const PlayOptions& o = {});
bool play(const std::string& text, const PlayOptions& o = {}, std::string* err = nullptr);
void stop();
bool playing();

} // namespace rtttl
} // namespace nilka
