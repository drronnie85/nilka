#pragma once
// Вибір плати: -DNILKA_BOARD_KNOB або -DNILKA_BOARD_LILKA_V2 (див. platformio.ini).
// Кожна плата описує дисплей (NILKA_DISPLAY_*), піни і що є з вводу (NILKA_HAS_KEYS/ENCODER/TOUCH).

#if defined(NILKA_BOARD_LILKA_V2)
#include "boards/lilka_v2.h"
#elif defined(NILKA_BOARD_KNOB)
#include "boards/knob.h"
#else
#error "Плата не вибрана: додай -DNILKA_BOARD_KNOB або -DNILKA_BOARD_LILKA_V2 у build_flags"
#endif

#ifndef NILKA_BATTERY_PIN
#define NILKA_BATTERY_PIN -1 // батареї немає
#define NILKA_BATTERY_MUL 1
#define NILKA_BATTERY_DIV 1
#endif
