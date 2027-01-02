// nilka::http на ESP: esp_http_client, TLS з набором кореневих сертифікатів IDF
#ifndef NILKA_SIM
#include "http.h"
#include "filesystem.h"
#include "net.h"
#include "os.h"
#include "tls_lite.h"
#include "wifi_sta.h"

#include <time.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <mbedtls/platform.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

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

// Готова mbedTLS зібрана без дат (MBEDTLS_HAVE_TIME_DATE): прострочений сертифікат вона приймає. Строк сертифіката сайту
// перевіряємо самі — після перевірки набором коренів і лише коли годинник уже виставлено.
int (*bundleVerify)(void*, mbedtls_x509_crt*, int, uint32_t*) = nullptr;
thread_local const char* certError = nullptr; // чому відхилено (nullptr — не через сертифікат)

long long stamp(int y, int mo, int d, int h, int mi, int s) {
    return ((((y * 100LL + mo) * 100 + d) * 100 + h) * 100 + mi) * 100 + s;
}
long long stamp(const mbedtls_x509_time& t) {
    return stamp(t.MBEDTLS_PRIVATE(year), t.MBEDTLS_PRIVATE(mon), t.MBEDTLS_PRIVATE(day), t.MBEDTLS_PRIVATE(hour), t.MBEDTLS_PRIVATE(min),
                 t.MBEDTLS_PRIVATE(sec));
}

int verifyCert(void* arg, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
    const int r = bundleVerify(arg, crt, depth, flags);
    if (r || (depth == 0 && *flags)) {
        certError = depth == 0 && (*flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) ? "certificate is for another host"
            : NILKA_LITE && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 16 * 1024 ? "not enough memory to check the certificate"
                                                                                     : "certificate verification failed";
        return r;
    }
    const time_t now = time(nullptr);
    struct tm t;
    gmtime_r(&now, &t);
    if (depth != 0 || t.tm_year < 125)
        return 0;
    const long long n = stamp(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    const bool late = n > stamp(crt->valid_to);
    if (!late && n >= stamp(crt->valid_from))
        return 0;
    certError = late ? "certificate has expired" : "certificate is not valid yet (check the clock)";
    *flags |= late ? MBEDTLS_X509_BADCERT_EXPIRED : MBEDTLS_X509_BADCERT_FUTURE;
    return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
}

esp_err_t attachRoots(void* conf) {
    const esp_err_t e = esp_crt_bundle_attach(conf);
    auto* c = static_cast<mbedtls_ssl_config*>(conf);
    if (e != ESP_OK || !c->MBEDTLS_PRIVATE(f_vrfy))
        return e == ESP_OK ? ESP_FAIL : e;
    bundleVerify = c->MBEDTLS_PRIVATE(f_vrfy);
    mbedtls_ssl_conf_verify(c, verifyCert, c->MBEDTLS_PRIVATE(p_vrfy));
    return ESP_OK;
}

// Keep-alive: одне відкрите з'єднання (клієнт разом із TLS-сесією) чекає наступного запиту до того самого
// scheme://host:port. Хто взяв — той і повертає; два одночасні запити — другий відкриє своє.
constexpr int32_t REUSED_WAIT_MS = 3000;
constexpr int32_t TRY_WAIT_MS = 5000;
constexpr int32_t MIN_WAIT_MS = 1000;
os::RecursiveMutex idleMutex;
esp_http_client_handle_t idle = nullptr;
std::string idleKey;

std::string hostKey(const std::string& url) {
    const size_t p = url.find("://");
    const size_t e = p == std::string::npos ? std::string::npos : url.find('/', p + 3);
    return e == std::string::npos ? url : url.substr(0, e);
}

// Ім'я хоста з адреси (без user@ і порту) — чи не веде застосунок на сам пристрій
bool ownUrl(const std::string& url) {
    std::string h = hostKey(url);
    const size_t p = h.find("://");
    if (p != std::string::npos)
        h.erase(0, p + 3);
    h.resize(std::min(h.find_first_of("?#"), h.size()));
    const size_t at = h.rfind('@');
    if (at != std::string::npos)
        h.erase(0, at + 1);
    h.resize(std::min(h.find(':'), h.size()));
    return net::ownAddress(h);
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

void putIdle(esp_http_client_handle_t h, std::string key) {
    idleMutex.lock();
    esp_http_client_handle_t old = idle;
    idle = h;
    idleKey.swap(key);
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

// Файл частинами (Range) — коли буфер TLS малий (tls_lite.h): запис сервера має в нього вміститись
struct Parts {
    bool on = false;
    int64_t total = -1; // з Content-Range
    std::string etag;
};

esp_err_t onHttpEvent(esp_http_client_event_t* e) {
    auto* p = static_cast<Parts*>(e->user_data);
    if (e->event_id != HTTP_EVENT_ON_HEADER || !p || !p->on)
        return ESP_OK;
    if (!strcasecmp(e->header_key, "Content-Range")) {
        const char* slash = strchr(e->header_value, '/');
        p->total = slash && slash[1] >= '0' && slash[1] <= '9' ? strtoll(slash + 1, nullptr, 10) : -1;
    } else if (!strcasecmp(e->header_key, "ETag") && p->etag.empty() && strncmp(e->header_value, "W/", 2) != 0) {
        p->etag = e->header_value;
    }
    return ESP_OK;
}

void setRange(esp_http_client_handle_t h, int64_t from, size_t part) {
    char b[48];
    snprintf(b, sizeof(b), "bytes=%lld-%lld", (long long)from, (long long)(from + int64_t(part) - 1));
    esp_http_client_set_header(h, "Range", b);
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
    if (os::appTag() && ownUrl(r.url)) {
        res.error = "permission denied: own address";
        return res;
    }
    Parts parts;
#if NILKA_LITE
    const bool roomy = tls::roomy();
    const tls::Scope scope(roomy);
    parts.on = !roomy && (r.method.empty() || r.method == "GET");
    constexpr size_t PART = tls::PART;
#else
    constexpr size_t PART = 0;
#endif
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
        c.crt_bundle_attach = attachRoots;
        c.buffer_size = NILKA_LITE ? 1024 : 2048;
        if (NILKA_LITE) { // з'єднання не переживає execute — parts теж
            c.event_handler = onHttpEvent;
            c.user_data = &parts;
        }
        c.buffer_size_tx = 1024;
        c.disable_auto_redirect = true; // з open/read редиректи — вручну
        h = esp_http_client_init(&c);
        if (!h) {
            res.error = "out of memory";
            return res;
        }
    }
    const esp_http_client_method_t method = methodOf(r.method.empty() ? "GET" : r.method);
    esp_http_client_set_method(h, method);
    for (const auto& f : r.headers)
        esp_http_client_set_header(h, f.first.c_str(), f.second.c_str());
    if (parts.on)
        setRange(h, 0, PART);
    // Слабкий WiFi губить пакети: збережене з'єднання могло померти мовчки, а SYN — загубитись. Тому запит, який можна
    // повторити, спершу чекає недовго, а далі йде новим з'єднанням — усе в межах timeoutMs.
    const bool repeatable = method == HTTP_METHOD_GET || method == HTTP_METHOD_HEAD;
    const uint32_t t0 = os::millis();
    int retries = repeatable ? 2 : 0;

    int64_t length = -1;
    certError = nullptr;
    for (int redirects = 0;; redirects++) {
        const int32_t left = int32_t(r.timeoutMs) - int32_t(os::millis() - t0);
        int32_t wait = redirects ? int32_t(r.timeoutMs) : left; // перенаправлення — новий запит, свій час
        if (repeatable && (reused || retries > 0))
            wait = std::min(wait, reused ? REUSED_WAIT_MS : TRY_WAIT_MS);
        esp_http_client_set_timeout_ms(h, int(std::max(wait, MIN_WAIT_MS)));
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
        if (e != ESP_OK && !certError && retries > 0 && int32_t(r.timeoutMs) - int32_t(os::millis() - t0) > MIN_WAIT_MS &&
            wifi::state() == wifi::State::Connected) {
            retries--;
            esp_http_client_close(h);
            redirects--;
            continue;
        }
        if (e != ESP_OK) {
            res.error = certError ? certError : esp_err_to_name(e);
#if NILKA_LITE
            if (scope.overflow())
                res.error = "not enough memory for this server (TLS record too large)";
#endif
            res.code = -1;
            esp_http_client_cleanup(h);
            return res;
        }
        reused = false; // далі повтор лише на свіжому з'єднанні не потрібен
        if ((res.code == 301 || res.code == 302 || res.code == 303 || res.code == 307 || res.code == 308) && redirects < 5 && r.headers.empty()) {
            esp_http_client_set_redirection(h);
            esp_http_client_close(h);
            char next[512] = "";
            if (os::appTag() && (esp_http_client_get_url(h, next, sizeof(next)) != ESP_OK || ownUrl(next))) {
                res.error = "permission denied: own address";
                res.code = -1;
                esp_http_client_cleanup(h);
                return res;
            }
            continue;
        }
        break;
    }
    esp_http_client_set_timeout_ms(h, int(r.timeoutMs)); // тіло — без поспіху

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
    if (parts.on && res.code == 416 && parts.total == 0) { // порожній файл
        res.code = 200;
        length = 0;
    }
    const bool ranged = parts.on && res.code == 206;
    if (ranged)
        res.code = 200;
    char buf[NILKA_LITE ? 1024 : 2048];
    bool ok = true;
    for (;;) {
        const int n = esp_http_client_read(h, buf, sizeof(buf));
        if (n < 0) {
            ok = false;
            res.error = "read failed";
            break;
        }
        if (n == 0) {
            if (!ranged || !esp_http_client_is_complete_data_received(h) || int64_t(res.size) >= parts.total)
                break;
            // Наступна частина: те саме з'єднання; сервер міг його закрити — ще раз новим
            setRange(h, int64_t(res.size), PART);
            if (!parts.etag.empty())
                esp_http_client_set_header(h, "If-Range", parts.etag.c_str()); // файл змінився — 200 замість 206
            bool next = false;
            for (int i = 0; i < 2 && !next; i++) {
                next = esp_http_client_open(h, 0) == ESP_OK && esp_http_client_fetch_headers(h) > 0;
                if (!next)
                    esp_http_client_close(h);
            }
            if (!next || esp_http_client_get_status_code(h) != 206) {
                ok = false;
                res.error = next ? "the file changed during the download" : "read failed";
                break;
            }
            continue;
        }
        if (f ? fwrite(buf, 1, size_t(n), f) != size_t(n) : false) {
            ok = false;
            res.error = "write failed";
            break;
        }
        if (!f)
            res.body.append(buf, size_t(n));
        res.size += size_t(n);
    }
    if (ok && (!esp_http_client_is_complete_data_received(h) || (ranged && int64_t(res.size) != parts.total))) {
        ok = false;
        res.error = "incomplete";
    }
    // Відповідь дочитана повністю — з'єднання придатне для наступного запиту (keep-alive)
    if (!NILKA_LITE && ok && wifi::state() == wifi::State::Connected) { // полегшена: TLS між запитами не тримаємо
        for (const auto& f : r.headers) // з'єднання дістанеться іншому запиту
            esp_http_client_delete_header(h, f.first.c_str());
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
