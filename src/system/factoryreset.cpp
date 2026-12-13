#include "factoryreset.h"

#include <string>

#include "system/shell/jobs.h"
#include "system/shell/shell.h"

namespace sys {

bool factoryReset(bool keepWifi) {
    const std::string cmd = std::string("reset -y --reboot") + (keepWifi ? " --keep-wifi" : "");
    return shell::jobs::start(cmd, "/", shell::Shell::defaultEnv(), "reset") != 0;
}

} // namespace sys
