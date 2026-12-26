#include "luarunner.h"

#include <mutex>
#include <algorithm>
#include <atomic>

#include <nilka.h>

#include "system/lua/runtime.h"
#include "system/i18n.h"
#include "system/memguard.h"
#include "system/notify.h"
#include "system/screensaver.h"
#include "system/ui.h"
#include "system/users.h"
#include "system/theme.h"

namespace {

constexpr size_t MAX_TEXT = 4000; // скільки символів тримає консоль
constexpr uint32_t STACK = NILKA_STACK(24 * 1024, 12 * 1024); // парсер Lua рекурсивний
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

    static void task(void* p) {
        // Таск тримає власне посилання: застосунок може закритись раніше, ніж скрипт помітить abort
        auto* holder = static_cast<std::shared_ptr<LuaRun>*>(p);
        std::shared_ptr<LuaRun> r = *holder;
        delete holder;
        nilka::os::setAppTag(0); // новий застосунок — власна мітка (runFile), не того, хто його відкрив
        users::becomeSession(); // від імені того, хто в інтерфейсі

        // Пам'ять до/після — у Serial (шукати витоки: різниця має бути ~0 після закриття полотна)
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
        nilka::os::log("[lua] end: RAM %u KB (%+d), PSRAM %u KB (%+d)\n", unsigned(nilka::sys::freeHeap() / 1024),
                       int(nilka::sys::freeHeap() / 1024) - int(ram0 / 1024), unsigned(nilka::sys::freePsram() / 1024),
                       int(nilka::sys::freePsram() / 1024) - int(ps0 / 1024));
        r->finished = true;
        if (r->quiet) {
            std::vector<std::string> again;
            const bool relaunch = launched().remove(r->path, &again);
            if (!r->ok) { // перший рядок помилки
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
    if (memguard::enough(memguard::Kind::App, path) && nilka::os::startTask("lua app", LuaRun::task, own, STACK, 1, 0, true))
        return;
    delete own;
    std::vector<std::string> dropped;
    LuaRun::launched().remove(path, &dropped);
    ui::notify(nilka::fs::basename(path) + ": " + ui::tr("out of memory"), 5000, ui::NotifyKind::Error);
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
