#pragma once
#include "shell.h"

namespace shell {

struct Command {
    const char* name;
    const char* usage;
    void (*fn)(Shell& sh, const Args& args);
};

const Command* findCommand(const std::string& name);
const Command* commands(size_t& count);

} // namespace shell
