#include "settings.h"

#include "apps/luarunner/luarunner.h"

void launchSettings() {
    LuaRunnerApp::launch("/rom/apps/settings/settings.lua");
}
