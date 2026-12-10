// Заглушки, якщо на платі немає вібромотора
#include "vibro.h"
#include "config.h"

#if !NILKA_HAS_VIBRO
namespace nilka {
namespace vibro {
bool available() {
    return false;
}
void begin() {
}
void play(int) {
}
void pulse(uint32_t, int) {
}
void stop() {
}
int reg(uint8_t, int) {
    return -1;
}
} // namespace vibro
} // namespace nilka
#endif
