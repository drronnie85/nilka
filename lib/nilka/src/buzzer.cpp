// Баззер: мелодії й тривалості (спільне), вихід — LEDC (buzzer_esp.cpp) або голос мікшера (audio).
#include "buzzer.h"

#include <atomic>

#include "audio.h"
#include "config.h"
#include "os.h"

namespace nilka {
namespace buzzer {

#if NILKA_HAS_BUZZER && !defined(NILKA_SIM)
// buzzer_esp.cpp
namespace hw {
void begin();
void tone(uint32_t freq);
void off();
} // namespace hw
#define BUZZER_HW 1
#else
#define BUZZER_HW 0
#endif

namespace {
std::atomic<uint32_t> generation{0}; // нова команда скасовує попередню мелодію
std::atomic<bool> busy{false};
os::RecursiveMutex* mtx = nullptr;
audio::Voice voice = 0;

void out(uint32_t freq) { // під mtx
#if BUZZER_HW
    if (freq)
        hw::tone(freq);
    else
        hw::off();
#else
    if (!freq) {
        audio::stop(voice);
        voice = 0;
    } else if (!audio::setFreq(voice, float(freq))) {
        voice = audio::tone(float(freq), 0, audio::Wave::Square, 40);
    }
#endif
}

struct Job {
    uint32_t gen;
    std::vector<Note> notes;
    uint32_t tempo; // 0 — notes[0].size = мілісекунди
};

void task(void* p) {
    Job* job = static_cast<Job*>(p);
    for (const Note& n : job->notes) {
        uint32_t ms;
        if (!job->tempo) {
            ms = uint32_t(n.size);
        } else {
            const int size = n.size < 0 ? -n.size : n.size;
            ms = size ? 60000 / job->tempo / size : 0;
            if (n.size < 0)
                ms += ms / 2;
        }
        {
            mtx->lock();
            if (generation != job->gen) {
                mtx->unlock();
                delete job;
                return;
            }
            out(n.freq);
            mtx->unlock();
        }
        // спимо шматками — щоб швидко помітити скасування
        for (uint32_t t = 0; t < ms && generation == job->gen; t += 5)
            os::sleepMs(ms - t < 5 ? ms - t : 5);
    }
    mtx->lock();
    if (generation == job->gen) {
        out(0);
        busy = false;
    }
    mtx->unlock();
    delete job;
}

void run(std::vector<Note>&& notes, uint32_t tempo) {
    if (!mtx)
        return;
    auto* job = new Job{++generation, std::move(notes), tempo};
    busy = true;
    os::startTask("buzzer", task, job, 3072, 3, -1, true); // стек у PSRAM
}
} // namespace

bool hardware() {
    return BUZZER_HW;
}

bool available() {
    return mtx && (BUZZER_HW || audio::available());
}

void begin() {
    if (mtx)
        return;
#if BUZZER_HW
    hw::begin();
#else
    if (!audio::available())
        return;
#endif
    mtx = new os::RecursiveMutex();
}

void play(uint32_t freq, uint32_t ms) {
    if (!mtx)
        return;
    if (ms) {
        run({{uint16_t(freq), int16_t(ms > 32767 ? 32767 : ms)}}, 0);
        return;
    }
    mtx->lock();
    ++generation;
    busy = freq != 0;
    out(freq);
    mtx->unlock();
}

void playMelody(const std::vector<Note>& melody, uint32_t tempo) {
    if (!melody.empty() && tempo)
        run(std::vector<Note>(melody), tempo);
}

void stop() {
    if (!mtx)
        return;
    mtx->lock();
    ++generation;
    busy = false;
    out(0);
    mtx->unlock();
}

bool playing() {
    return busy;
}

} // namespace buzzer
} // namespace nilka
