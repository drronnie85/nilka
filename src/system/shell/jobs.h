#pragma once
// Фонові команди оболонки: `cmd &`, завдання cron. Кожна — окремий таск з власною Shell (копія cwd і змінних),
// вивід — у системний лог рядками "[job PID] ..." (dmesg, /var/log/messages). Видно в ps (procs), зупиняє kill.
#include <map>
#include <string>
#include <vector>

namespace shell {
namespace jobs {

// PID або 0 (не вдалося)
int start(const std::string& line, const std::string& cwd, const std::map<std::string, std::string>& env,
          const char* kind = "job");

struct Info {
    int pid;
    std::string cmd;
    bool done;
    int status;
};
// Запущені й завершені з останнього виклику (завершені після показу забуваються, як у bash)
std::vector<Info> list();

int status(int pid); // код завершення; 127 — такого не було або вже забуто

} // namespace jobs
} // namespace shell
