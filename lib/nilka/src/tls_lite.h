#pragma once
// TLS на платі без PSRAM (NILKA_LITE). Готова mbedTLS з ядра Arduino просить на з'єднання два буфери по ~16,7 КБ — такого цілого
// шматка купи на Cardputer зазвичай нема. Тут, через --wrap (platformio.ini), буфери менші — лише для з'єднань, відкритих, поки
// живе Scope (http_esp.cpp):
//   відправлення — 2 КБ: mbedtls_ssl_write бере не більше WRITE_MAX за раз, рукостискання клієнта — сотні байтів;
//   прийом — повний, а як місця мало — SMALL_IN. Бібліотека звіряє довжину запису зі своєю сталою (16 КБ), тож межу буфера
//   перевіряє __wrap_mbedtls_net_recv: запис, що не вміщається, — помилка з'єднання, а не запис за межі.
#include "config.h"

#if NILKA_LITE && !defined(NILKA_SIM)
#include <stddef.h>

namespace nilka {
namespace tls {

constexpr size_t SMALL_IN = 6 * 1024; // сертифікати github — 4,1 КБ одним записом
constexpr size_t PART = 4 * 1024; // шматок файлу (Range), що разом із заголовками відповіді вміщається в SMALL_IN

bool roomy(); // є місце на повний буфер прийому

struct Scope { // цей таск відкриває з'єднання
    explicit Scope(bool full);
    ~Scope();
    bool overflow() const; // сервер надіслав запис, більший за буфер
};

} // namespace tls
} // namespace nilka
#endif
