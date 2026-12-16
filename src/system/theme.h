#pragma once
// Теми інтерфейсу. Тема — папка з описом theme.lua (лише дані: return {...}, читається в порожньому оточенні —
// без функцій, з обмеженням кроків) і файлами (шпалери, мініатюра, згодом звуки):
//   return {
//     name = {en = "Sunset", uk = "Захід"},   -- або рядок
//     base = "light",                          -- dark | light: основа lv_theme_default і типові кольори
//     colors = {primary = 0xFF7A3D, secondary = 0x3DB8FF, text = ..., text_dim = ..., surface = ..., surface2 = ...,
//               move = ..., move_text = ...},  -- пункт меню під час перенесення: підкладка (типово secondary) і текст на ній
//     highlight = true,                        -- вибраний пункт меню: підкладка кольору primary (типово) чи лише текст primary
//     wallpaper = {file = "wallpaper.jpg", fit = "fill"} | {script = "stars.lua"} | {color = 0x102030} | nil (без шпалер),
//     fonts = {[14] = "font14.fnt", [20] = ..., [28] = ..., [48] = ...},  -- tools/mkfont.py; чого немає — Montserrat
//     screensaver = {file = "stars.lua", minutes = 5}, -- заставка (.lua або картинка/GIF); немає — без неї
//     preview = "preview.png",                 -- мініатюра для вибору (типово preview.png, якщо є)
//     sounds = {notify = "rtttl-рядок", screenshot = {file = "sounds/shot.wav", rtttl = "...", wave = "sine"}, ...},
//   }                                          -- події — system/sounds.h; чого немає — звук ОС
// Де шукаються (перша знайдена з тим самим іменем папки перемагає): ~/.local/share/themes, /usr/share/themes
// (пакети: themes/ архіву), /rom/share/themes (вбудовані dark, light).
// Активна тема — особисте налаштування сеансу (users::prefString "ui"/"theme", типово "dark"). Вибір теми ставить і її
// шпалери (set); load() при вході — лише кольори (шпалери вже збережені в налаштуваннях користувача).
// Екрани, створені раніше, перебудовує той, хто кличе (AppManager::rebuild — як при зміні мови).
#include <string>
#include <vector>

#include <lvgl.h>

namespace ui {
namespace theme {

struct Info {
    std::string id;      // ім'я папки
    std::string dir;     // повний шлях папки
    std::string name;    // назва мовою інтерфейсу
    bool light = false;
    std::string preview; // шлях мініатюри або ""
};

// Системний звук теми (system/sounds.h): file — повний шлях або "", rtttl — мелодія (динамік або баззер)
struct SoundSpec {
    std::string file;
    std::string rtttl;
    std::string wave; // square sine triangle saw; "" — типова
};

std::vector<Info> list();
bool sound(const std::string& event, SoundSpec& out); // звук події в активній темі
std::string current();
bool light();
bool highlight();                                      // вибраний пункт меню — на підкладці (інакше — кольором тексту)
void load();                                          // кольори активної теми сеансу
bool set(const std::string& id, std::string* err);    // зберегти, кольори, шпалери й заставка теми (під ui::Lock)

// Шрифт інтерфейсу: size 14 | 20 | 28 | 48 — з активної теми (fonts у theme.lua) або Montserrat
const lv_font_t* font(int size);

lv_color_t text();       // основний текст
lv_color_t textDim();    // значення в меню, підказки
lv_color_t surface();    // панелі, рядки списку, поле вводу
lv_color_t move();       // пункт меню під час перенесення: підкладка (без highlight — текст)
lv_color_t moveText();   // текст на цій підкладці
lv_color_t surface2();   // смужка заголовка, фон шкал

} // namespace theme
} // namespace ui
