// nilka::http на ESP: esp_http_client, TLS з набором кореневих сертифікатів IDF
#ifndef NILKA_SIM
#include "http.h"
#include "filesystem.h"
#include "os.h"
#include "wifi_sta.h"

#include <stdio.h>

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <mbedtls/platform.h>

namespace nilka {
namespace http {

namespace {
// mbedTLS у збірці Arduino виділяє все у внутрішній RAM (~40 КБ на TLS-з'єднання) — на Лілці її не вистачало
// (abort у getaddrinfo/мʼютексах). Переводимо на PSRAM; heap_caps_free звільняє з будь-якої купи.
void* tlsCalloc(size_t n, size_t size) {
    return heap_caps_calloc_prefer(n, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void usePsramForTls() {
    static bool done = false;
    if (done || heap_caps_get_total_size(MALLOC_CAP_SPIRAM) == 0)
        return;
    done = true;
    mbedtls_platform_set_calloc_free(tlsCalloc, heap_caps_free);
}

// Keep-alive: одне відкрите з'єднання (клієнт разом із TLS-сесією) чекає наступного запиту до того самого
// scheme://host:port. Хто взяв — той і повертає; два одночасні запити — другий відкриє своє.
os::RecursiveMutex idleMutex;
esp_http_client_handle_t idle = nullptr;
std::string idleKey;

std::string hostKey(const std::string& url) {
    const size_t p = url.find("://");
    const size_t e = p == std::string::npos ? std::string::npos : url.find('/', p + 3);
    return e == std::string::npos ? url : url.substr(0, e);
}

esp_http_client_handle_t takeIdle(const std::string& key) {
    esp_http_client_handle_t h = nullptr;
    idleMutex.lock();
    if (idle && idleKey == key) {
        h = idle;
        idle = nullptr;
    }
    idleMutex.unlock();
    return h;
}

void putIdle(esp_http_client_handle_t h, const std::string& key) {
    idleMutex.lock();
    esp_http_client_handle_t old = idle;
    idle = h;
    idleKey = key;
    idleMutex.unlock();
    if (old)
        esp_http_client_cleanup(old);
}

esp_http_client_method_t methodOf(const std::string& method) {
    if (method == "POST")
        return HTTP_METHOD_POST;
    if (method == "PUT")
        return HTTP_METHOD_PUT;
    if (method == "DELETE")
        return HTTP_METHOD_DELETE;
    if (method == "HEAD")
        return HTTP_METHOD_HEAD;
    if (method == "PATCH")
        return HTTP_METHOD_PATCH;
    return HTTP_METHOD_GET;
}
} // namespace

void closeIdle() {
    idleMutex.lock();
    esp_http_client_handle_t old = idle;
    idle = nullptr;
    idleMutex.unlock();
    if (old)
        esp_http_client_cleanup(old);
}

Response execute(const Request& r) {
    Response res;
    usePsramForTls();
    if (wifi::state() != wifi::State::Connected) {
        res.error = "no WiFi";
        return res;
    }
    const std::string key = hostKey(r.url);
    esp_http_client_handle_t h = takeIdle(key);
    bool reused = h != nullptr;
    if (reused) {
        if (esp_http_client_set_url(h, r.url.c_str()) != ESP_OK) {
            esp_http_client_cleanup(h);
            h = nullptr;
            reused = false;
        }
    }
    if (!h) {
        esp_http_client_config_t c = {};
        c.url = r.url.c_str();
        c.timeout_ms = int(r.timeoutMs);
        c.user_agent = USER_AGENT;
        c.crt_bundle_attach = esp_crt_bundle_attach;
        c.buffer_size = 2048;
        c.buffer_size_tx = 1024;
        c.disable_auto_redirect = true; // з open/read редиректи — вручну
        h = esp_http_client_init(&c);
        if (!h) {
            res.error = "out of memory";
            return res;
        }
    }
    esp_http_client_set_timeout_ms(h, int(r.timeoutMs));
    esp_http_client_set_method(h, methodOf(r.method.empty() ? "GET" : r.method));

    int64_t length = -1;
    for (int redirects = 0;; redirects++) {
        esp_err_t e = esp_http_client_open(h, int(r.body.size()));
        if (e == ESP_OK && !r.body.empty() && esp_http_client_write(h, r.body.data(), int(r.body.size())) < 0)
            e = ESP_FAIL;
        if (e == ESP_OK) {
            length = esp_http_client_fetch_headers(h);
            res.code = esp_http_client_get_status_code(h);
            if (length < 0 || res.code <= 0)
                e = ESP_FAIL;
        }
        if (e != ESP_OK && reused) {
            // збережене з'єднання сервер уже закрив — відкрити нове і повторити
            reused = false;
            esp_http_client_close(h);
            redirects--;
            continue;
        }
        if (e != ESP_OK) {
            res.error = esp_err_to_name(e);
            res.code = -1;
            esp_http_client_cleanup(h);
            return res;
        }
        reused = false; // далі повтор лише на свіжому з'єднанні не потрібен
        if ((res.code == 301 || res.code == 302 || res.code == 303 || res.code == 307 || res.code == 308) && redirects < 5) {
            esp_http_client_set_redirection(h);
            esp_http_client_close(h);
            continue;
        }
        break;
    }

    FILE* f = nullptr;
    if (!r.file.empty()) {
        makeParents(r.file);
        f = fs::open(r.file, "wb");
        if (!f) {
            res.error = "can't open " + r.file;
            res.code = -1;
            esp_http_client_close(h);
            esp_http_client_cleanup(h);
            return res;
        }
    } else if (length > 0) {
        res.body.reserve(size_t(length));
    }
    char buf[2048];
    bool ok = true;
    for (;;) {
        const int n = esp_http_client_read(h, buf, sizeof(buf));
        if (n < 0) {
            ok = false;
            res.error = "read failed";
            break;
        }
        if (n == 0)
            break;
        if (f ? fwrite(buf, 1, size_t(n), f) != size_t(n) : false) {
            ok = false;
            res.error = "write failed";
            break;
        }
        if (!f)
            res.body.append(buf, size_t(n));
        res.size += size_t(n);
    }
    if (ok && !esp_http_client_is_complete_data_received(h)) {
        ok = false;
        res.error = "incomplete";
    }
    // Відповідь дочитана повністю — з'єднання придатне для наступного запиту (keep-alive)
    if (ok && wifi::state() == wifi::State::Connected) {
        putIdle(h, hostKey(r.url));
    } else {
        esp_http_client_close(h);
        esp_http_client_cleanup(h);
    }
    if (f) {
        if (fclose(f) != 0 && ok) {
            ok = false;
            res.error = "write failed";
        }
        if (!ok || res.code < 200 || res.code >= 300)
            fs::remove(r.file); // не лишати обрізаний файл або сторінку помилки під іменем тайла
    }
    if (!ok) {
        res.body.clear();
        if (res.code >= 0)
            res.code = -1;
    }
    return res;
}

} // namespace http
} // namespace nilka

#endif
