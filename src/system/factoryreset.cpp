#include "factoryreset.h"

#include <nilka.h>
#include <string>

#include "system/shell/jobs.h"
#include "system/shell/shell.h"
#if NILKA_HAS_DISPLAY
#include "apps/terminal/terminalapp.h"
#include "system/appmanager.h"
#include "system/ui.h"
#endif

namespace sys {

bool factoryReset(bool keepWifi) {
    const std::string cmd = std::string("reset -y --reboot") + (keepWifi ? " --keep-wifi" : "");
#if NILKA_HAS_DISPLAY
    // На екрані — модальна консоль від root: видно, що стирається, і не закрити посеред скидання
    ui::Lock lock; // кличуть з Lua-таску
    ui::post([cmd] { ui::AppManager::open(new TerminalApp(cmd, "root")); });
    return true;
#else
    return shell::jobs::start(cmd, "/", shell::Shell::defaultEnv(), "reset") != 0;
#endif
}

} // namespace sys
