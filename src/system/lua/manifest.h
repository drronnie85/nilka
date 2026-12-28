#pragma once
// Маніфест Lua-застосунку — коментарі на початку скрипта (як в awtrix):
//
//   -- @name    Клімат
//   -- @desc    Кондиціонери Home Assistant через MQTT
//   -- @author  nilka
//   -- @version 1.0
//   -- @icon    icon.png            (картинка поруч зі скриптом / абсолютний шлях) або символ: home, bell, wifi...
//   -- @config  host text   "Брокер" default=homeassistant.local maxlen=64 help="Адреса MQTT-брокера"
//   -- @config  port number "Порт"   default=1883 min=1 max=65535
//   -- @config  dark bool   "Темна"  default=true
//   -- @config  mode select "Режим"  default=a options=a,b,c
//   -- @config  pass password "Пароль"
//   -- @config  tint color  "Колір"  default=#2E9BFF
//   -- @config  rx   pin    "RX"     need=in              (пін плати чи модуля розширення: need=in,out,adc,pwm)
//   -- @permission net "Завантажувати мапу"       (дозвіл користувача, system/perm.h; рядок на кожен; net files wifi
//                                                 mic ble pins shell або дозвіл пакета)
//   -- @provides gps "Координати GPS" icon=gps    (сервіс пакета оголошує власний дозвіл: його service.set_status
//                                                 іншим застосункам — лише з ним)
//   -- @requires screen wifi uart|ext  (залізо, system/caps.h; "|" — будь-що; робочий стіл ховає непридатне)
//
// Читається лише суцільний блок коментарів/порожніх рядків на початку файлу (#! першим рядком — можна).
// Значення налаштувань — ~/appdata/<шлях скрипта>/config (рядки key=value), у Lua — глобальна таблиця config.
// Без Lua (LVGL — лише символи): цим користуються й Files / робочий стіл.
#include <stdint.h>

#include <map>
#include <string>
#include <vector>

#include "system/perm.h"

namespace luart {

struct ConfigField {
    std::string key;
    std::string type; // text password bool select number color pin
    std::string label;
    std::string def; // значення за замовчуванням (рядком; color — "#RRGGBB")
    std::string help;
    std::string unit;
    std::vector<std::string> options; // select: значення
    std::string need; // pin: що він має вміти ("in", "out", "adc", "pwm"; через кому)
    std::string from; // select: файл з варіантами (абсолютний шлях) замість options
    std::vector<std::string> optionLabels; // те саме, перекладене (для показу)
    double min = 0, max = 0, step = 1;
    bool hasMin = false, hasMax = false;
    int maxlen = 0;
};

struct Manifest {
    std::string script; // шлях скрипта
    std::string name, desc, author, version;
    std::string icon; // шлях картинки (абсолютний) або назва символу; "" — немає
    std::vector<ConfigField> config;
    std::vector<std::string> needs; // @requires
    std::vector<perm::Need> permissions; // @permission
    std::vector<perm::Provide> provides; // @provides
    std::string type; // @type: "" (= app), "desklet" — віджет стола, "applet" — віджет статусбару
    bool isApp() const {
        return type.empty() || type == "app";
    }
    bool empty() const {
        return name.empty() && desc.empty() && author.empty() && version.empty() && icon.empty() && config.empty() &&
               needs.empty();
    }
    bool runnable() const; // усе з @requires є на пристрої
    const ConfigField* field(const std::string& key) const;
    std::string title() const; // name або ім'я файлу без .lua
};

// false — файл не відкрився (порожній маніфест — true)
bool readManifest(const std::string& script, Manifest& m);

// @permission і @provides у тексті скрипта (архів пакета до встановлення; без перекладів)
bool headerGoesOn(const std::string& code); // code — початок скрипта: заголовок ще не скінчився
void declaredIn(const std::string& code, std::vector<perm::Need>& needs, std::vector<perm::Provide>& provides);

// Папка застосунку: ~/appdata/<шлях скрипта без розширення> ("/flash/lua/bounce.lua" ->
// /home/nilka/appdata/flash/lua/bounce; застосунок-папка "climate/climate.lua" -> .../climate); ~ — users::dataHome()
// (root — від імені nilka) або homeDir; /home недоступна — /flash/appdata/<користувач>/... Усередині: state, config (файли)
// і data/ (дані застосунку, Lua fs.data_dir()). create — створити; без потреби
// не створювати (порожніх папок в appdata не лишати; state/config створюють папку при записі).
std::string appDir(const std::string& script, bool create = true, const std::string& homeDir = "");
std::string dataDir(const std::string& script); // appDir + "/data" (створюється)
std::string cacheDir(const std::string& script); // appDir + "/cache" з CACHEDIR.TAG (створюється): backup його не зберігає
// Файл у папці застосунку: ext ".state" -> appDir/state, ".config" -> appDir/config
std::string dataPath(const std::string& script, const char* ext);

using ConfigValues = std::map<std::string, std::string>;
// Збережені значення поверх значень за замовчуванням (ключі лише з маніфесту)
ConfigValues loadConfig(const Manifest& m);
bool saveConfig(const Manifest& m, const ConfigValues& v);
// Застосунок зі спільним сервісом (svc::common): налаштування одні на пристрій. Читають сам застосунок і той, хто має
// sudo; міняє лише той, хто має sudo (решта — false; у Lua — через ui.require_admin)
bool mayReadConfig(const std::string& script);
bool lentConfig(const Manifest& m); // чужий скрипт, відкритий дозволом (@provides ... config), який застосунок має
bool mayChangeConfig(const std::string& script);
// Лічильник збережень налаштувань (будь-якого скрипта): хост статусбару так помічає, що віджет треба перезапустити
uint32_t configSerial();
// Привести значення до типу поля (число в межах, select — з options, bool — true/false, color — #RRGGBB)
std::string normalize(const ConfigField& f, const std::string& value);
// Текст значення для меню (password — зірочки, bool — on/off)
std::string displayValue(const ConfigField& f, const std::string& value);

// @icon без розширення картинки — символ LVGL за назвою: "home" -> LV_SYMBOL_HOME; nullptr — невідомий
const char* symbolByName(const std::string& name);
// Іконка скрипта для меню: картинка з @icon (якщо файл є), символ з @icon або LV_SYMBOL_PLAY
std::string iconFor(const Manifest& m);

} // namespace luart
