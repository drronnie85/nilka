#include "luarunner.h"

#include <mutex>
#include <algorithm>
#include <atomic>

#include <nilka.h>

#include "apps/desktop/deskwidgets.h"
#include "services/network/network.h"
#include "system/dialogs/ask.h"
#include "system/lua/manifest.h"
#include "system/appmanager.h"
#include "system/lua/runtime.h"
#include "system/shell/shell.h"
#include "system/i18n.h"
#include "system/imagecodec.h"
#include "system/memguard.h"
#include "system/notify.h"
#include "system/perm.h"
#include "system/screensaver.h"
#include "system/ui.h"
#include "system/users.h"
#include "system/theme.h"

namespace {

constexpr size_t MAX_TEXT = 4000; // скільки символів тримає консоль
constexpr uint32_t WAIT_MS = 2500, WAIT_STEP_MS = 100; // launch: доки звільниться пам'ять попереднього екрана
constexpr uint32_t STACK = NILKA_STACK(24 * 1024, 13 * 1024); // парсер Lua рекурсивний
const lv_color_t COLOR_DIM = lv_color_hex(0x8A929C);

} // namespace

struct LuaRun {
    std::string path;
    std::vector<std::string> args;
    std::atomic<bool> abort{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> ok{false};
    std::atomic<bool> killed{false}; // скрипт був грою (полотно) — без помилки закрити й консоль
    bool quiet = false; // launch(): без консолі
    bool userArgs = false; // аргументи — від користувача (дозволи)
    nilka::os::RecursiveMutex mtx;
    std::shared_ptr<ui::KeepAwake> keep = std::make_shared<ui::KeepAwake>(); // screensaver.inhibit
    std::string pending; // вивід, ще не показаний

    // print скрипта -> pending (+ лог)
    struct Out : shell::Output {
        LuaRun* r;
        explicit Out(LuaRun* r) : r(r) {
        }
        void write(const char* s, size_t n) override {
            if (r->quiet) {
                nilka::os::log("[%s] %.*s", nilka::fs::basename(r->path).c_str(), int(n), s);
                std::lock_guard<nilka::os::RecursiveMutex> g(r->mtx);
                r->pending.append(s, n); // останні рядки — для повідомлення про помилку
                if (r->pending.size() > 512)
                    r->pending.erase(0, r->pending.size() - 512);
                return;
            }
            std::lock_guard<nilka::os::RecursiveMutex> g(r->mtx);
            r->pending.append(s, n);
        }
    };

    // Без PSRAM гра з WiFi може не вміститись. Вимкнути його на час гри — лише за згодою; відповідь діє до перезапуску
    struct NoWifi {
        nilka::os::RecursiveMutex mtx;
        std::vector<std::string> paths;
    };
    static NoWifi& noWifi() {
        static NoWifi n;
        return n;
    }
    static bool withoutWifi(const std::string& path) {
        if (!NILKA_LITE)
            return false;
        std::lock_guard<nilka::os::RecursiveMutex> g(noWifi().mtx);
        const auto& v = noWifi().paths;
        return std::find(v.begin(), v.end(), path) != v.end();
    }
    // Скрипт скінчився через пам'ять -> true, якщо спитали про WiFi
    static bool offerWithoutWifi(const LuaRun& r) {
        if (!NILKA_LITE || !network::enabled() || withoutWifi(r.path))
            return false;
        luart::Manifest m;
        if (!luart::readManifest(r.path, m) || r.path.compare(0, 5, "/rom/") == 0)
            return false;
        for (const std::string& n : m.needs)
            if (n.find("wifi") != std::string::npos)
                return false;
        for (const auto& n : m.permissions)
            if (n.name.compare(0, 3, "net") == 0 || n.name == "location")
                return false;
        ui::post([title = m.title(), path = r.path, args = r.args, userArgs = r.userArgs] {
            ui::ask(ui::tr("Not enough memory"), title + ": " + ui::tr("turn WiFi off while it runs?"), [path, args, userArgs](bool yes) {
                if (!yes)
                    return;
                {
                    std::lock_guard<nilka::os::RecursiveMutex> g(noWifi().mtx);
                    noWifi().paths.push_back(path);
                }
                LuaRunnerApp::launch(path, args, userArgs);
            });
        });
        return true;
    }

    static void task(void* p) {
        // Таск тримає власне посилання: застосунок може закритись раніше, ніж скрипт помітить abort
        auto* holder = static_cast<std::shared_ptr<LuaRun>*>(p);
        std::shared_ptr<LuaRun> r = *holder;
        delete holder;
        nilka::os::setAppTag(0); // новий застосунок — власна мітка (runFile), не того, хто його відкрив
        users::becomeSession(); // від імені того, хто в інтерфейсі

        // Пам'ять до/після — у Serial (шукати витоки: різниця має бути ~0 після закриття полотна)
        const uint32_t started = nilka::os::millis();
        const uint32_t ram0 = nilka::sys::freeHeap(), ps0 = nilka::sys::freePsram();
        nilka::os::log("[lua] start %s: RAM %u KB, PSRAM %u KB free\n", r->path.c_str(), unsigned(ram0 / 1024), unsigned(ps0 / 1024));
        Out out(r.get());
        luart::Context ctx;
        ctx.out = &out;
        ctx.gui = true;
        ctx.keepAwake = r->keep;
        ctx.userArgs = r->userArgs;
        ctx.cwd = nilka::fs::parent(r->path);
        LuaRun* raw = r.get();
        ctx.aborted = [raw] {
            return raw->abort.load();
        };
        struct Radio { // деструктор: WiFi повернеться, хоч би як таск скінчився (і винятком через брак пам'яті)
            bool off;
            explicit Radio(bool off) : off(off) {
                if (off)
                    network::suspend(true);
            }
            ~Radio() {
                back();
            }
            void back() {
                if (off)
                    network::suspend(false);
                off = false;
            }
        } radio(r->quiet && withoutWifi(r->path));
        lua_State* L = r->quiet || memguard::enough(memguard::Kind::App, r->path) ? luart::open(&ctx) : nullptr; // quiet — перевірив launch
        if (L) {
            if (!nilka::os::survive("lua app", [&] { r->ok = luart::runFile(L, r->path, r->args); })) {
                r->ok = false;
                out.printf("%s\n", ui::tr("out of memory"));
            }
            luart::close(L);
            r->killed = ctx.killed.load() || ctx.display; // гра (полотно) — консоль після неї не потрібна
        } else {
            out.printf("%s\n", ui::tr("out of memory"));
        }
        nilka::os::log("[lua] end: RAM %u KB (%+d), PSRAM %u KB (%+d), stack %u free\n", unsigned(nilka::sys::freeHeap() / 1024),
                       int(nilka::sys::freeHeap() / 1024) - int(ram0 / 1024), unsigned(nilka::sys::freePsram() / 1024),
                       int(nilka::sys::freePsram() / 1024) - int(ps0 / 1024), unsigned(nilka::os::stackFree()));
        radio.back();
        r->finished = true;
        if (NILKA_LITE)
            deskwidgets::pause(false); // рядки стола, що на екрані, — перерахувати: скрипт міг щось перемкнути
        if (r->quiet) {
            std::vector<std::string> again;
            const bool relaunch = launched().remove(r->path, &again);
            if (!relaunch && ((!r->ok && ctx.noMemory) || ui::ranOutSince(started)) && offerWithoutWifi(*r)) {
            } else if (!r->ok) { // перший рядок помилки
                std::string m = r->pending;
                const size_t nl = m.find('\n');
                if (nl != std::string::npos)
                    m.resize(nl);
                ui::notify(m.empty() ? nilka::fs::basename(r->path) + ": error" : m, 5000, ui::NotifyKind::Error);
            }
            if (relaunch) // попросили запустити ще раз, поки працював (relaunch)
                LuaRunnerApp::launch(r->path, std::move(again));
        }
    }

    // Запущені launch() (щоб другий тап не відкривав ще один екземпляр)
    struct Launched {
        nilka::os::RecursiveMutex mtx;
        std::vector<std::string> paths;
        std::vector<std::pair<std::string, std::vector<std::string>>> again; // relaunch: після завершення — ще раз
        bool add(const std::string& p) {
            std::lock_guard<nilka::os::RecursiveMutex> g(mtx);
            const bool fresh = std::find(paths.begin(), paths.end(), p) == paths.end();
            if (fresh)
                paths.push_back(p);
            return fresh;
        }
        bool has(const std::string& p) {
            std::lock_guard<nilka::os::RecursiveMutex> g(mtx);
            return std::find(paths.begin(), paths.end(), p) != paths.end();
        }
        // Запланувати повторний запуск; false — зараз не працює (тоді запускати одразу)
        bool later(const std::string& p, std::vector<std::string> args) {
            std::lock_guard<nilka::os::RecursiveMutex> g(mtx);
            const bool running = std::find(paths.begin(), paths.end(), p) != paths.end();
            if (running) {
                for (auto it = again.begin(); it != again.end();)
                    it = it->first == p ? again.erase(it) : it + 1;
                again.push_back({p, std::move(args)});
            }
            return running;
        }
        // -> true і аргументи, якщо треба запустити знову
        bool remove(const std::string& p, std::vector<std::string>* args) {
            bool rerun = false;
            mtx.lock();
            paths.erase(std::remove(paths.begin(), paths.end(), p), paths.end());
            for (auto it = again.begin(); it != again.end(); ++it)
                if (it->first == p) {
                    *args = std::move(it->second);
                    again.erase(it);
                    rerun = true;
                    break;
                }
            mtx.unlock();
            return rerun;
        }
    };
    static bool start(std::shared_ptr<LuaRun>* own) {
        return nilka::os::startTask("lua app", task, own, STACK, 1, 0, true);
    }
    static void refuse(std::shared_ptr<LuaRun>* own) {
        const std::string path = (*own)->path;
        delete own;
        std::vector<std::string> dropped;
        launched().remove(path, &dropped);
        ui::notify(nilka::fs::basename(path) + ": " + ui::tr("out of memory"), 5000, ui::NotifyKind::Error);
    }
    // Пам'яті бракує зараз, але попередній екран чи скрипт, що нас відкрив, ще закривається — спробувати трохи згодом
    struct Wait {
        std::shared_ptr<LuaRun>* own;
        uint32_t since;
    };
    static void onWait(lv_timer_t* t) {
        auto* w = static_cast<Wait*>(lv_timer_get_user_data(t));
        if (!(memguard::ready(memguard::Kind::App) && start(w->own))) {
            if (nilka::os::millis() - w->since < WAIT_MS)
                return;
            memguard::enough(memguard::Kind::App, (*w->own)->path); // у журнал
            refuse(w->own);
            deskwidgets::pause(false);
        } // запустили — рядки повернуться, коли він скінчиться
        delete w;
        lv_timer_delete(t);
    }
    static Launched& launched() {
        static Launched l;
        return l;
    }
};

void LuaRunnerApp::appInfo(const char* what, const std::string& script, const std::string& title) {
    std::vector<std::string> args{what, script};
    if (!title.empty())
        args.push_back(title);
    launch("/rom/apps/appinfo/appinfo.lua", std::move(args));
}

namespace {

struct Alone {
    std::string cmd, title, ok, script;
    std::vector<std::string> args;
    nilka::os::RecursiveMutex mtx;
    std::string line; // останній рядок виводу; під mtx
    std::atomic<bool> done{false}, cancelled{false};
    std::vector<LuaRunnerApp::Fetch> items; // download замість cmd
    int uid = 0;
    bool restricted = false;
};

class AloneApp : public ui::App {
public:
    explicit AloneApp(std::shared_ptr<Alone> a) : App("busy"), a(std::move(a)) {
    }

protected:
    void onCreate() override {
        lv_obj_t* c = content();
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        label(c, 18, a->title);
        line = label(c, 14, "");
        lv_obj_set_style_text_color(line, ui::theme::textDim(), 0);
        timer = lv_timer_create([](lv_timer_t* t) { static_cast<AloneApp*>(lv_timer_get_user_data(t))->tick(); }, 200, this);
    }
    void onDestroy() override {
        lv_timer_delete(timer);
    }
    bool onEvent(const nilka::Event& e) override { // посеред встановлення не вийти
        if (!a->items.empty() && (e.action == nilka::Action::Back || e.action == nilka::Action::Home))
            a->cancelled = true;
        return true;
    }

private:
    static lv_obj_t* label(lv_obj_t* parent, int size, const std::string& text) {
        lv_obj_t* l = lv_label_create(parent);
        lv_obj_set_width(l, lv_pct(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(l, ui::theme::font(size), 0);
        lv_label_set_text(l, text.c_str());
        return l;
    }
    void tick() {
        {
            std::lock_guard<nilka::os::RecursiveMutex> g(a->mtx);
            if (a->line != lv_label_get_text(line))
                lv_label_set_text(line, a->line.c_str());
        }
        if (!a->done)
            return;
        if (a->cancelled && !closeAt) {
            close();
            return;
        }
        if (!closeAt) { // скрипт — коли таск уже віддав свій стек; цей екран — після його: стіл поміж ними не блимає
            closeAt = nilka::os::millis() + 3000;
            LuaRunnerApp::launch(a->script, a->args);
        } else if (ui::AppManager::top() != this || int32_t(nilka::os::millis() - closeAt) > 0) {
            close();
        }
    }
    uint32_t closeAt = 0;
    std::shared_ptr<Alone> a;
    lv_obj_t* line = nullptr;
    lv_timer_t* timer = nullptr;
};

void fetchAll(Alone& a) {
    int tag = 0; // мітка самого застосунку зникла разом із ним
    if (a.restricted) {
        perm::Start s;
        s.script = a.script;
        tag = perm::begin(s);
    }
    nilka::os::setUid(a.uid);
    nilka::os::setAppTag(tag);
    std::string error;
    bool offline = false;
    size_t n = 0;
    for (const LuaRunnerApp::Fetch& f : a.items) {
        {
            std::lock_guard<nilka::os::RecursiveMutex> g(a.mtx);
            a.line = std::to_string(++n) + " / " + std::to_string(a.items.size());
        }
        nilka::os::survive("download", [&] {
            nilka::http::Request r;
            r.url = f.url;
            r.file = f.file + ".part";
            const uint32_t t0 = nilka::os::millis();
            const nilka::http::Response res = nilka::http::execute(r);
            std::string e = res.error;
            if (e.empty() && res.code != 200)
                e = "HTTP " + std::to_string(res.code);
#if NILKA_LITE
            if (e.empty() && f.image) {
                e = ui::image::unpackPng(r.file, f.file);
                nilka::fs::remove(r.file);
            } else
#endif
            if (e.empty() && !nilka::fs::rename(r.file, f.file))
                e = "can't write " + f.file;
            if (!e.empty()) {
                nilka::fs::remove(r.file);
                offline = res.code < 0;
                luart::downloadFailed(f.url, e);
            }
            nilka::os::log("[download] %s: %s, %u ms, RAM %u KB free\n", f.url.c_str(), e.empty() ? "ok" : e.c_str(),
                           unsigned(nilka::os::millis() - t0), unsigned(nilka::sys::freeHeap() / 1024));
            if (!e.empty())
                error = e;
        });
        if (offline) // немає зв'язку — решта теж чекала б до кінця свого часу
            for (size_t i = n; i < a.items.size(); i++)
                luart::downloadFailed(a.items[i].url, error);
        if (a.cancelled || offline)
            break;
    }
    nilka::os::setAppTag(0);
    nilka::os::setUid(0);
    if (tag)
        perm::end(tag);
    if (!error.empty() && !a.cancelled)
        ui::notify(error, 5000, ui::NotifyKind::Error);
}

void aloneTask(void* p) {
    const std::shared_ptr<Alone> a = *static_cast<std::shared_ptr<Alone>*>(p);
    delete static_cast<std::shared_ptr<Alone>*>(p);
    if (!a->items.empty()) {
        fetchAll(*a);
        deskwidgets::pause(false);
        a->done = true;
        return;
    }
    struct Out : shell::Output {
        Alone& a;
        bool fresh = true; // наступний символ починає рядок
        explicit Out(Alone& a) : a(a) {
        }
        void write(const char* s, size_t n) override {
            std::lock_guard<nilka::os::RecursiveMutex> g(a.mtx);
            for (size_t i = 0; i < n; i++) {
                if (s[i] == '\n' || s[i] == '\r') {
                    fresh = true;
                } else {
                    if (fresh)
                        a.line.clear();
                    fresh = false;
                    if (a.line.size() < 200)
                        a.line += s[i];
                }
            }
        }
    } out(*a);
    nilka::os::setAppTag(0);
    int status = 1;
    nilka::os::survive("busy", [&] {
        shell::Shell sh(out);
        sh.exec(a->cmd);
        status = sh.status;
    });
    std::string why;
    {
        std::lock_guard<nilka::os::RecursiveMutex> g(a->mtx);
        why = a->line.compare(0, 5, "pkg: ") == 0 ? a->line.substr(5) : a->line;
    }
    nilka::os::log("[busy] %s: %d\n", a->cmd.c_str(), status);
    if (status == 0)
        ui::notify(a->ok, 2500);
    else
        ui::notify(why.empty() ? std::string(ui::tr("Failed")) : why, 6000, ui::NotifyKind::Error);
    a->done = true;
}

void startAlone(std::shared_ptr<Alone> a) {
    ui::post([a] {
        deskwidgets::pause(true);
        ui::AppManager::open(new AloneApp(a));
        struct Wait {
            std::shared_ptr<Alone> a;
            uint32_t since;
        };
        lv_timer_create([](lv_timer_t* t) { // скрипт ще завершується
            auto* w = static_cast<Wait*>(lv_timer_get_user_data(t));
            if (LuaRun::launched().has(w->a->script) && nilka::os::millis() - w->since < 10000)
                return;
            const int prev = nilka::os::uid();
            nilka::os::setUid(0); // таск успадковує
            auto* own = new std::shared_ptr<Alone>(w->a);
            if (!nilka::os::startTask("lua app", aloneTask, own, STACK, 1, 0, true)) {
                delete own;
                ui::notify(ui::tr("Out of memory"), 5000, ui::NotifyKind::Error);
                deskwidgets::pause(false);
                w->a->done = true;
            }
            nilka::os::setUid(prev);
            delete w;
            lv_timer_delete(t);
        }, 100, new Wait{a, nilka::os::millis()});
    });
}

} // namespace

void LuaRunnerApp::runAlone(const std::string& cmd, const std::string& title, const std::string& ok, const std::string& script,
                            std::vector<std::string> args) {
    auto a = std::make_shared<Alone>();
    a->cmd = cmd;
    a->title = title;
    a->ok = ok;
    a->script = script;
    a->args = std::move(args);
    startAlone(a);
}

void LuaRunnerApp::download(std::vector<Fetch> items, const std::string& title, const std::string& script) {
    auto a = std::make_shared<Alone>();
    a->items = std::move(items);
    a->title = title;
    a->script = script;
    a->uid = nilka::os::uid();
    a->restricted = nilka::os::appTag() != 0;
    startAlone(a);
}
void LuaRunnerApp::relaunch(const std::string& path, std::vector<std::string> args) {
    if (!LuaRun::launched().later(path, args))
        launch(path, std::move(args));
}

void LuaRunnerApp::launch(const std::string& path, std::vector<std::string> args, bool userArgs) {
    if (!LuaRun::launched().add(path)) { // уже відкритий — хоч увімкнути екран (тривога вдруге)
        ui::Lock lock;
        ui::screensaver::wake();
        return;
    }
    auto run = std::make_shared<LuaRun>();
    run->path = path;
    run->args = std::move(args);
    run->quiet = true;
    run->userArgs = userArgs;
    auto* own = new std::shared_ptr<LuaRun>(run);
    if (memguard::ready(memguard::Kind::App) && LuaRun::start(own))
        return;
    nilka::http::closeIdle();
    ui::post([own] {
        deskwidgets::pause(true);
        lv_timer_create(LuaRun::onWait, WAIT_STEP_MS, new LuaRun::Wait{own, nilka::os::millis()});
    });
}

LuaRunnerApp::LuaRunnerApp(std::string path, std::vector<std::string> args)
    : App("lua"), path(std::move(path)), args(std::move(args)) {
}

void LuaRunnerApp::onCreate() {
    lv_obj_t* c = content();
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 4, 0);

    status = lv_label_create(c);
    lv_obj_set_width(status, lv_pct(100));
    lv_obj_set_style_text_font(status, ui::theme::font(14), 0);
    lv_obj_set_style_text_color(status, COLOR_DIM, 0);
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text_fmt(status, LV_SYMBOL_PLAY " %s", nilka::fs::basename(path).c_str());
    // Режим — ПІСЛЯ першого тексту: LVGL 9.3 з LONG_DOT підміняв перші байти збереженим «Text» (текст за замовчуванням)
    lv_label_set_long_mode(status, LV_LABEL_LONG_DOT);

    box = lv_obj_create(c);
    lv_obj_remove_style_all(box);
    lv_obj_set_width(box, lv_pct(100));
    lv_obj_set_flex_grow(box, 1);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_ACTIVE);

    log = lv_label_create(box);
    lv_obj_set_width(log, lv_pct(100));
    lv_obj_set_style_text_font(log, ui::theme::font(14), 0);
    lv_label_set_long_mode(log, LV_LABEL_LONG_WRAP);
    lv_label_set_text(log, "");

    run = std::make_shared<LuaRun>();
    run->path = path;
    run->args = args;
    run->userArgs = true; // запустив користувач з Файлів
    setKeepAwake(run->keep);
    // Ядро 1: на ядрі 0 таск-відправник кадрів display (крутиться в очікуванні DMA) і WiFi
    // Ядро 0: ядро 1 зайняте LVGL і передачею кадрів ("lua push") — малювання йде паралельно з передачею
    auto* own = new std::shared_ptr<LuaRun>(run);
    if (!nilka::os::startTask("lua", LuaRun::task, own, STACK, 1, 0, true)) { // стек у PSRAM: flash — через os::runInternal
        delete own;
        run->pending = std::string(ui::tr("out of memory")) + "\n";
        run->finished = true;
    }
    timer = lv_timer_create(onTimer, 100, this);
}

void LuaRunnerApp::onDestroy() {
    lv_timer_delete(timer);
    run->abort = true; // таск доробить сам і звільнить стан
}

bool LuaRunnerApp::onEvent(const nilka::Event& e) {
    // Прокрутка консолі: енкодер / стрілки
    if (e.action == nilka::Action::Next || e.action == nilka::Action::Prev) {
        const int32_t d = (e.action == nilka::Action::Next ? 1 : -1) * e.count() * 30;
        lv_obj_scroll_by_bounded(box, 0, -d, LV_ANIM_ON);
        return true;
    }
    return false; // Back закриває (і перериває скрипт)
}

void LuaRunnerApp::onTimer(lv_timer_t* t) {
    static_cast<LuaRunnerApp*>(lv_timer_get_user_data(t))->pump();
}

void LuaRunnerApp::pump() {
    const bool finished = run->finished; // до виводу: надруковане перед самим кінцем не загубити
    std::string add;
    run->mtx.lock();
    add.swap(run->pending);
    run->mtx.unlock();

    if (!add.empty()) {
        nilka::os::log("[lua] %s", add.c_str());
        // Внизу консолі? Тоді після додавання теж прокрутимо вниз
        const bool atBottom = lv_obj_get_scroll_bottom(box) <= 4;
        text += add;
        if (text.size() > MAX_TEXT) {
            size_t cut = text.size() - MAX_TEXT;
            const size_t nl = text.find('\n', cut);
            text.erase(0, nl == std::string::npos ? cut : nl + 1);
        }
        lv_label_set_text(log, text.c_str());
        if (atBottom) {
            lv_obj_update_layout(box);
            lv_obj_scroll_by(box, 0, -lv_obj_get_scroll_bottom(box), LV_ANIM_OFF);
        }
    }
    const bool silent = text.find_first_not_of(" \t\r\n") == std::string::npos;
    if (finished && run->ok && (run->killed || silent)) {
        // Гра завершилась (закрили полотно або вийшла сама) або скрипт нічого не вивів (бібліотека, меню) — назад туди,
        // звідки запускали, без порожньої консолі
        close();
        return;
    }
    if (finished && !finishedShown) {
        finishedShown = true;
        lv_label_set_text_fmt(status, "%s %s", run->ok ? LV_SYMBOL_OK : LV_SYMBOL_WARNING, nilka::fs::basename(path).c_str());
    }
}
