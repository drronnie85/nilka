#pragma once
// Статусбар поверх усіх застосунків (lv_layer_top). Системні віджети на фіксованих місцях:
//   ліворуч — пам'ять, FPS; по центру — годинник; праворуч — мережа, батарея (+ віджети застосунків у своїх групах).
//   Круглий екран — групи вздовж дуги вгорі кола (центр — на вертикалі, бічні — далі по дузі), кожен віджет
//   повернутий по дотичній. Прямокутний — смужка HEIGHT зверху (AppManager зсуває під неї вміст застосунків).
// Повноекранні застосунки (App::setFullscreen) його ховають. Що показувати — Config (prefs "statusbar").
#include <stdint.h>

#include <string>
#include <vector>

#include <lvgl.h>

namespace ui {
namespace statusbar {

constexpr int32_t HEIGHT = 20; // лише прямокутний екран

enum class Align : uint8_t { Left, Center, Right };

// Режими віджета: Off — сховано. Пам'ять / батарея: Icon — смужка-індикатор, Value — число.
// Годинник / FPS / мережа: Icon — показано.
enum class Mode : uint8_t { Off, Icon, Value };

enum Widget : uint8_t { Memory, Fps, Clock, Extension, Network, Bluetooth, Battery, WidgetCount };

struct Config {
    Mode modes[WidgetCount];
    bool psram = true; // показувати PSRAM поруч із RAM (у тому ж режимі, що й пам'ять)
};

const char* widgetName(Widget w);
int modeCount(Widget w); // скільки режимів має віджет (2 або 3)
const char* modeName(Widget w, Mode m);

void begin(); // під Lock, після lv_init
void setVisible(bool on); // під Lock
void resize(); // змінилась ширина екрана (поворот), під Lock
bool supported(Widget w); // віджет має сенс на цій платі (Bluetooth — лише з NILKA_HAS_BTAUDIO,
                          // Extension — з NILKA_STATUSBAR_EXT)
bool visible(); // під Lock
// Області екрана, які займає видимий статусбар (для прямого виводу кадрів повз LVGL: їх складає LVGL). Під Lock.
void covered(std::vector<lv_area_t>& out);
// Для pushFrame (круглий): version() змінюється, коли вигляд віджетів змінився; pieces() — їхні картинки ARGB8888
// (уже повернуті) з позиціями на екрані; дійсні до наступної зміни version() (під Lock)
struct Piece {
    const lv_draw_buf_t* buf;
    int32_t x, y;
};
uint32_t version();
void pieces(std::vector<Piece>& out);

Config config();
void setConfig(const Config& c); // зберігає в prefs і перебудовує (під Lock)
void reloadConfig(); // перечитати з prefs (новий користувач на екрані), під Lock

// Віджети застосунків: текстова мітка в групі align. Id > 0; 0 — не вдалося. Під Lock.
int add(const std::string& text, Align align = Align::Right);
void setText(int id, const std::string& text);
void remove(int id);

} // namespace statusbar
} // namespace ui
