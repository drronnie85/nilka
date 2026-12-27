#ifdef NILKA_SIM
// Звук у симуляторі: waveOut (winmm), 44100 Гц стерео 16 біт. Вібромотор — лише лог.
#include "../audio.h"
#include "../audio_backend.h"
#include "../config.h"
#include "../os.h"
#include "../vibro.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>

#include <cstring>

namespace nilka {
namespace audio {
namespace backend {

namespace {
constexpr int BUFS = 6;
constexpr int FRAMES = 1024;
HWAVEOUT out = nullptr;
WAVEHDR hdr[BUFS];
int16_t data[BUFS][FRAMES * 2];
int cur = 0, fill = 0;
} // namespace

bool present() {
    return waveOutGetNumDevs() > 0;
}

void end() {
    if (!out)
        return;
    waveOutReset(out);
    for (WAVEHDR& h : hdr)
        if (h.dwFlags & WHDR_PREPARED)
            waveOutUnprepareHeader(out, &h, sizeof(h));
    waveOutClose(out);
    out = nullptr;
    cur = fill = 0;
}

bool begin() {
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = RATE;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = RATE * 4;
    if (waveOutOpen(&out, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        out = nullptr;
        return false;
    }
    for (int i = 0; i < BUFS; i++) {
        hdr[i] = {};
        hdr[i].lpData = reinterpret_cast<LPSTR>(data[i]);
        hdr[i].dwBufferLength = sizeof(data[i]);
        hdr[i].dwFlags = WHDR_DONE;
    }
    return true;
}

void write(const int16_t* lr, size_t frames) {
    while (frames && out) {
        WAVEHDR& h = hdr[cur];
        while (!(h.dwFlags & WHDR_DONE))
            os::sleepMs(2);
        if (h.dwFlags & WHDR_PREPARED)
            waveOutUnprepareHeader(out, &h, sizeof(h));
        const size_t n = frames < size_t(FRAMES - fill) ? frames : size_t(FRAMES - fill);
        memcpy(data[cur] + fill * 2, lr, n * 4);
        lr += n * 2;
        frames -= n;
        fill += int(n);
        if (fill == FRAMES) {
            h.dwFlags = 0;
            waveOutPrepareHeader(out, &h, sizeof(h));
            waveOutWrite(out, &h, sizeof(h));
            cur = (cur + 1) % BUFS;
            fill = 0;
        }
    }
}

void pause(bool) {
}

void route(bool level) {
    os::log("[audio] route = %d (sim)\n", level ? 1 : 0);
}

} // namespace backend
} // namespace audio

#if NILKA_HAS_VIBRO
namespace vibro {
bool available() {
    return true;
}
void begin() {
}
void play(int effect) {
    os::log("[vibro] effect %d\n", effect);
}
void pulse(uint32_t ms, int strength) {
    os::log("[vibro] pulse %u ms, %d%%\n", unsigned(ms), strength);
}
void stop() {
}
int reg(uint8_t r, int v) {
    os::log("[vibro] reg 0x%02x = %d (sim)\n", r, v);
    return 0;
}
} // namespace vibro
#endif

} // namespace nilka

#endif // NILKA_SIM
