#include "version.h"

#include <stdio.h>

// build_info.h пише tools/build_number.py під час `pio run`; симулятор бере останній згенерований
#if defined(__has_include)
#if __has_include("build_info.h")
#include "build_info.h"
#endif
#endif

#ifdef NILKA_BUILD_NUMBER
#define NILKA_STR2(x) #x
#define NILKA_STR(x) NILKA_STR2(x)
#define NILKA_VERSION_STRING NILKA_BUILD_DATE "." NILKA_STR(NILKA_BUILD_NUMBER)
#else
#define NILKA_VERSION_STRING "dev"
#endif

const char* nilkaVersion() {
    return NILKA_VERSION_STRING;
}

const char* nilkaCompiler() {
    static char buf[32];
    if (!buf[0]) {
#if defined(__clang__)
        snprintf(buf, sizeof(buf), "Clang %d.%d", __clang_major__, __clang_minor__);
#elif defined(__GNUC__)
        snprintf(buf, sizeof(buf), "GCC %d.%d", __GNUC__, __GNUC_MINOR__);
#elif defined(_MSC_VER)
        snprintf(buf, sizeof(buf), "MSVC %d", _MSC_VER);
#else
        snprintf(buf, sizeof(buf), "?");
#endif
    }
    return buf;
}
