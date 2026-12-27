#ifndef NILKA_SIM
#include "oom.h"
#include "os.h"
#include "syslog.h"

#include <Arduino.h>
#include <esp_async_memcpy.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_private/cache_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <stdarg.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <iterator>

// malloc/new до 64 Б іде у внутрішню RAM (heap_caps_malloc_extmem_enable у main.cpp), а в PSRAM — лише коли внутрішньої не
// лишилось зовсім. Тоді програма з тисячами коротких рядків (sed на журналі 256 КБ) забирала все, і падали інші: DMA
// картки, WiFi, fopen (abort: немає пам'яті на замок). Тому останні 40 КБ — лише тим, хто просить саме внутрішню.
// В IRAM, як і оригінал: поки пишеться flash, кеш вимкнено — тоді ні PSRAM, ні heap_caps_get_free_size чіпати не можна.
extern "C" {
void* __real_heap_caps_malloc_default(size_t size);
void* IRAM_ATTR __wrap_heap_caps_malloc_default(size_t size) {
    constexpr size_t RESERVE = 40 * 1024;
    static uint32_t calls = 0; // гонка тасків нешкідлива: перевірка трохи раніше чи пізніше
    static bool low = false;
    if (size > 0 && size <= 64 && spi_flash_cache_enabled()) {
        if (calls++ % 16 == 0)
            low = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < RESERVE;
        if (low)
            if (void* p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))
                return p;
    }
    // Великі (вміст файлу, рядок на сотні КБ) — не до останнього байта: далі відмовляли дрібні, з якими відмовити вже нічому
    if (size >= 16 * 1024 && spi_flash_cache_enabled()) {
        const size_t left = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        if (left && left < size + 64 * 1024)
            return nullptr;
    }
    return __real_heap_caps_malloc_default(size);
}
}

namespace nilka {
namespace os {

uint32_t millis() {
    return ::millis();
}

void sleepMs(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}

void log(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (syslog::console())
        Serial.print(buf);
    if (n > 0)
        syslog::write(buf, size_t(n) < sizeof(buf) ? size_t(n) : sizeof(buf) - 1);
}

bool consoleAvailable() {
    return Serial.available() > 0;
}

size_t consoleRead(uint8_t* buf, size_t n) {
    const int a = Serial.available();
    if (a <= 0)
        return 0;
    return Serial.read(buf, n < size_t(a) ? n : size_t(a));
}

void consoleWrite(const char* s, size_t n) {
    Serial.write(reinterpret_cast<const uint8_t*>(s), n);
}

void* allocDma(size_t bytes) {
    return heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}

void* reallocLarge(void* p, size_t n) {
    if (n == 0) {
        heap_caps_free(p);
        return nullptr;
    }
    void* r = heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return r ? r : heap_caps_realloc(p, n, MALLOC_CAP_8BIT);
}

void* allocFrame(size_t n) {
    void* p = heap_caps_aligned_alloc(64, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_aligned_alloc(64, n, MALLOC_CAP_8BIT);
}

void freeFrame(void* p) {
    heap_caps_free(p);
}

namespace {
thread_local int tlsTag = 0; // мітка застосунку (os.h)
thread_local int tlsUid = 0; // TLS таску FreeRTOS (ESP-IDF перемикає THREADPTR разом із задачею)

struct TaskStart {
    TaskFn fn;
    void* arg;
    bool caps; // створено з ...WithCaps — видаляти відповідно
    int uid; // успадковано від того, хто запустив
    int tag;
};

void deletePsramTask(); // себе, через таск "flashio"

// Задача FreeRTOS не може просто повернутись — видаляємо себе
void taskTrampoline(void* p) {
    TaskStart s = *static_cast<TaskStart*>(p);
    delete static_cast<TaskStart*>(p);
    tlsUid = s.uid;
    tlsTag = s.tag;
    survive(pcTaskGetName(nullptr), [&s] { s.fn(s.arg); }); // решта системи працює далі
    if (s.caps)
        deletePsramTask();
    else
        vTaskDelete(nullptr);
}
} // namespace

// Розміри стеків для shell "ps" (FreeRTOS їх не зберігає)
struct StackRec {
    char name[configMAX_TASK_NAME_LEN];
    uint32_t size;
};
StackRec stackRecs[32];
portMUX_TYPE stackRecsMux = portMUX_INITIALIZER_UNLOCKED;

void rememberStack(const char* name, uint32_t size) {
    portENTER_CRITICAL(&stackRecsMux);
    StackRec* freeRec = nullptr;
    for (StackRec& r : stackRecs) {
        if (!strncmp(r.name, name, sizeof(r.name))) {
            r.size = size;
            portEXIT_CRITICAL(&stackRecsMux);
            return;
        }
        if (!r.name[0] && !freeRec)
            freeRec = &r;
    }
    if (freeRec) {
        strncpy(freeRec->name, name, sizeof(freeRec->name) - 1);
        freeRec->size = size;
    }
    portEXIT_CRITICAL(&stackRecsMux);
}

uint32_t taskStackSize(const char* name) {
    uint32_t size = 0;
    portENTER_CRITICAL(&stackRecsMux);
    for (const StackRec& r : stackRecs)
        if (r.name[0] && !strncmp(r.name, name, sizeof(r.name)))
            size = r.size;
    portEXIT_CRITICAL(&stackRecsMux);
    return size;
}

bool onPsramStack() {
    int probe;
    return esp_ptr_external_ram(&probe);
}

namespace {
async_memcpy_handle_t dmaHandle = nullptr;
SemaphoreHandle_t dmaDone = nullptr; // завершення поточної копії
SemaphoreHandle_t dmaMtx = nullptr; // одна копія за раз
bool dmaFailed = false;

bool IRAM_ATTR dmaCb(async_memcpy_handle_t, async_memcpy_event_t*, void* arg) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(arg), &woken);
    return woken == pdTRUE;
}
} // namespace

bool dmaCopy(void* dst, const void* src, size_t n) {
    if ((uintptr_t(dst) | uintptr_t(src) | n) & 15)
        return false;
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    portENTER_CRITICAL(&mux);
    const bool first = !dmaMtx;
    if (first)
        dmaMtx = xSemaphoreCreateMutex();
    portEXIT_CRITICAL(&mux);
    xSemaphoreTake(dmaMtx, portMAX_DELAY);
    if (!dmaHandle && !dmaFailed) {
        async_memcpy_config_t cfg = ASYNC_MEMCPY_DEFAULT_CONFIG();
        cfg.backlog = 4;
        cfg.dma_burst_size = 16;
        dmaDone = xSemaphoreCreateBinary();
        if (esp_async_memcpy_install(&cfg, &dmaHandle) != ESP_OK) {
            dmaHandle = nullptr;
            dmaFailed = true;
            log("[os] async memcpy: unavailable\n");
        }
    }
    bool ok = false;
    if (dmaHandle) {
        // DMA читає пам'ять напряму — спершу вивантажити з кешу те, що процесор записав у джерело
        if (esp_ptr_external_ram(src))
            esp_cache_msync(const_cast<void*>(src), n, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        ok = esp_async_memcpy(dmaHandle, dst, const_cast<void*>(src), n, dmaCb, dmaDone) == ESP_OK &&
             xSemaphoreTake(dmaDone, pdMS_TO_TICKS(200)) == pdTRUE;
        if (ok && esp_ptr_external_ram(dst))
            esp_cache_msync(dst, n, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
    xSemaphoreGive(dmaMtx);
    return ok;
}

namespace {

struct FlashJob {
    const std::function<void()>* fn;
    SemaphoreHandle_t done;
    bool* failed; // забракло пам'яті: виняток повторює той, хто кликав
    int uid; // перевірки прав у fn — від імені того, хто кличе
    int tag;
    TaskHandle_t victim; // не nullptr — прибрати цей таск (fn, done немає)
};
QueueHandle_t volatile flashJobs = nullptr;

void flashWorker(void* arg) {
    QueueHandle_t q = static_cast<QueueHandle_t>(arg);
    FlashJob j;
    for (;;) {
        if (xQueueReceive(q, &j, portMAX_DELAY) != pdTRUE)
            continue;
        if (j.victim) {
            vTaskDeleteWithCaps(j.victim);
            continue;
        }
        tlsUid = j.uid;
        tlsTag = j.tag;
        *j.failed = !survive("flashio", *j.fn);
        tlsUid = 0;
        tlsTag = 0;
        xSemaphoreGive(j.done);
    }
}

QueueHandle_t flashQueue() {
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    static bool starting = false;
    portENTER_CRITICAL(&mux);
    const bool start = !flashJobs && !starting;
    if (start)
        starting = true;
    portEXIT_CRITICAL(&mux);
    if (start) {
        QueueHandle_t q = xQueueCreate(8, sizeof(FlashJob));
        // Внутрішній стек: LittleFS, NVS, esp_wifi_init. Використано ~2.6 КБ (wifi off/on, coredump, prefs)
        xTaskCreatePinnedToCore(flashWorker, "flashio", 4096, q, 3, nullptr, tskNO_AFFINITY);
        rememberStack("flashio", 4096);
        flashJobs = q; // інші, хто прийшов одночасно, чекають нижче
    }
    while (!flashJobs) // хтось інший саме створює
        vTaskDelay(1);
    return flashJobs;
}

// vTaskDeleteWithCaps(nullptr) створює для цього тимчасовий таск зі стеком ~1 КБ: переривання в ту мить переповнювало
// його (panic у prvTaskDeleteWi, раз на кілька сотень завершень), а без пам'яті на нього стек таску губився (esp-idf #19559)
void deletePsramTask() {
    const FlashJob j{nullptr, nullptr, nullptr, 0, 0, xTaskGetCurrentTaskHandle()};
    xQueueSend(flashQueue(), &j, portMAX_DELAY);
    vTaskSuspend(nullptr);
}

} // namespace

// Об'єкти FreeRTOS без пам'яті — nullptr, і перше ж звертання до них — assert
static void* created(void* h) {
    if (!h)
        throw std::bad_alloc();
    return h;
}

void runInternal(const std::function<void()>& fn) {
    if (!onPsramStack())
        return fn();
    bool failed = false;
    FlashJob j{&fn, static_cast<SemaphoreHandle_t>(created(xSemaphoreCreateBinary())), &failed, tlsUid, tlsTag, nullptr};
    xQueueSend(flashQueue(), &j, portMAX_DELAY);
    xSemaphoreTake(j.done, portMAX_DELAY);
    vSemaphoreDelete(j.done);
    if (failed)
        throw std::bad_alloc();
}

#if NILKA_LITE
namespace {
constexpr uint32_t WORKER_STACK = 13 * 1024; // не менше за STACK у luarunner.cpp
struct WorkerJob {
    TaskFn fn;
    void* arg;
    int uid, tag;
};
WorkerJob workerJob;
std::atomic<bool> workerBusy{true}; // до створення — «зайнятий»
TaskHandle_t worker = nullptr;

void workerTask(void*) {
    for (;;) {
        workerBusy = false;
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        tlsUid = workerJob.uid;
        tlsTag = workerJob.tag;
        survive(pcTaskGetName(nullptr), [] { workerJob.fn(workerJob.arg); });
        tlsUid = tlsTag = 0;
        strlcpy(pcTaskGetName(nullptr), "idle worker", configMAX_TASK_NAME_LEN);
    }
}

void workerMake() {
    static std::atomic<bool> made{false};
    if (made.exchange(true))
        return;
    rememberStack("idle worker", WORKER_STACK);
    if (xTaskCreatePinnedToCore(workerTask, "idle worker", WORKER_STACK, nullptr, 1, &worker, 0) != pdPASS)
        worker = nullptr; // лишається «зайнятим» — усе по-старому
    for (int i = 0; worker && workerBusy && i < 50; i++)
        vTaskDelay(1);
}

bool workerStart(const char* name, TaskFn fn, void* arg, uint32_t stackBytes, int priority) {
    static const char* const NAMES[] = {"lua app", "widgets", "lua", "cmd"};
    if (stackBytes > WORKER_STACK || std::none_of(std::begin(NAMES), std::end(NAMES), [name](const char* n) { return !strcmp(n, name); }))
        return false;
    if (!worker || workerBusy.exchange(true))
        return false;
    workerJob = {fn, arg, tlsUid, tlsTag};
    strlcpy(pcTaskGetName(worker), name, configMAX_TASK_NAME_LEN);
    vTaskPrioritySet(worker, UBaseType_t(priority));
    xTaskNotifyGive(worker);
    return true;
}
} // namespace

bool spareStack() {
    workerMake();
    return worker && !workerBusy;
}
#else
bool spareStack() {
    return false;
}
#endif

bool startTask(const char* name, TaskFn fn, void* arg, uint32_t stackBytes, int priority, int core, bool psramStack) {
    rememberStack(name, stackBytes);
#if NILKA_LITE
    if (workerStart(name, fn, arg, stackBytes, priority))
        return true;
#endif
    psramStack = psramStack && heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
    auto* s = new (std::nothrow) TaskStart{fn, arg, psramStack, tlsUid, tlsTag};
    if (!s)
        return false;
    const BaseType_t c = core < 0 ? tskNO_AFFINITY : core;
    const BaseType_t ok = psramStack
        ? xTaskCreatePinnedToCoreWithCaps(taskTrampoline, name, stackBytes, s, priority, nullptr, c, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        : xTaskCreatePinnedToCore(taskTrampoline, name, stackBytes, s, priority, nullptr, c);
    if (ok != pdPASS) {
        log("[os] can't start task %s\n", name);
        delete s;
    }
    return ok == pdPASS;
}

int uid() {
    return tlsUid;
}

void setUid(int u) {
    tlsUid = u;
}

int appTag() {
    return tlsTag;
}

void setAppTag(int t) {
    tlsTag = t;
}

bool requireRoot(const char* what) {
    if (uid() == 0)
        return true;
    log("%s: permission denied (uid %d)\n", what, uid());
    return false;
}

uint32_t stackFree() {
    return uint32_t(uxTaskGetStackHighWaterMark(nullptr));
}

uint32_t stackLeft() {
    const uint8_t probe = 0;
    return uint32_t(uintptr_t(&probe) - uintptr_t(xTaskGetStackStart(nullptr)));
}

RecursiveMutex::RecursiveMutex() : h(created(xSemaphoreCreateRecursiveMutex())) {
}
RecursiveMutex::~RecursiveMutex() {
    vSemaphoreDelete(static_cast<SemaphoreHandle_t>(h));
}

bool RecursiveMutex::lock(uint32_t timeoutMs) {
    const TickType_t t = timeoutMs == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeoutMs);
    return xSemaphoreTakeRecursive(static_cast<SemaphoreHandle_t>(h), t) == pdTRUE;
}

void RecursiveMutex::unlock() {
    xSemaphoreGiveRecursive(static_cast<SemaphoreHandle_t>(h));
}

Signal::Signal() : h(created(xSemaphoreCreateBinary())) {
}
Signal::~Signal() {
    vSemaphoreDelete(static_cast<SemaphoreHandle_t>(h));
}
void IRAM_ATTR Signal::give() {
    if (xPortInIsrContext()) {
        BaseType_t woken = pdFALSE;
        xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(h), &woken);
        if (woken)
            portYIELD_FROM_ISR();
    } else {
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(h));
    }
}
bool Signal::wait(uint32_t timeoutMs) {
    return xSemaphoreTake(static_cast<SemaphoreHandle_t>(h), pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

Queue::Queue(size_t itemSize, int length) : h(created(xQueueCreate(length, itemSize))) {
}
Queue::~Queue() {
    vQueueDelete(static_cast<QueueHandle_t>(h));
}
bool Queue::send(const void* item) {
    return xQueueSend(static_cast<QueueHandle_t>(h), item, 0) == pdTRUE;
}
bool Queue::receive(void* item) {
    return xQueueReceive(static_cast<QueueHandle_t>(h), item, 0) == pdTRUE;
}

} // namespace os
} // namespace nilka

#endif // NILKA_SIM

#if NILKA_LITE && !defined(NILKA_SIM)
// Стеки системних тасків задано в бібліотеках Arduino із запасом (esp_timer 8192 — у самої ESP-IDF 3584; використано ~600 байтів)
extern "C" BaseType_t __real_xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t stack, void* arg, UBaseType_t prio,
                                                     TaskHandle_t* out, BaseType_t core);
extern "C" BaseType_t __wrap_xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t stack, void* arg, UBaseType_t prio,
                                                     TaskHandle_t* out, BaseType_t core) {
    if (name && !strcmp(name, "esp_timer"))
        stack = std::min<uint32_t>(stack, 3584);
    else if (name && (!strcmp(name, "tcpip") || !strcmp(name, "tiT")))
        stack = std::min<uint32_t>(stack, 3072);
    return __real_xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, core);
}
#endif
