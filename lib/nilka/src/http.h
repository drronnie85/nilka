#pragma once
// HTTP(S)-запити для застосунків (Lua http.execute / http.request). execute — синхронно, не з LVGL-таску;
// submit — у фоновому таску "http" (черга, по одному; таск живе, поки є робота, +15 с).
// З'єднання тримається відкритим (keep-alive) між запитами до того самого хоста: на ESP найдовше — TLS-рукостискання.
// ESP: esp_http_client + набір кореневих сертифікатів IDF (перевірка TLS), редиректи; sim: WinHTTP.
// file — «пристроєвий» шлях: тіло пишеться у файл (батьківські папки створюються), при невдачі файл видаляється.
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace nilka {
namespace http {

struct Request {
    std::string url;
    std::string method = "GET";
    std::string body; // для POST/PUT
    std::vector<std::pair<std::string, std::string>> headers; // з ними перенаправлень немає: токен не піде на чужий хост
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

// Асинхронний запит: поки done == false, response не чіпати
struct Job {
    Request request;
    Response response;
    std::atomic<bool> done{false};
    std::atomic<bool> cancelled{false}; // ще не почався — не виконається; уже йде — результат буде відкинуто
};
std::shared_ptr<Job> submit(Request r);
void closeIdle(); // закрити збережене з'єднання (кінець скрипта — звільнити TLS)

// Спільне (http.cpp): створити батьківські папки для файлу
void makeParents(const std::string& path);
extern const char* const USER_AGENT;

} // namespace http
} // namespace nilka
