#include "http.h"
#include "filesystem.h"


namespace nilka {
namespace http {

const char* const USER_AGENT = "nilka/0.1 (ESP32 handheld; Lua)";

void makeParents(const std::string& path) {
    for (size_t i = 1; (i = path.find('/', i)) != std::string::npos; i++)
        fs::mkdir(path.substr(0, i)); // уже є — не біда
}

} // namespace http
} // namespace nilka
