#include "services.h"

#include <nilka.h>

#include "apps/luaconfig/luaconfig.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/filepicker.h"
#include "system/i18n.h"
#include "system/lua/manifest.h"
#include "system/notify.h"
#include "system/svc.h"
#include "system/ui.h"

namespace fs = nilka::fs;
namespace os = nilka::os;

namespace {

// Стан для показу: вбудований — увімкнено/вимкнено, Lua — стан
const char* stateText(const svc::Info& i) {
    if (i.builtin)
        return ui::tr(i.enabled ? "on" : "off");
    return ui::tr(svc::stateName(i.state));
}

const char* iconOf(const svc::Info& i) {
    if (i.builtin)
        return LV_SYMBOL_SETTINGS;
    switch (i.state) {
    case svc::State::Running:
        return LV_SYMBOL_PLAY;
    case svc::State::Failed:
        return LV_SYMBOL_WARNING;
    case svc::State::Waiting:
    case svc::State::Stopping:
        return LV_SYMBOL_REFRESH;
    default:
        return LV_SYMBOL_STOP;
    }
}

// Довгі дії (перезапуск Lua-сервісу чекає зупинки до 5 с) — не в LVGL-таску
void restartAsync(const std::string& name) {
    struct Arg {
        std::string name;
    };
    os::startTask("svc ui", [](void* p) {
        std::unique_ptr<Arg> a(static_cast<Arg*>(p));
        std::string err;
        if (!svc::restart(a->name, &err))
            ui::notify(err);
    }, new Arg{name}, 6144, 1, 0); // внутрішній стек: пише /etc
}

void report(bool ok, const std::string& err) {
    if (!ok)
        ui::notify(err);
}

} // namespace

// ---------------------------------------------------------------- список

void ServicesApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Services"));
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 500, this);
}

void ServicesApp::onDestroy() {
    lv_timer_delete(timer);
}

void ServicesApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<ServicesApp*>(lv_timer_get_user_data(t));
    if (signature() != self->shown)
        self->rebuild();
}

std::string ServicesApp::signature() {
    std::string s;
    for (const svc::Info& i : svc::list())
        s += i.name + char(i.enabled) + char(i.state) + "|";
    return s;
}

bool ServicesApp::onEvent(const nilka::Event& e) {
    return menu->handle(e);
}

void ServicesApp::rebuild() {
    shown = signature();
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();
    names.clear();
    for (const svc::Info& i : svc::list()) {
        const std::string name = i.name;
        names.push_back(name);
        menu->add(iconOf(i), ui::trPair(i.name.c_str(), stateText(i)).c_str(), [name] {
            ui::AppManager::open(new ServiceApp(name));
        });
    }
    menu->add(LV_SYMBOL_PLUS, ui::tr("Add"), [this] {
        ui::pickFile(ui::tr("Script"), "", {"lua"}, [this](const std::string& p) {
            std::string err;
            const std::string n = svc::add(p, "", &err);
            ui::notify(n.empty() ? err : std::string(ui::tr("Service added")) + ": " + n);
            rebuild();
        });
    });
    menu->select(sel >= 0 && sel < menu->count() ? sel : 0, false);
}

// ---------------------------------------------------------------- сторінка сервісу

void ServiceApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(name.c_str());
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 500, this);
}

void ServiceApp::onDestroy() {
    lv_timer_delete(timer);
}

void ServiceApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<ServiceApp*>(lv_timer_get_user_data(t));
    if (self->signature() != self->shown)
        self->rebuild();
}

std::string ServiceApp::signature() const {
    svc::Info i;
    if (!svc::get(name, i))
        return "-";
    return i.status + char(i.enabled) + char(i.state) + i.restart + std::to_string(i.restarts);
}

void ServiceApp::rebuild() {
    shown = signature();
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();
    svc::Info i;
    if (!svc::get(name, i)) {
        menu->add(LV_SYMBOL_WARNING, ui::tr("Not found"));
        return;
    }
    const std::string n = name;
    if (i.desc != i.script) // без @desc опис — шлях скрипта, він і так нижче
        menu->add(LV_SYMBOL_LIST, i.desc.c_str());
    if (i.status != svc::stateName(i.state) || i.builtin)
        menu->add(iconOf(i), i.status.c_str());

    if (i.builtin) {
        if (i.canStop)
            menu->add(LV_SYMBOL_POWER, ui::trPair("Enabled", ui::tr(i.enabled ? "on" : "off")).c_str(), [n, on = i.enabled] {
                std::string err;
                report(svc::setEnabled(n, !on, &err), err);
            });
    } else {
        const bool run = i.running();
        menu->add(run ? LV_SYMBOL_STOP : LV_SYMBOL_PLAY,
                  ui::trPair(run ? "Stop" : "Start", ui::tr(svc::stateName(i.state))).c_str(), [n, run] {
                      std::string err;
                      report(run ? svc::stop(n, &err) : svc::start(n, &err), err);
                  });
        menu->add(LV_SYMBOL_REFRESH, ui::tr("Restart now"), [n] {
            restartAsync(n);
        });
        const bool boot = i.enabled; // «Boot» — як «Boot: enabled» у `service NAME status`
        menu->add(LV_SYMBOL_HOME, ui::trPair("Boot", ui::tr(boot ? "on" : "off")).c_str(), [n, boot] {
            std::string err; // лише автозапуск, без запуску/зупинки зараз
            report(svc::setBoot(n, !boot, &err), err);
        });
        const std::string policy = i.restart; // «Restart on-failure» — як `service NAME restart-policy`
        menu->add(LV_SYMBOL_LOOP, ui::trPair("Restart", ui::tr(policy.c_str())).c_str(), [n, policy] {
            const char* next = policy == "no" ? "on-failure" : policy == "on-failure" ? "always" : "no";
            std::string err;
            report(svc::setRestart(n, next, &err), err);
        });
        luart::Manifest m;
        if (luart::readManifest(i.script, m) && !m.config.empty()) {
            const std::string script = i.script;
            menu->add(LV_SYMBOL_SETTINGS, ui::tr("Settings"), [script] {
                ui::AppManager::open(new LuaConfigApp(script));
            });
        }
        menu->add(LV_SYMBOL_FILE, i.script.c_str());
        menu->add(LV_SYMBOL_TRASH, ui::tr("Remove"), [this, n] {
            ui::ask(ui::tr("Remove service?"), n, [this, n](bool yes) {
                if (!yes)
                    return;
                std::string err;
                report(svc::remove(n, &err), err);
                close();
            }, false);
        });
    }
    menu->select(sel >= 0 && sel < menu->count() ? sel : 0, false);
}
