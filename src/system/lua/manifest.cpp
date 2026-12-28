#include "manifest.h"
#include "lang.h"
#include "system/caps.h"
#include "system/svc.h"
#include "system/users.h"

#include <lvgl.h> // лише LV_SYMBOL_*
#include <nilka.h>

#include <ctype.h>
#include <stdint.h>

#include <atomic>
#include <memory>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace fs = nilka::fs;

namespace luart {

namespace {

constexpr int MAX_LINES = 200; // заголовок довший — далі не читаємо

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && isspace((unsigned char)s[b]))
        b++;
    while (e > b && isspace((unsigned char)s[e - 1]))
        e--;
    return s.substr(b, e - b);
}

// Слова рядка: пробіли розділяють, "..." — одне слово (\" і \\ усередині), key="..." — теж одне
std::vector<std::string> tokens(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && isspace((unsigned char)s[i]))
            i++;
        if (i >= s.size())
            break;
        std::string t;
        bool quoted = false;
        while (i < s.size() && (quoted || !isspace((unsigned char)s[i]))) {
            const char c = s[i++];
            if (c == '"') {
                quoted = !quoted;
            } else if (quoted && c == '\\' && i < s.size()) {
                t += s[i++];
            } else {
                t += c;
            }
        }
        out.push_back(t);
    }
    return out;
}

std::vector<std::string> splitList(const std::string& s) {
    std::vector<std::string> out;
    size_t from = 0;
    while (from <= s.size()) {
        size_t c = s.find(',', from);
        if (c == std::string::npos)
            c = s.size();
        const std::string v = trim(s.substr(from, c - from));
        if (!v.empty())
            out.push_back(v);
        from = c + 1;
    }
    return out;
}

bool isImage(const std::string& v) {
    const size_t dot = v.rfind('.');
    if (dot == std::string::npos)
        return false;
    std::string e = v.substr(dot + 1);
    for (char& c : e)
        c = char(tolower((unsigned char)c));
    return e == "png" || e == "bmp" || e == "jpg" || e == "jpeg";
}

bool parseColor(const std::string& v, uint32_t& rgb) {
    std::string s = trim(v);
    if (!s.empty() && s[0] == '#')
        s = s.substr(1);
    else if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s = s.substr(2);
    if (s.empty() || s.size() > 6)
        return false;
    char* end = nullptr;
    const unsigned long n = strtoul(s.c_str(), &end, 16);
    if (!end || *end)
        return false;
    rgb = uint32_t(n) & 0xFFFFFF;
    return true;
}

std::string formatNumber(double v) {
    char b[32];
    if (fabs(v - llround(v)) < 1e-9)
        snprintf(b, sizeof(b), "%lld", (long long)llround(v));
    else
        snprintf(b, sizeof(b), "%.6g", v);
    return b;
}

void parseConfig(const std::string& rest, Manifest& m) {
    const auto t = tokens(rest);
    if (t.size() < 2)
        return;
    ConfigField f;
    f.key = t[0];
    f.type = t[1];
    for (char& c : f.type)
        c = char(tolower((unsigned char)c));
    if (f.type == "string")
        f.type = "text";
    else if (f.type == "boolean")
        f.type = "bool";
    else if (f.type == "int" || f.type == "float")
        f.type = "number";
    size_t i = 2;
    if (i < t.size() && t[i].find('=') == std::string::npos)
        f.label = t[i++];
    for (; i < t.size(); i++) {
        const size_t eq = t[i].find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = t[i].substr(0, eq), v = t[i].substr(eq + 1);
        if (k == "default")
            f.def = v;
        else if (k == "help")
            f.help = v;
        else if (k == "need")
            f.need = v;
        else if (k == "unit")
            f.unit = v;
        else if (k == "options") {
            f.options = splitList(v);
            f.optionLabels = f.options;
        } else if (k == "from" && !v.empty())
            f.from = v[0] == '/' ? v : fs::join(fs::parent(m.script), v);
        else if (k == "min") {
            f.min = atof(v.c_str());
            f.hasMin = true;
        } else if (k == "max") {
            f.max = atof(v.c_str());
            f.hasMax = true;
        } else if (k == "step")
            f.step = atof(v.c_str());
        else if (k == "maxlen")
            f.maxlen = atoi(v.c_str());
    }
    if (f.label.empty())
        f.label = f.key;
    if (!(f.step > 0))
        f.step = 1;
    if (f.type != "text" && f.type != "password" && f.type != "bool" && f.type != "select" && f.type != "number" &&
        f.type != "color" && f.type != "pin")
        f.type = "text";
    if (f.type == "select" && f.options.empty() && f.from.empty())
        f.type = "text";
    f.def = normalize(f, f.def);
    for (const ConfigField& o : m.config)
        if (o.key == f.key)
            return; // дубль — перший перемагає
    m.config.push_back(std::move(f));
}

// "screen wifi, uart" -> слова
void words(const std::string& s, std::vector<std::string>& out) {
    std::string w;
    for (char c : s + " ") {
        if (isspace((unsigned char)c) || c == ',') {
            if (!w.empty())
                out.push_back(w);
            w.clear();
        } else {
            w += c;
        }
    }
}

// net "Завантажувати мапу"
void parsePermission(const std::string& rest, std::vector<perm::Need>& out) {
    const auto t = tokens(rest);
    if (!t.empty() && perm::wellFormed(t[0]))
        out.push_back({t[0], t.size() > 1 ? t[1] : ""});
}

// gps "Координати GPS" icon=gps
void parseProvides(const std::string& rest, std::vector<perm::Provide>& out) {
    const auto t = tokens(rest);
    if (t.empty())
        return;
    perm::Provide p;
    p.name = t[0];
    for (size_t i = 1; i < t.size(); i++)
        if (t[i].compare(0, 5, "icon=") == 0)
            p.icon = t[i].substr(5);
        else if (t[i] == "config")
            p.config = true;
        else if (p.title.empty())
            p.title = t[i];
    out.push_back(std::move(p));
}

} // namespace

bool headerGoesOn(const std::string& code) {
    size_t from = 0;
    for (int n = 0; n < MAX_LINES; n++) {
        const size_t nl = code.find('\n', from);
        if (nl == std::string::npos)
            return true;
        const std::string l = trim(code.substr(from, nl - from));
        if (n && !l.empty() && l.compare(0, 2, "--") != 0)
            return false;
        from = nl + 1;
    }
    return false;
}

void declaredIn(const std::string& code, std::vector<perm::Need>& needs, std::vector<perm::Provide>& provides) {
    size_t from = 0;
    for (int n = 0; n < MAX_LINES && from < code.size(); n++) {
        size_t nl = code.find('\n', from);
        if (nl == std::string::npos)
            nl = code.size();
        std::string l = trim(code.substr(from, nl - from));
        from = nl + 1;
        if (n == 0 && l.compare(0, 3, "\xEF\xBB\xBF") == 0)
            l = trim(l.substr(3));
        if (l.empty() || (n == 0 && l.compare(0, 2, "#!") == 0))
            continue;
        if (l.compare(0, 2, "--") != 0)
            break;
        l = trim(l.substr(2));
        if (l.compare(0, 9, "@provides") == 0 && l.size() > 9 && isspace((unsigned char)l[9]))
            parseProvides(trim(l.substr(9)), provides);
        else if (l.compare(0, 11, "@permission") == 0 && l.size() > 11 && isspace((unsigned char)l[11]))
            parsePermission(trim(l.substr(11)), needs);
    }
}

const ConfigField* Manifest::field(const std::string& key) const {
    for (const ConfigField& f : config)
        if (f.key == key)
            return &f;
    return nullptr;
}

bool Manifest::runnable() const {
    return sys::missing(needs).empty();
}

std::string Manifest::title() const {
    if (!name.empty())
        return name;
    std::string n = fs::basename(script);
    const size_t dot = n.rfind('.');
    if (dot != std::string::npos && dot > 0)
        n.resize(dot);
    return n;
}

bool readManifest(const std::string& script, Manifest& m) {
    m = Manifest{};
    m.script = script;
    FILE* f = fs::open(script, "r");
    if (!f)
        return false;
    char buf[512];
    for (int n = 0; n < MAX_LINES && fgets(buf, sizeof(buf), f); n++) {
        std::string l = buf;
        const bool cut = !l.empty() && l.back() != '\n' && !feof(f);
        if (cut) { // довгий рядок — решту пропустити
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {
            }
        }
        l = trim(l);
        if (n == 0 && l.compare(0, 2, "#!") == 0)
            continue;
        if (n == 0 && l.compare(0, 3, "\xEF\xBB\xBF") == 0) // BOM
            l = trim(l.substr(3));
        if (l.empty())
            continue;
        if (l.compare(0, 2, "--") != 0)
            break; // код почався
        l = trim(l.substr(2));
        if (l.empty() || l[0] != '@')
            continue;
        size_t sp = 1;
        while (sp < l.size() && !isspace((unsigned char)l[sp]))
            sp++;
        const std::string tag = l.substr(1, sp - 1);
        const std::string rest = trim(l.substr(sp));
        if (tag == "name")
            m.name = rest;
        else if (tag == "desc" || tag == "description")
            m.desc = rest;
        else if (tag == "author")
            m.author = rest;
        else if (tag == "version")
            m.version = rest;
        else if (tag == "icon" && !rest.empty())
            m.icon = isImage(rest) && rest[0] != '/' ? fs::join(fs::parent(script), rest) : rest;
        else if (tag == "config")
            parseConfig(rest, m);
        else if (tag == "type")
            m.type = rest;
        else if (tag == "requires")
            words(rest, m.needs);
        else if (tag == "provides")
            parseProvides(rest, m.provides);
        else if (tag == "permission")
            parsePermission(rest, m.permissions);
    }
    fclose(f);
    // Переклад (lang/<мова>.lua поруч зі скриптом): видимі рядки; значення (key, def, options) — як є
    const auto tr = translations(script);
    if (!tr.empty()) {
        auto t = [&tr](std::string& s) {
            auto it = tr.find(s);
            if (it != tr.end())
                s = it->second;
        };
        t(m.name);
        t(m.desc);
        for (perm::Need& p : m.permissions)
            t(p.reason);
        for (perm::Provide& p : m.provides)
            t(p.title);
        for (ConfigField& c : m.config) {
            t(c.label);
            t(c.help);
            t(c.unit);
            for (std::string& o : c.optionLabels)
                t(o);
        }
    }
    return true;
}

namespace {

// Шлях скрипта без розширення
std::string scriptBase(const std::string& script) {
    const size_t dot = script.rfind('.');
    const size_t slash = script.rfind('/');
    return dot != std::string::npos && (slash == std::string::npos || dot > slash) ? script.substr(0, dot) : script;
}

// Створити всі папки шляху p (сам p — теж)
void mkdirs(const std::string& p) {
    for (size_t i = 1; i <= p.size(); i++)
        if (i == p.size() || p[i] == '/')
            if (!perm::mkdirOwn(p.substr(0, i))) // ~/appdata застосунку закрита, крім своєї теки
                fs::mkdir(p.substr(0, i));
}

} // namespace

std::string appDir(const std::string& script, bool create, const std::string& homeDir) {
    std::string key = scriptBase(script);
    // Застосунок-папка ("/flash/lua/climate/climate.lua") — сама папка: ~/appdata/flash/lua/climate
    const size_t slash = key.rfind('/');
    if (slash != std::string::npos && slash > 0) {
        const size_t prev = key.rfind('/', slash - 1);
        if (prev != std::string::npos && key.compare(prev + 1, slash - prev - 1, key, slash + 1, std::string::npos) == 0)
            key.erase(slash);
    }
    const bool common = homeDir.empty() ? svc::common(script) : homeDir == users::SERVICE_HOME;
    const std::string home = common ? users::SERVICE_HOME : homeDir.empty() ? users::dataHome() : homeDir;
    const std::string root = common || fs::mounted(fs::HOME) ? home + "/appdata" : std::string(fs::FLASH) + "/appdata/" + fs::basename(home);
    const std::string dir = root + key;
    if (create)
        mkdirs(dir);
    return dir;
}

std::string dataDir(const std::string& script) {
    const std::string d = appDir(script) + "/data";
    fs::mkdir(d);
    return d;
}

std::string cacheDir(const std::string& script) {
    const std::string d = appDir(script) + "/cache", tag = d + "/CACHEDIR.TAG";
    fs::mkdir(d);
    fs::Entry e;
    if (!fs::stat(tag, e)) { // Cache Directory Tagging: так кеш впізнають і tar, і restic
        if (FILE* f = fs::open(tag, "wb")) {
            fputs("Signature: 8a477f597d28d172789f06886806bc55\n# Cache of a nilka app: can be deleted any time\n", f);
            fs::close(f);
        }
    }
    return d;
}

std::string dataPath(const std::string& script, const char* ext) {
    // Папка не створюється: її створює той, хто пише (saveConfig, state.save), — порожніх папок в appdata не лишати
    return appDir(script, false) + "/" + (ext[0] == '.' ? ext + 1 : ext); // ".state" -> .../state
}


std::string normalize(const ConfigField& f, const std::string& value) {
    const std::string v = f.type == "text" || f.type == "password" ? value : trim(value);
    if (f.type == "bool") {
        std::string l = v;
        for (char& c : l)
            c = char(tolower((unsigned char)c));
        return l == "true" || l == "1" || l == "on" || l == "yes" ? "true" : "false";
    }
    if (f.type == "number") {
        double d = v.empty() ? (f.hasMin ? f.min : 0) : atof(v.c_str());
        if (f.hasMin && d < f.min)
            d = f.min;
        if (f.hasMax && d > f.max)
            d = f.max;
        return formatNumber(d);
    }
    if (f.type == "select") {
        for (const std::string& o : f.options)
            if (o == v)
                return v;
        return f.options.empty() ? v : f.options[0];
    }
    if (f.type == "pin") { // "ext4" -> "EXT 4"; невідомий (модуль ще не бачили) — як є
        const int p = nilka::ext::pinByName(v);
        return p < 0 ? v : nilka::ext::pinName(p);
    }
    if (f.type == "color") {
        uint32_t rgb = 0;
        parseColor(v, rgb);
        char b[8];
        snprintf(b, sizeof(b), "#%06X", unsigned(rgb));
        return b;
    }
    std::string s = v;
    for (char& c : s)
        if (c == '\n' || c == '\r')
            c = ' ';
    if (f.maxlen > 0 && int(s.size()) > f.maxlen)
        s.resize(size_t(f.maxlen));
    return s;
}

std::string displayValue(const ConfigField& f, const std::string& value) {
    if (f.type == "password")
        return value.empty() ? "-" : "******";
    if (f.type == "bool")
        return value == "true" ? "on" : "off";
    if (f.type == "number" && !f.unit.empty())
        return value + " " + f.unit;
    if (f.type == "select")
        for (size_t i = 0; i < f.options.size() && i < f.optionLabels.size(); i++)
            if (f.options[i] == value)
                return f.optionLabels[i];
    if (value.empty())
        return "-";
    return value;
}

bool mayReadConfig(const std::string& script) {
    if (mayChangeConfig(script) || perm::ownDir(appDir(script, false)))
        return true;
    Manifest m;
    readManifest(script, m);
    return lentConfig(m);
}

// @provides gps "..." config: бібліотека пакета читає приймач від імені будь-якого застосунку з цим дозволом
bool lentConfig(const Manifest& m) {
    if (perm::ownDir(appDir(m.script, false)))
        return false;
    for (const perm::Provide& p : m.provides)
        if (p.config && (!perm::restricted() || perm::state(nilka::os::appTag(), p.name) == perm::Answer::Allow))
            return true;
    return false;
}

bool mayChangeConfig(const std::string& script) {
    if (!svc::common(script) || users::isRoot())
        return true;
    if (perm::restricted() && !perm::ownDir(appDir(script, false)))
        return false; // чужий застосунок
    return users::current() == users::SERVICE_UID || users::isAdmin();
}

namespace {
// Спільні файли закриті від людей; дозволено — ядро ходить туди саме
std::unique_ptr<users::AsRoot> asOwner(const std::string& script, bool may) {
    return std::unique_ptr<users::AsRoot>(may && svc::common(script) ? new users::AsRoot() : nullptr);
}
} // namespace

ConfigValues loadConfig(const Manifest& m) {
    ConfigValues v;
    for (const ConfigField& f : m.config)
        v[f.key] = f.def;
    if (m.config.empty())
        return v;
    const std::string path = dataPath(m.script, ".config");
    const auto owner = asOwner(m.script, mayReadConfig(m.script));
    FILE* f = fs::open(path, "r");
    if (!f)
        return v;
    char buf[512];
    while (fgets(buf, sizeof(buf), f)) {
        std::string l = buf;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
            l.pop_back();
        const size_t eq = l.find('=');
        if (eq == std::string::npos || l[0] == '#')
            continue;
        const std::string k = l.substr(0, eq);
        if (const ConfigField* fd = m.field(k))
            v[k] = normalize(*fd, l.substr(eq + 1));
    }
    fclose(f);
    return v;
}

std::atomic<uint32_t> configSaves{0};

bool saveConfig(const Manifest& m, const ConfigValues& v) {
    if (!mayChangeConfig(m.script))
        return false;
    const std::string path = dataPath(m.script, ".config");
    const auto owner = asOwner(m.script, true);
    mkdirs(fs::parent(path));
    FILE* f = fs::open(path, "w");
    if (!f)
        return false;
    fprintf(f, "# %s — settings (key=value)\n", m.title().c_str());
    for (const ConfigField& fd : m.config) {
        const auto it = v.find(fd.key);
        fprintf(f, "%s=%s\n", fd.key.c_str(), normalize(fd, it != v.end() ? it->second : fd.def).c_str());
    }
    fclose(f);
    configSaves++;
    return true;
}

uint32_t configSerial() {
    return configSaves.load();
}

const char* symbolByName(const std::string& name) {
    static const struct {
        const char* name;
        const char* sym;
    } T[] = {
        {"audio", LV_SYMBOL_AUDIO}, {"video", LV_SYMBOL_VIDEO}, {"list", LV_SYMBOL_LIST}, {"ok", LV_SYMBOL_OK},
        {"close", LV_SYMBOL_CLOSE}, {"power", LV_SYMBOL_POWER}, {"settings", LV_SYMBOL_SETTINGS},
        {"home", LV_SYMBOL_HOME}, {"download", LV_SYMBOL_DOWNLOAD}, {"drive", LV_SYMBOL_DRIVE},
        {"refresh", LV_SYMBOL_REFRESH}, {"mute", LV_SYMBOL_MUTE}, {"volume", LV_SYMBOL_VOLUME_MAX},
        {"image", LV_SYMBOL_IMAGE}, {"tint", LV_SYMBOL_TINT}, {"prev", LV_SYMBOL_PREV}, {"play", LV_SYMBOL_PLAY},
        {"pause", LV_SYMBOL_PAUSE}, {"stop", LV_SYMBOL_STOP}, {"next", LV_SYMBOL_NEXT}, {"eject", LV_SYMBOL_EJECT},
        {"left", LV_SYMBOL_LEFT}, {"right", LV_SYMBOL_RIGHT}, {"plus", LV_SYMBOL_PLUS}, {"minus", LV_SYMBOL_MINUS},
        {"eye", LV_SYMBOL_EYE_OPEN}, {"eye_close", LV_SYMBOL_EYE_CLOSE}, {"warning", LV_SYMBOL_WARNING}, {"shuffle", LV_SYMBOL_SHUFFLE},
        {"up", LV_SYMBOL_UP}, {"down", LV_SYMBOL_DOWN}, {"loop", LV_SYMBOL_LOOP}, {"folder", LV_SYMBOL_DIRECTORY},
        {"upload", LV_SYMBOL_UPLOAD}, {"call", LV_SYMBOL_CALL}, {"cut", LV_SYMBOL_CUT}, {"copy", LV_SYMBOL_COPY},
        {"save", LV_SYMBOL_SAVE}, {"bars", LV_SYMBOL_BARS}, {"envelope", LV_SYMBOL_ENVELOPE},
        {"mail", LV_SYMBOL_ENVELOPE}, {"charge", LV_SYMBOL_CHARGE}, {"paste", LV_SYMBOL_PASTE},
        {"bell", LV_SYMBOL_BELL}, {"keyboard", LV_SYMBOL_KEYBOARD}, {"gps", LV_SYMBOL_GPS}, {"file", LV_SYMBOL_FILE},
        {"wifi", LV_SYMBOL_WIFI}, {"battery", LV_SYMBOL_BATTERY_FULL}, {"usb", LV_SYMBOL_USB},
        {"bluetooth", LV_SYMBOL_BLUETOOTH}, {"trash", LV_SYMBOL_TRASH}, {"edit", LV_SYMBOL_EDIT},
        {"sd", LV_SYMBOL_SD_CARD}, {"game", LV_SYMBOL_SHUFFLE},
    };
    std::string n = name;
    for (char& c : n)
        c = char(tolower((unsigned char)c));
    for (const auto& e : T)
        if (n == e.name)
            return e.sym;
    return nullptr;
}

std::string iconFor(const Manifest& m) {
    if (!m.icon.empty()) {
        fs::Entry st;
        if (m.icon[0] == '/' && fs::stat(m.icon, st) && !st.dir)
            return m.icon;
        if (const char* s = symbolByName(m.icon))
            return s;
    }
    return LV_SYMBOL_PLAY;
}

} // namespace luart
