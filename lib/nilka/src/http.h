#pragma once
// HTTP(S)-запити для застосунків (Lua http.execute). Синхронно — викликати не з LVGL-таску.
// ESP: esp_http_client + набір кореневих сертифікатів IDF (перевірка TLS), редиректи; sim: WinHTTP.
// file — «пристроєвий» шлях: тіло пишеться у файл (батьківські папки створюються), при невдачі файл видаляється.
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace nilka {
namespace http {

struct Request {
    std::string url;
    std::string method = "GET";
    std::string body; // для POST/PUT
    std::string file; // порожньо — тіло відповіді в Response::body
    uint32_t timeoutMs = 15000;
};

struct Response {
    int code = -1; // HTTP-статус; < 0 — помилка (error)
    size_t size = 0; // байт тіла
    std::string body;
    std::string error;
};

Response execute(const Request& r);

// Спільне (http.cpp): створити батьківські папки для файлу
void makeParents(const std::string& path);
extern const char* const USER_AGENT;

} // namespace http
} // namespace nilka
