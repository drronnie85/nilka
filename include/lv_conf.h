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
#define LV_USE_FONT_COMPRESSED 1
#if defined(NILKA_LITE) && NILKA_LITE // гліфи 48 — стиснені (tools/font_lite.py)
#define NILKA_FONT_MONTSERRAT_48 0
#else
#define NILKA_FONT_MONTSERRAT_48_LITE 0
#endif
#define LV_FONT_CUSTOM_DECLARE \
    LV_FONT_DECLARE(lv_font_montserrat_14) LV_FONT_DECLARE(lv_font_montserrat_20) \
    LV_FONT_DECLARE(lv_font_montserrat_28) LV_FONT_DECLARE(lv_font_montserrat_48)
#define LV_FONT_DEFAULT &lv_font_montserrat_20

// Чого не вживаємо — не збирати: віджети тягне за собою тема LVGL, навіть якщо їх ніхто не створює (разом ~100 КБ прошивки)
#define LV_USE_ANIMIMG 0
#define LV_USE_CALENDAR 0
#define LV_USE_CHART 0
#define LV_USE_DROPDOWN 0
#define LV_USE_IMAGEBUTTON 0
#define LV_USE_KEYBOARD 0
#define LV_USE_LED 0
#define LV_USE_LINE 0
#define LV_USE_LIST 0
#define LV_USE_MENU 0
#define LV_USE_MSGBOX 0
#define LV_USE_ROLLER 0
#define LV_USE_SCALE 0
#define LV_USE_SPAN 0
#define LV_USE_SPINBOX 0
#define LV_USE_SPINNER 0
#define LV_USE_SWITCH 0
#define LV_USE_TABLE 0
#define LV_USE_TABVIEW 0
#define LV_USE_TEXTAREA 0
#define LV_USE_TILEVIEW 0
#define LV_USE_WIN 0
#define LV_USE_GRID 0
// Формати, в які й з яких LVGL тут ніколи не малює (є RGB565, RGB565_SWAPPED, RGB565A8, ARGB8888, A8)
#define LV_DRAW_SW_SUPPORT_RGB888 0
#define LV_DRAW_SW_SUPPORT_XRGB8888 0
#define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 0
#define LV_DRAW_SW_SUPPORT_L8 0
#define LV_DRAW_SW_SUPPORT_AL88 0
#define LV_DRAW_SW_SUPPORT_I1 0

// Декодери зображень (system/imagecodec.cpp викликає їх напряму, з пам'яті)
#define LV_USE_LODEPNG 1
#define LV_USE_TJPGD 1
#define LV_USE_GIF 1 // apps/imageviewer (lv_gif)

#endif
