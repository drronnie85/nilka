#ifdef NILKA_SIM
// Мікрофон у симуляторі — вигаданий (справжній не чіпаємо): «фраза» з кількох складів, пауза, тихий шум. 16 кГц.
#include "../config.h"
#include "../mic.h"
#include "../os.h"

#if NILKA_HAS_MIC

#include <cmath>
#include <cstdlib>

namespace nilka {
namespace mic {
namespace backend {

namespace {
uint32_t t = 0, t0 = 0;
} // namespace

bool begin() {
    t = 0;
    t0 = os::millis();
    return true;
}

int read(int16_t* out, int n) {
    while (uint64_t(os::millis() - t0) * RATE / 1000 < uint64_t(t) + uint64_t(n)) // у темпі справжнього часу
        os::sleepMs(2);
    static const int NOTE[] = {220, 262, 330, 294, 247, 196, 0, 0};
    for (int i = 0; i < n; i++, t++) {
        const uint32_t step = t / (RATE / 4), in = t % (RATE / 4);
        const int f = NOTE[step % 8];
        float v = float(rand() % 200 - 100) / 6000.0f;
        if (f && in < RATE / 5) {
            const float env = sinf(3.14159f * float(in) / (RATE / 5.0f));
            const float p = 6.28318f * float(f) * float(in) / RATE;
            v += env * (0.5f * sinf(p) + 0.25f * sinf(2 * p) + 0.12f * sinf(5 * p));
        }
        out[i] = int16_t(v * 2400 + 300); // тихо й зі зсувом, як у справжнього до підсилення
    }
    return n;
}

void end() {
}

} // namespace backend
} // namespace mic
} // namespace nilka

#endif
#endif
