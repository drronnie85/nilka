// LVGL 9 config для nilka. Решта значень — дефолти з lv_conf_internal.h
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_DEPTH 16

// Пам'ять: звичайний malloc (великі блоки йдуть у PSRAM)
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CUSTOM // src/system/lvmem.cpp — у PSRAM
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

// Потоки: блокування робимо самі (nilka::ui::Lock)
#define LV_USE_OS LV_OS_NONE
#define LV_USE_SNAPSHOT 1 // статусбар для pushFrame (ui.cpp)

#define LV_DEF_REFR_PERIOD 16

// Немає пам'яті на об'єкт навіть із запасу (src/system/lvmem.cpp): перезапуск з місцем у crash.log. Типове while(1) — під
// замком екрана — мовчки зависало назавжди разом з усім, що чекає замка
#define LV_ASSERT_HANDLER_INCLUDE <stdlib.h>
#define LV_ASSERT_HANDLER abort();

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 0

// Вбудовані Montserrat LVGL — лише латиниця; свої з тими самими іменами (+ кирилиця): src/system/fonts, tools/gen_fonts.sh
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_MONTSERRAT_20 0
#define LV_FONT_MONTSERRAT_28 0
#define LV_FONT_MONTSERRAT_48 0
#define LV_FONT_CUSTOM_DECLARE \
    LV_FONT_DECLARE(lv_font_montserrat_14) LV_FONT_DECLARE(lv_font_montserrat_20) \
    LV_FONT_DECLARE(lv_font_montserrat_28) LV_FONT_DECLARE(lv_font_montserrat_48)
#define LV_FONT_DEFAULT &lv_font_montserrat_20

// Декодери зображень (system/imagecodec.cpp викликає їх напряму, з пам'яті)
#define LV_USE_LODEPNG 1
#define LV_USE_TJPGD 1
#define LV_USE_GIF 1 // apps/imageviewer (lv_gif)

#endif
