#pragma once
// LVGL-порт nilka: дисплей, тач, окремий task для lv_timer_handler і м'ютекс.
// Будь-яка робота з lv_* поза LVGL-таском — тільки під ui::Lock.
#include <lvgl.h>
#include <nilka.h>

#include <functional>

namespace ui {

void begin();

bool lock(uint32_t timeoutMs = UINT32_MAX);
void unlock();

class Lock {
public:
    Lock() {
        lock();
    }
    ~Lock() {
        unlock();
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

lv_display_t* display();
lv_indev_t* touchIndev();
lv_indev_t* encoderIndev(); // ENCODER-indev для lv_group (Rotate / кнопки Лілки)

// Виконати fn у LVGL-таску наступним циклом. Для дій, що видаляють поточний екран
// (відкрити/закрити застосунок) з колбеків його ж віджетів. Викликати з LVGL-таску або під Lock.
void post(std::function<void()> fn);
bool ranOutSince(uint32_t ms); // після моменту ms (os::millis) пам'ять скінчилась в екрана, і застосунки закрито
// Решту поточного руху енкодера (до перерви) не віддавати нікому: рух уже спрацював, time — його остання подія. Під Lock.
void ignoreSpin(uint32_t time);
// Жести енкодера: різкий поворот праворуч — A, ліворуч — B (nilka::input). Особисте "input"/"spin"; load — при вході
bool spinGestures();
void setSpinGestures(bool on);
void loadSpinGestures();

// Поворот екрана 0..3 (x90°), зберігається (prefs "display"/"rot"), наживо (прямокутний — з новими розмірами LVGL).
int rotation();
void setRotation(int r);

// Рядків у буферах рендеру (внутрішня DMA-RAM, виділяються на старті): більше — швидша прокрутка, менше вільної RAM.
// bufferLines(): {діє зараз, буде після перезапуску}; setBufferLines(20 | 30 | 40) — prefs "display"/"buflines"
struct BufferLines {
    int now, saved;
};
BufferLines bufferLines();
bool setBufferLines(int lines);

// Яскравість підсвітки 5..100 % (prefs "display"/"bright"); save=false — лише показати (перегляд у діалозі).
// Плата без керованої підсвітки (Лілка) — brightnessSupported() false, set нічого не робить.
bool brightnessSupported();
// Екран зовсім (панель і підсвітка): вимкнено — кадри LVGL і прямі відкидаються, Lua-шпалери чекають. Керує
// screensaver (бездіяльність, пробудження). Під Lock
void setScreenPower(bool on);
bool screenPowered(); // з будь-якого таску
int brightness();
void setBrightness(int percent, bool save = true);

// Показати кадр повз рендер LVGL (копіювання шматками у внутрішні DMA-буфери). px — повний кадр розміру дисплея,
// RGB565 у порядку байт панелі (LV_COLOR_FORMAT_RGB565_SWAPPED); передається лише прямокутник area (включно).
// Лише якщо scr — активний екран без анімації; інакше false (тоді — lv_obj_invalidate). Блокує до кінця передачі,
// але ui::Lock тримає лише на початку — викликати з окремого таску, паралельно з малюванням.
// Рендерить LVGL у таску, що викликає (смужка під статусбаром), — стек як у LVGL-таску (8+ КБ).
// canvas — об'єкт, що показує цей кадр (його місце на екрані — зсув; під статусбаром кадр складає LVGL).
bool pushFrame(lv_obj_t* scr, lv_obj_t* canvas, const void* px, const lv_area_t& area);
// Рядки y..y+rows-1 на всю ширину без кадру в пам'яті: fill пише їх (RGB565, байти панелі) просто в буфер передачі.
// false — scr не активний, іде анімація або рядків більше, ніж вміщає буфер (maxPushRows). Без Lock.
bool pushRows(lv_obj_t* scr, int32_t y, int32_t rows, const std::function<void(uint16_t*)>& fill);
int32_t maxPushRows();
// Кадри pushFrame з накладкою статусбару йдуть просто зараз (останній < 150 мс тому): зміну статусбару покаже
// наступний кадр сам — LVGL не треба перемальовувати під ним полотно (~40 мс з PSRAM). Під Lock.
bool overlayStreaming();

// Кадр Lua-шпалер (view на lv_layer_bottom, px — кадр розміру view, RGB565_SWAPPED) напряму, з меню звичайного екрана,
// змішаним поверх (знімок екрана; перезйомка зміненої області — коли екран постояв 100 мс) і повідомленням (знімок
// пігулки). false — екран зараз рухається / анімація: тоді перемалювати засобами LVGL (lv_obj_invalidate під
// OwnInvalidation). Без ui::Lock.
bool pushWallpaper(lv_obj_t* view, const void* px, const lv_area_t& area);

// Інвалідації в межах цього об'єкта — наші (кадр шпалер), а не зміна екрана (знімок меню лишається чинним). Під Lock.
struct OwnInvalidation {
    OwnInvalidation();
    ~OwnInvalidation();
    OwnInvalidation(const OwnInvalidation&) = delete;
    OwnInvalidation& operator=(const OwnInvalidation&) = delete;
};

// Зміна накладки над кадром (рух / поява / зникнення повідомлення). Поки кадри йдуть напряму (pushFrame/pushWallpaper
// змішують накладку самі) — без інвалідації LVGL, смугу передасть наступний кадр; інакше — звичайна інвалідація
// (не вважається зміною екрана). Під Lock; зміни робити синхронно (lv_obj_update_layout усередині).
struct QuietOverlayChange {
    QuietOverlayChange();
    ~QuietOverlayChange();
    QuietOverlayChange(const QuietOverlayChange&) = delete;
    QuietOverlayChange& operator=(const QuietOverlayChange&) = delete;

private:
    bool quiet;
};

// Лічильники показаних кадрів (ростуть): домальованих LVGL і переданих pushFrame — для FPS
void frameCounters(uint32_t& lvgl, uint32_t& pushed);

// Час рендера LVGL (від RENDER_START до RENDER_READY, з передачею) з останнього виклику: кадрів, сума і максимум (мс)
struct RenderStats {
    uint32_t frames, totalMs, maxMs;
};
RenderStats takeRenderStats();
std::string screenText(); // написи на екрані: рядки "x y w h вибрано текст" (автотести: симулятор, Lua ui.screen_text)

} // namespace ui
