#include "tls_lite.h"

#if NILKA_LITE && !defined(NILKA_SIM)
#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include <esp_heap_caps.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/platform.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/ssl.h>

#include <algorithm>
#include <mutex>

#include "os.h"

namespace nilka {
namespace tls {

namespace {

constexpr size_t OUT = 2 * 1024;
constexpr size_t WRITE_MAX = 1400; // + заголовок, IV, MAC і доповнення (~100 Б)
constexpr size_t BIG = 16 * 1024; // більші за це у mbedtls_ssl_setup — лише буфери записів

struct Conn {
    mbedtls_ssl_context* ssl;
    unsigned char *in, *out;
    size_t inLen, outLen;
};
Conn conns[4] = {};
os::RecursiveMutex mtx;

struct State {
    bool active = false, full = false, over = false;
    Conn* making = nullptr; // іде mbedtls_ssl_setup цього таску
};
thread_local State st;

void* plain(size_t bytes) {
    return heap_caps_calloc(1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void* tlsCalloc(size_t n, size_t size) {
    if (size && n > SIZE_MAX / size)
        return nullptr;
    const size_t bytes = n * size;
    if (Conn* c = bytes > BIG ? st.making : nullptr) {
        if (!c->in) {
            c->inLen = bytes;
            c->in = st.full ? static_cast<unsigned char*>(plain(bytes)) : nullptr;
            if (!c->in) {
                c->inLen = SMALL_IN;
                c->in = static_cast<unsigned char*>(plain(SMALL_IN));
            }
            return c->in;
        }
        if (!c->out) {
            c->outLen = OUT;
            return c->out = static_cast<unsigned char*>(plain(OUT));
        }
    }
    return plain(bytes);
}

Conn* find(const mbedtls_ssl_context* ssl) {
    for (Conn& c : conns)
        if (ssl && c.ssl == ssl)
            return &c;
    return nullptr;
}

} // namespace

bool roomy() {
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= 64 * 1024 &&
           heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= 18 * 1024;
}

Scope::Scope(bool full) {
    static std::once_flag once;
    std::call_once(once, [] { mbedtls_platform_set_calloc_free(tlsCalloc, heap_caps_free); });
    st = State();
    st.active = true;
    st.full = full;
}

Scope::~Scope() {
    st = State();
}

bool Scope::overflow() const {
    return st.over;
}

} // namespace tls
} // namespace nilka

using namespace nilka;
using namespace nilka::tls;

extern "C" {

int __real_mbedtls_ssl_setup(mbedtls_ssl_context* ssl, const mbedtls_ssl_config* conf);
void __real_mbedtls_ssl_free(mbedtls_ssl_context* ssl);
int __real_mbedtls_ssl_write(mbedtls_ssl_context* ssl, const unsigned char* buf, size_t len);
int __real_mbedtls_net_recv(void* ctx, unsigned char* buf, size_t len);

int __wrap_mbedtls_ssl_setup(mbedtls_ssl_context* ssl, const mbedtls_ssl_config* conf) {
    if (!st.active)
        return __real_mbedtls_ssl_setup(ssl, conf);
    Conn* c = nullptr;
    mtx.lock();
    for (Conn& x : conns)
        if (!x.ssl) {
            c = &x;
            *c = {ssl, nullptr, nullptr, 0, 0};
            break;
        }
    mtx.unlock();
    if (!c)
        return MBEDTLS_ERR_SSL_ALLOC_FAILED;
    st.making = c;
    int r = __real_mbedtls_ssl_setup(ssl, conf);
    st.making = nullptr;
    // Поля структури там, де ми думаємо, і буфери — саме наші: інакше mbedtls_ssl_free затирав би 16 КБ на місці 3
    if (r == 0 && (!c->in || !c->out || ssl->MBEDTLS_PRIVATE(in_buf) != c->in || ssl->MBEDTLS_PRIVATE(out_buf) != c->out)) {
        os::log("[tls] unexpected mbedTLS buffers\n");
        abort();
    }
    if (r != 0) { // бібліотека вже звільнила, що встигла взяти
        mtx.lock();
        *c = {};
        mtx.unlock();
    }
    return r;
}

void __wrap_mbedtls_ssl_free(mbedtls_ssl_context* ssl) {
    mtx.lock();
    Conn* c = find(ssl);
    const Conn was = c ? *c : Conn{};
    if (c)
        *c = {};
    mtx.unlock();
    if (c) {
        mbedtls_platform_zeroize(was.in, was.inLen);
        mbedtls_platform_zeroize(was.out, was.outLen);
        heap_caps_free(was.in);
        heap_caps_free(was.out);
        ssl->MBEDTLS_PRIVATE(in_buf) = nullptr;
        ssl->MBEDTLS_PRIVATE(out_buf) = nullptr;
    }
    __real_mbedtls_ssl_free(ssl);
}

int __wrap_mbedtls_ssl_write(mbedtls_ssl_context* ssl, const unsigned char* buf, size_t len) {
    mtx.lock();
    const bool ours = find(ssl) != nullptr;
    mtx.unlock();
    return __real_mbedtls_ssl_write(ssl, buf, ours ? std::min(len, WRITE_MAX) : len); // решту допише той, хто кликав
}

int __wrap_mbedtls_net_recv(void* ctx, unsigned char* buf, size_t len) {
    bool over = false;
    mtx.lock();
    for (const Conn& c : conns)
        if (c.ssl && c.in && buf >= c.in && buf < c.in + c.inLen)
            over = len > size_t(c.in + c.inLen - buf);
    mtx.unlock();
    if (over) {
        st.over = true;
        return MBEDTLS_ERR_SSL_BUFFER_TOO_SMALL;
    }
    return __real_mbedtls_net_recv(ctx, buf, len);
}

} // extern "C"
#endif
