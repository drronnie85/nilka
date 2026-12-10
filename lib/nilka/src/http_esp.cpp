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
} // namespace

Response execute(const Request& r) {
    Response res;
    usePsramForTls();
    if (wifi::state() != wifi::State::Connected) {
        res.error = "no WiFi";
        return res;
    }
    esp_http_client_config_t c = {};
    c.url = r.url.c_str();
    c.timeout_ms = int(r.timeoutMs);
    c.user_agent = USER_AGENT;
    c.crt_bundle_attach = esp_crt_bundle_attach;
    c.buffer_size = 2048;
    c.buffer_size_tx = 1024;
    c.disable_auto_redirect = true; // з open/read редиректи — вручну
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) {
        res.error = "out of memory";
        return res;
    }
    const std::string method = r.method.empty() ? "GET" : r.method;
    esp_http_client_method_t m = HTTP_METHOD_GET;
    if (method == "POST")
        m = HTTP_METHOD_POST;
    else if (method == "PUT")
        m = HTTP_METHOD_PUT;
    else if (method == "DELETE")
        m = HTTP_METHOD_DELETE;
    else if (method == "HEAD")
        m = HTTP_METHOD_HEAD;
    else if (method == "PATCH")
        m = HTTP_METHOD_PATCH;
    esp_http_client_set_method(h, m);

    int64_t length = -1;
    for (int redirects = 0;; redirects++) {
        esp_err_t e = esp_http_client_open(h, int(r.body.size()));
        if (e == ESP_OK && !r.body.empty() && esp_http_client_write(h, r.body.data(), int(r.body.size())) < 0)
            e = ESP_FAIL;
        if (e != ESP_OK) {
            res.error = esp_err_to_name(e);
            esp_http_client_cleanup(h);
            return res;
        }
        length = esp_http_client_fetch_headers(h);
        res.code = esp_http_client_get_status_code(h);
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
        f = fopen(fs::native(r.file).c_str(), "wb");
        if (!f) {
            res.error = "can't open " + r.file;
            res.code = -1;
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
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    if (f) {
        if (fclose(f) != 0 && ok) {
            ok = false;
            res.error = "write failed";
        }
        if (!ok || res.code < 200 || res.code >= 300)
            remove(fs::native(r.file).c_str()); // не лишати обрізаний файл або сторінку помилки під іменем тайла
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
