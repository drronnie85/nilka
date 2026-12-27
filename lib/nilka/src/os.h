#pragma once
#include <functional>
#include <new>
// Мінімальний шар ОС, щоб спільний код (input, ui, застосунки) не залежав від Arduino/FreeRTOS.
// Реалізації: os_esp.cpp (ESP32: Arduino + FreeRTOS) і sim/sim_win32.cpp (ПК-симулятор: std::thread).
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

namespace nilka {
namespace os {

uint32_t millis();
void sleepMs(uint32_t ms);
void log(const char* fmt, ...);

// Консоль (ESP — Serial, USB COM-порт; sim — нічого не читає, пише в stdout): для shell через COM-порт
bool consoleAvailable(); // є непрочитане введення (не забирає його)
size_t consoleRead(uint8_t* buf, size_t n); // неблокуюче; 0 — нічого немає
void consoleWrite(const char* s, size_t n);

// Буфер для DMA-передачі на дисплей (на ESP — внутрішня DMA-пам'ять)
void* allocDma(size_t bytes);

// Велика пам'ять (ESP — PSRAM, якщо є; інакше звичайна). n == 0 — звільнити, повертає nullptr.
void* reallocLarge(void* p, size_t n);
// Обнулений масив у великій пам'яті на весь час роботи — замість статичного (static T buf[N] лежав би у внутрішній RAM).
// Виділяти лінивою ініціалізацією: static T* const buf = os::permanentLarge<T>(N);
template <class T>
T* permanentLarge(size_t n) {
    T* p = static_cast<T*>(reallocLarge(nullptr, n * sizeof(T)));
    if (p)
        for (size_t i = 0; i < n; i++)
            p[i] = T();
    return p;
}
// Для контейнерів з багатьох невеликих шматків: malloc до 512 Б дає внутрішню RAM, а тут їй не місце
template <class T>
struct LargeAllocator {
    using value_type = T;
    LargeAllocator() = default;
    template <class U>
    LargeAllocator(const LargeAllocator<U>&) {
    }
    T* allocate(size_t n) {
        void* p = reallocLarge(nullptr, n * sizeof(T));
        if (!p)
            throw std::bad_alloc();
        return static_cast<T*>(p);
    }
    void deallocate(T* p, size_t) {
        reallocLarge(p, 0);
    }
    template <class U>
    bool operator==(const LargeAllocator<U>&) const {
        return true;
    }
    template <class U>
    bool operator!=(const LargeAllocator<U>&) const {
        return false;
    }
};
// Буфер кадру для DMA прямо з PSRAM: вирівняний на 64 байти (рядок кешу). Звільняти freeFrame.
void* allocFrame(size_t n);
void freeFrame(void* p);

// Користувач (uid) поточного таску: 0 — root (усі системні таски), інші — src/system/users. Новий таск успадковує
// uid того, хто його запустив (startTask), runInternal виконує fn з uid того, хто кличе.
int uid();
void setUid(int uid);

// Мітка застосунку поточного таску (дозволи, src/system/perm): 0 — система або сам користувач, без обмежень; інакше
// код виконується від імені Lua-застосунку. Успадковується так само, як uid (startTask, runInternal, http).
int appTag();
void setAppTag(int tag);
// Дія самої системи всередині таску застосунку: старт спільної служби (звук, мікрофон, модуль), читання налаштувань ОС
class NoAppTag {
public:
    NoAppTag() : prev(appTag()) {
        setAppTag(0);
    }
    ~NoAppTag() {
        setAppTag(prev);
    }
    NoAppTag(const NoAppTag&) = delete;
    NoAppTag& operator=(const NoAppTag&) = delete;

private:
    int prev;
};
// Єдине правило для системних змін (prefs, WiFi, час, сервіси, пакети, розширення...): лише root. Ядро перевіряє
// саме, хоч би хто кликав (екран, telnet, Lua, FTP); інтерфейс працює як root і пускає далі через ui::requireAdmin.
// Не root — пише в журнал "<what>: permission denied" і повертає false.
bool requireRoot(const char* what);

using TaskFn = void (*)(void*);
// false — не вистачило пам'яті (arg не забрано). core: -1 — будь-яке ядро. fn може повернутись — таск завершиться сам.
// psramStack — стек у PSRAM (береже внутрішню RAM). Під час операцій з flash кеш вимкнено і PSRAM недоступна,
// тож такий таск сам flash не чіпає: /flash (VFS-проксі), prefs і WiFi передають роботу таску "flashio" (runInternal).
bool startTask(const char* name, TaskFn fn, void* arg, uint32_t stackBytes, int priority, int core, bool psramStack = false);
// Служба, що здебільшого спить: fn робить один крок і каже, через скільки мс кликати її знову (0 — кінець). Довго не чекає й не спить.
// Звичайно — власний таск; без PSRAM (NILKA_LITE) усі такі служби по черзі виконує один таск "house": їхні стеки разом були 24 КБ.
bool background(const char* name, uint32_t (*fn)(), uint32_t stackBytes, bool psramStack = false);
// Полегшена: "lua app", "widgets", "lua" і "cmd" працюють по черзі на одному сталому таску зі стеком 12 КБ (зайнятий — новий
// таск із купи). Після прогулянки екранами вільної пам'яті ~100 КБ, а цілого шматка на 12 КБ уже нема. true — він вільний
bool spareStack();
// Виконати fn на таску з внутрішнім стеком ("flashio"), якщо стек поточного — у PSRAM; інакше просто викликати.
// Для всього, що читає / пише вбудовану flash (LittleFS, NVS, esp_wifi_init) з тасків зі стеком у PSRAM.
// Блокує до завершення. sim — просто виклик.
void runInternal(const std::function<void()>& fn);
bool onPsramStack();
// Скопіювати DMA-каналом (повз кеш процесора: великі копії з PSRAM не витісняють із кешу дані інших тасків).
// Чекає завершення. dst, src і n — кратні 16. false — не вийшло (немає DMA, sim) — копіювати самому.
bool dmaCopy(void* dst, const void* src, size_t n);
// Мінімальний запас стеку поточного таску за весь час (байти); 0 — невідомо (sim)
uint32_t stackFree();
// Скільки стеку поточного таску вільно просто зараз (байти) — межа рекурсії
uint32_t stackLeft();
uint32_t taskStackSize(const char* name); // розмір стеку таску, запущеного startTask (0 — невідомо)

class RecursiveMutex {
public:
    RecursiveMutex();
    ~RecursiveMutex();
    bool lock(uint32_t timeoutMs = UINT32_MAX);
    void unlock();
    RecursiveMutex(const RecursiveMutex&) = delete;
    RecursiveMutex& operator=(const RecursiveMutex&) = delete;

private:
    void* h;
};

// Двійковий сигнал: give — з таску або з переривання (колбек DMA), wait — з таску
class Signal {
public:
    Signal();
    ~Signal();
    void give();
    bool wait(uint32_t timeoutMs); // false — тайм-аут
    Signal(const Signal&) = delete;
    Signal& operator=(const Signal&) = delete;

private:
    void* h;
};

// Черга елементів фіксованого розміру, неблокуюча (send з таску, receive з іншого)
class Queue {
public:
    Queue(size_t itemSize, int length);
    ~Queue();
    bool send(const void* item); // false, якщо повна
    bool receive(void* item); // false, якщо порожня
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;

private:
    void* h;
};

} // namespace os
} // namespace nilka
