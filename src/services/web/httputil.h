#pragma once
// Мінімальний HTTP-сервер: розбір запиту й відповідь. Спільне для web (OTA, знімок) і portal (налаштування WiFi).
#include <stddef.h>
#include <stdint.h>

#include <map>
#include <string>

namespace httputil {

constexpr uint32_t IO_TIMEOUT_MS = 10000;

struct Request {
    std::string method, path, query;
    std::map<std::string, std::string> headers; // ключі малими
    std::string body; // те, що вже прочитано після заголовків
};

bool readRequest(int sock, Request& r); // до кінця заголовків; false — клієнт пішов / тайм-аут / завеликий
bool readBody(int sock, Request& r, size_t max); // дочитати тіло за Content-Length; false — немає / завелике / обрив
std::map<std::string, std::string> parseForm(const std::string& body); // application/x-www-form-urlencoded
void respond(int sock, int code, const char* type, const void* body, size_t n, const char* extra = "");
void respondText(int sock, int code, const std::string& s);
std::string jsonEscape(const std::string& s);

} // namespace httputil
