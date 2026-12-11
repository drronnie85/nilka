#pragma once

#define NILKA_OS_NAME    "nilka"
// Версія — дата збірки й наскрізний номер: "2026.12.11.3489" (tools/build_number.py); без pio — "dev"
const char* nilkaVersion();
const char* nilkaCompiler(); // "GCC 14.2", "MSVC 1944"
