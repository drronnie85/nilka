#include "auth.h"

#include <nilka.h>

#include <string>

#include "system/appmanager.h"
#include "system/dialogs/textinput.h"
#include "system/i18n.h"
#include "system/notify.h"
#include "system/ui.h"
#include "system/users.h"

namespace ui {
namespace {

constexpr uint32_t REMEMBER_MS = 5 * 60 * 1000;
bool granted = false;
uint32_t grantedAt = 0;

// Пароль root (як su); вимкнений root — ніхто
bool adminPassword(const std::string& p) {
    return users::check("root", p);
}

} // namespace

void requireAdmin(std::function<void()> action) {
    if (adminGranted()) {
        action();
        return;
    }
    AppManager::open(new TextInput(tr("Root password"), "", TextInput::Password, [action](const std::string& p) {
        if (!adminPassword(p)) {
            nilka::os::sleepMs(1000); // перебір — повільніше
            notify(tr("Wrong password"));
            return;
        }
        granted = true;
        grantedAt = nilka::os::millis();
        post(action); // діалог уже закрився
    }));
}

Menu::Callback adminOnly(Menu::Callback cb) {
    return [cb] {
        requireAdmin(cb);
    };
}

void forgetAdmin() {
    granted = false;
}

bool adminGranted() {
    return users::sessionAdmin() || (granted && nilka::os::millis() - grantedAt < REMEMBER_MS);
}

void grantAdmin() {
    granted = true;
    grantedAt = nilka::os::millis();
}

} // namespace ui
