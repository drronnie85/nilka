#pragma once
// Статусбар поверх усіх застосунків (lv_layer_top).
// Віджет — Lua-застосунок з @type applet, каталог — share/applets (/rom, пакети — /usr, свої — ~/.local; файли чи ярлики; свій >
// пакет > вбудований з тим самим іменем): маніфест, @config, nilka.init/update/draw, nilka.fps — і малює себе сам
// (display.* на прозорому полотні WIDGET_W x WIDGET_H). Кожен віджет — окремий Lua-стан; усі стани веде один таск
// "statusbar" (хост) від імені користувача сеансу: кадр за розкладом (nilka.fps), кадр довший за ліміт — віджет вимкнено.
// Кадр віджета: прозорі краї обрізаються, під нього — пігулка (круглий), далі розкладка:
//   круглий     — дуга вгорі кола, кадр згинається по дузі: центр — на вертикалі, бічні — від нього в боки; що не
//                 влазить (далі за LIMIT) — ховається з дальнього краю, замість нього «...»;
//   прямокутний — смужка HEIGHT зверху (AppManager зсуває під неї вміст застосунків), так само «...».
// Де стоїть віджет (група й порядок) — налаштування хоста (особисте "statusbar": left / center / right — id через
// кому), віджет про це не знає. Чого немає в жодній групі — вимкнено (новий віджет із пакета теж).
// Повноекранні застосунки (App::setFullscreen) статусбар ховають.
#include <stdint.h>

#include <string>
#include <vector>

#include <lvgl.h>

#include "system/lua/widget.h"

namespace ui {
namespace statusbar {

constexpr int32_t HEIGHT = 20; // лише прямокутний екран
constexpr int32_t WIDGET_W = 140, WIDGET_H = 18; // полотно віджета (кадр обрізається до намальованого)

enum class Align : uint8_t { Left, Center, Right };

void begin(); // під Lock, після lv_init; хост запускає вхід (reload)
void setVisible(bool on); // під Lock
void resize(); // змінилась ширина екрана (поворот), під Lock
bool visible(); // під Lock
// Області екрана, які займає видимий статусбар (для прямого виводу кадрів повз LVGL: їх складає LVGL). Під Lock.
void covered(std::vector<lv_area_t>& out);
// Для pushFrame (круглий): version() змінюється, коли вигляд віджетів змінився; pieces() — їхні картинки ARGB8888
// (уже зігнуті) з позиціями на екрані; дійсні до наступної зміни version() (під Lock)
struct Piece {
    const lv_draw_buf_t* buf;
    int32_t x, y;
};
uint32_t version();
void pieces(std::vector<Piece>& out);

// Доступні віджети (без повторів), за назвою. Будь-який таск.
using Info = luart::WidgetInfo;
std::vector<Info> widgets();
// Розстановка (особиста; що не в групах — вимкнено). setLayout — одразу наживо. Будь-який таск.
struct Layout {
    std::vector<std::string> left, center, right;
};
Layout layout();
void setLayout(const Layout& l);
// Перезапустити хост (новий користувач на екрані, нові / видалені віджети). Налаштування віджета (@config) хост
// помічає сам і перезапускає лише його. Будь-який таск.
void reload();

// Віджети застосунків: текстова мітка в групі align (поки живе скрипт). Id > 0; 0 — не вдалося. Під Lock.
int add(const std::string& text, Align align = Align::Right);
void setText(int id, const std::string& text);
void remove(int id);

} // namespace statusbar
} // namespace ui
