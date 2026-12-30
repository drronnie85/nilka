#ifdef NILKA_SIM
#include "sim.h"

#include "../config.h"
#include "../display.h"
#include "../encoder.h"
#include "../kbd.h"
#include "../keys.h"
#include "../os.h"
#include "../syslog.h"
#include "../touch.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <new>
#include <windows.h>
#include <windowsx.h>
#include <dbghelp.h>
#ifdef _DEBUG
#include <crtdbg.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdarg>
#include <exception>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Команда сценарію "oom КБ": відмова пам'яті, якої на ПК не дочекатись (os::survive)
static std::atomic<size_t> oomFrom{SIZE_MAX};
void* operator new(size_t n) {
    void* p = n < oomFrom ? malloc(n ? n : 1) : nullptr;
    if (!p)
        throw std::bad_alloc();
    return p;
}
void operator delete(void* p) noexcept {
    free(p);
}
void operator delete(void* p, size_t) noexcept {
    free(p);
}

namespace nilka {

// ---------------------------------------------------------------- os
namespace os {

namespace {
const auto t0 = std::chrono::steady_clock::now();
std::mutex logMutex;
} // namespace

uint32_t millis() {
    return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
}

void sleepMs(uint32_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    {
        std::lock_guard<std::mutex> l(logMutex);
        if (syslog::console()) {
            fputs(buf, stdout);
            fflush(stdout);
        }
    }
    if (n > 0)
        syslog::write(buf, size_t(n) < sizeof(buf) ? size_t(n) : sizeof(buf) - 1);
}

bool consoleAvailable() {
    return false;
}

size_t consoleRead(uint8_t*, size_t) {
    return 0; // у симуляторі консоль — telnet 127.0.0.1
}

void consoleWrite(const char* s, size_t n) {
    std::lock_guard<std::mutex> l(logMutex);
    fwrite(s, 1, n, stdout);
    fflush(stdout);
}

void* reallocLarge(void* p, size_t n) {
    static const bool check = getenv("NILKA_HEAPCHECK") != nullptr; // діагностика: перевірка всієї купи
    if (check && !HeapValidate(GetProcessHeap(), 0, nullptr)) {
        fprintf(stderr, "\n*** HeapValidate failed in reallocLarge, thread %lu\n", GetCurrentThreadId());
        fflush(stderr);
        DebugBreak();
    }
    if (n == 0) {
        free(p);
        return nullptr;
    }
    return realloc(p, n);
}

void* allocFrame(size_t n) {
    return _aligned_malloc(n, 64);
}

void freeFrame(void* p) {
    _aligned_free(p);
}

void* allocDma(size_t bytes) {
    return malloc(bytes);
}

uint32_t stackFree() {
    return 0;
}

uint32_t stackLeft() {
    ULONG_PTR low = 0, high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    const char probe = 0;
    return uint32_t(ULONG_PTR(&probe) - low);
}

uint32_t taskStackSize(const char*) {
    return 0;
}

void runInternal(const std::function<void()>& fn) {
    fn();
}

bool dmaCopy(void*, const void*, size_t) {
    return false;
}

bool onPsramStack() {
    return false;
}

namespace {
thread_local int tlsUid = 0;
thread_local int tlsTag = 0; // мітка застосунку (os.h)
} // namespace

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

bool spareStack() {
    return false;
}

bool startTask(const char*, TaskFn fn, void* arg, uint32_t, int, int, bool) {
    std::thread([fn, arg, u = tlsUid, t = tlsTag] {
        tlsTag = t;
        tlsUid = u; // успадковано від того, хто запустив
        fn(arg);
    }).detach();
    return true;
}

RecursiveMutex::RecursiveMutex() : h(new std::recursive_timed_mutex) {
}
RecursiveMutex::~RecursiveMutex() {
    delete static_cast<std::recursive_timed_mutex*>(h);
}

bool RecursiveMutex::lock(uint32_t timeoutMs) {
    auto* m = static_cast<std::recursive_timed_mutex*>(h);
    if (timeoutMs == UINT32_MAX) {
        m->lock();
        return true;
    }
    return m->try_lock_for(std::chrono::milliseconds(timeoutMs));
}

void RecursiveMutex::unlock() {
    static_cast<std::recursive_timed_mutex*>(h)->unlock();
}

namespace {
struct SignalImpl {
    std::mutex m;
    std::condition_variable cv;
    bool set = false;
};
} // namespace

Signal::Signal() : h(new SignalImpl) {
}
Signal::~Signal() {
    delete static_cast<SignalImpl*>(h);
}
void Signal::give() {
    auto* s = static_cast<SignalImpl*>(h);
    {
        std::lock_guard<std::mutex> g(s->m);
        s->set = true;
    }
    s->cv.notify_one();
}
bool Signal::wait(uint32_t timeoutMs) {
    auto* s = static_cast<SignalImpl*>(h);
    std::unique_lock<std::mutex> g(s->m);
    if (!s->cv.wait_for(g, std::chrono::milliseconds(timeoutMs), [s] { return s->set; }))
        return false;
    s->set = false;
    return true;
}

namespace {
struct QueueImpl {
    std::mutex m;
    std::deque<std::vector<uint8_t>> items;
    size_t itemSize;
    size_t length;
};
} // namespace

Queue::Queue(size_t itemSize, int length) : h(new QueueImpl{{}, {}, itemSize, size_t(length)}) {
}
Queue::~Queue() {
    delete static_cast<QueueImpl*>(h);
}

bool Queue::send(const void* item) {
    auto* q = static_cast<QueueImpl*>(h);
    std::lock_guard<std::mutex> l(q->m);
    if (q->items.size() >= q->length)
        return false;
    const auto* p = static_cast<const uint8_t*>(item);
    q->items.emplace_back(p, p + q->itemSize);
    return true;
}

bool Queue::receive(void* item) {
    auto* q = static_cast<QueueImpl*>(h);
    std::lock_guard<std::mutex> l(q->m);
    if (q->items.empty())
        return false;
    memcpy(item, q->items.front().data(), q->itemSize);
    q->items.pop_front();
    return true;
}

} // namespace os

// ---------------------------------------------------------------- стан симулятора
namespace {

constexpr int W = NILKA_DISPLAY_WIDTH;
constexpr int H = NILKA_DISPLAY_HEIGHT;
constexpr uint32_t BEZEL = 0x00181818; // колір «корпусу» поза круглим екраном

int zoom = 2;
HWND hwnd = nullptr;

std::mutex fbMutex;
std::vector<uint16_t> fb(size_t(W) * H, 0); // RGB565, нативний порядок байт
std::vector<uint32_t> rgb(size_t(W) * H, 0);
std::atomic<bool> dirty{true};
std::atomic<int> brightness{0};

std::atomic<bool> touchDown{false};
std::atomic<int> touchX{0}, touchY{0};
std::atomic<int> encoderSteps{0}; // накопичене для Encoder::takeDelta
std::atomic<bool> encoderButton{false}; // кнопка в осі енкодера
int encoderPosition = 0;
std::atomic<uint32_t> keyBits{0};

Display::FlushDoneCb flushDoneCb = nullptr;
void* flushDoneCtx = nullptr;

bool insideScreen(int x, int y) {
    if (x < 0 || y < 0 || x >= W || y >= H)
        return false;
#if NILKA_DISPLAY_ROUND
    const int dx = 2 * x + 1 - W, dy = 2 * y + 1 - H;
    return dx * dx + dy * dy <= W * W;
#else
    return true;
#endif
}

// Індекс nilka::Key за віртуальною клавішею (-1 — не кнопка)
int keyIndex(WPARAM vk) {
    switch (vk) {
        case VK_UP:
            return 0;
        case VK_DOWN:
            return 1;
        case VK_LEFT:
            return 2;
        case VK_RIGHT:
            return 3;
        case 'Z':
        case VK_RETURN:
            return 4; // A
        case 'X':
        case VK_ESCAPE:
            return 5; // B
        case 'C':
            return 6;
        case 'V':
            return 7; // D
        case VK_BACK:
            return 8; // Select
        case VK_SPACE:
            return 9; // Start
        default:
            return -1;
    }
}

bool keyboard = false; // --kbd (T-Deck — завжди): клавіатура ПК — фізична клавіатура пристрою, а не кнопки

// Скан-код набору 1 (WM_KEYDOWN, біти 16..23; ext — біт 24) -> USB HID; 0 — немає
uint8_t hidCode(int scan, bool ext) {
    static constexpr uint8_t MAP[0x59] = {
        0,    0x29, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D, 0x2E, 0x2A, 0x2B, // Esc 1..0 - = BS Tab
        0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13, 0x2F, 0x30, 0x28, 0xE0, 0x04, 0x16, // Q..P [ ] Enter LCtrl A S
        0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, 0x34, 0x35, 0xE1, 0x31, 0x1D, 0x1B, 0x06, 0x19, // D..L ; ' ` LShift \ Z X C V
        0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xE5, 0x55, 0xE2, 0x2C, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, // B N M , . / RShift * LAlt Space Caps F1..F5
        0x3F, 0x40, 0x41, 0x42, 0x43, 0x53, 0x47, 0x5F, 0x60, 0x61, 0x56, 0x5C, 0x5D, 0x5E, 0x57, 0x59, // F6..F10 Num Scroll 7 8 9 - 4 5 6 + 1
        0x5A, 0x5B, 0x62, 0x63, 0,    0,    0x64, 0x44, 0x45,                                           // 2 3 0 . ISO\ F11 F12
    };
    if (ext)
        switch (scan) {
            case 0x1C: return 0x58;
            case 0x1D: return 0xE4;
            case 0x35: return 0x54;
            case 0x38: return 0xE6;
            case 0x47: return 0x4A;
            case 0x48: return 0x52;
            case 0x49: return 0x4B;
            case 0x4B: return 0x50;
            case 0x4D: return 0x4F;
            case 0x4F: return 0x4D;
            case 0x50: return 0x51;
            case 0x51: return 0x4E;
            case 0x52: return 0x49;
            case 0x53: return 0x4C;
            case 0x5B: return 0xE3;
            case 0x5C: return 0xE7;
            case 0x5D: return 0x65;
            default: return 0;
        }
    return scan >= 0 && scan < int(sizeof(MAP)) ? MAP[scan] : uint8_t(0);
}

void paint(HDC hdc) {
    const int level = brightness.load();
    {
        std::lock_guard<std::mutex> l(fbMutex);
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                const size_t i = size_t(y) * W + x;
                if (!insideScreen(x, y)) {
                    rgb[i] = BEZEL;
                    continue;
                }
                const uint16_t c = fb[i];
                uint32_t r = ((c >> 11) & 0x1F) * 255 / 31;
                uint32_t g = ((c >> 5) & 0x3F) * 255 / 63;
                uint32_t b = (c & 0x1F) * 255 / 31;
                r = r * level / 100;
                g = g * level / 100;
                b = b * level / 100;
                rgb[i] = (r << 16) | (g << 8) | b;
            }
        }
    }
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -H; // зверху вниз
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(hdc, COLORONCOLOR);
    StretchDIBits(hdc, 0, 0, W * zoom, H * zoom, 0, 0, W, H, rgb.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
}

void setTouch(LPARAM lp) {
    int x = GET_X_LPARAM(lp) / zoom, y = GET_Y_LPARAM(lp) / zoom;
    x = x < 0 ? 0 : (x >= W ? W - 1 : x);
    y = y < 0 ? 0 : (y >= H ? H - 1 : y);
    touchX = x;
    touchY = y;
}

// Стек поточного потоку (exit/abort/terminate — без винятку SEH)
void printStack(const char* why) {
    HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(proc, nullptr, TRUE);
    void* frames[48];
    const USHORT n = CaptureStackBackTrace(1, 48, frames, nullptr);
    fprintf(stderr, "\n*** %s, thread %lu\n", why, GetCurrentThreadId());
    for (USHORT i = 0; i < n; i++) {
        char buf[sizeof(SYMBOL_INFO) + 256] = {};
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 d = 0;
        IMAGEHLP_LINE64 line = {sizeof(line)};
        DWORD ld = 0;
        const DWORD64 a = reinterpret_cast<DWORD64>(frames[i]);
        const bool hasSym = SymFromAddr(proc, a, &d, sym);
        const bool hasLine = SymGetLineFromAddr64(proc, a, &ld, &line);
        fprintf(stderr, "  %p %s%s%s:%lu\n", frames[i], hasSym ? sym->Name : "?", hasLine ? "  " : "",
                hasLine ? line.FileName : "", hasLine ? line.LineNumber : 0);
    }
    fflush(stderr);
}

LRESULT CALLBACK wndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(w, &ps);
            paint(hdc);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (dirty.exchange(false))
                InvalidateRect(w, nullptr, FALSE);
            return 0;
#if NILKA_HAS_TOUCH
        case WM_LBUTTONDOWN:
            if (!insideScreen(GET_X_LPARAM(lp) / zoom, GET_Y_LPARAM(lp) / zoom))
                return 0;
            SetCapture(w);
            setTouch(lp);
            touchDown = true;
            return 0;
        case WM_MOUSEMOVE:
            if (touchDown)
                setTouch(lp);
            return 0;
        case WM_LBUTTONUP:
            if (touchDown) {
                setTouch(lp);
                touchDown = false;
                ReleaseCapture();
            }
            return 0;
#endif
#if NILKA_HAS_ENCODER
        case WM_MOUSEWHEEL:
            encoderSteps += GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1;
            return 0;
#endif
        case WM_KILLFOCUS:
            if (keyboard)
                kbd::report(0, nullptr, 0); // відпускання вже не побачимо
            return 0;
        case WM_SYSKEYDOWN: // Alt і все разом з ним, F10
        case WM_SYSKEYUP:
            if (!keyboard || (wp == VK_F4 && msg == WM_SYSKEYDOWN))
                return DefWindowProcA(w, msg, wp, lp);
            // fallthrough
        case WM_KEYDOWN:
        case WM_KEYUP: {
            const bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
            if (keyboard) {
                if (const uint8_t h = hidCode(int(lp >> 16 & 0xFF), lp >> 24 & 1))
                    kbd::set(h, down);
                return 0;
            }
#if NILKA_HAS_KEYS
            const int k = keyIndex(wp);
            if (k >= 0) {
                if (down)
                    keyBits |= (1u << k);
                else
                    keyBits &= ~(1u << k);
            }
#elif NILKA_HAS_ENCODER
            // Кнопок немає — стрілки емулюють енкодер (з автоповтором клавіатури)
            if (down && (wp == VK_RIGHT || wp == VK_DOWN))
                encoderSteps += 1;
            if (down && (wp == VK_LEFT || wp == VK_UP))
                encoderSteps -= 1;
            if (wp == 'Z' || wp == VK_RETURN)
                encoderButton = down; // кнопка в осі (NILKA_ENC_BTN)
#endif
            (void)down;
            return 0;
        }
        case WM_DESTROY:
            if (getenv("NILKA_TRACE_EXIT"))
                printStack("WM_DESTROY");
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcA(w, msg, wp, lp);
    }
}

} // namespace

// ---------------------------------------------------------------- залізо
void Display::begin(size_t) {
    begun = true;
}

void Display::setPower(bool on) {
    if (!on) {
        std::lock_guard<std::mutex> l(fbMutex);
        std::fill(std::begin(fb), std::end(fb), uint16_t(0));
    }
    dirty = true;
    os::log("[sim] screen %s\n", on ? "on" : "off");
}

void Display::applyRotation() {
    // Поворот — у drawBitmap (вікно лишається в положенні 0, як панель)
}

void Display::setFlushDoneCallback(FlushDoneCb cb, void* ctx) {
    flushDoneCtx = ctx;
    flushDoneCb = cb;
}

bool Display::drawBitmap(int x1, int y1, int x2, int y2, const void* pixels) {
    // ui віддає RGB565 у порядку байт для панелі (big-endian) — повертаємо нативний
    const auto* src = static_cast<const uint16_t*>(pixels);
    {
        std::lock_guard<std::mutex> l(fbMutex);
        const uint8_t r = rotation();
        for (int y = y1; y <= y2; y++) {
            for (int x = x1; x <= x2; x++) {
                const uint16_t v = *src++;
                // логічні (x, y) -> пікселі панелі (як MADCTL; обернене до touchToLogical)
                int nx = x, ny = y;
                if (r == 1) {
                    nx = W - 1 - y;
                    ny = x;
                } else if (r == 2) {
                    nx = W - 1 - x;
                    ny = H - 1 - y;
                } else if (r == 3) {
                    nx = y;
                    ny = H - 1 - x;
                }
                if (nx >= 0 && ny >= 0 && nx < W && ny < H)
                    fb[size_t(ny) * W + nx] = uint16_t((v >> 8) | (v << 8));
            }
        }
    }
    dirty = true;
    if (flushDoneCb)
        flushDoneCb(flushDoneCtx);
    return true;
}

void Backlight::begin() {
    set(0);
}

void Backlight::set(uint8_t percent) {
    if (percent > 100)
        percent = 100;
    level = percent;
    brightness = percent;
    dirty = true;
}

bool Touch::begin() {
    ok = true;
    return true;
}

bool Touch::read(int16_t& x, int16_t& y) {
    if (!touchDown)
        return false;
    x = int16_t(touchX.load());
    y = int16_t(touchY.load());
    return true;
}

void Encoder::begin() {
}

int32_t Encoder::takeDelta() {
    const int32_t d = encoderSteps.exchange(0);
    encoderPosition += d;
    return d;
}

int32_t Encoder::position() const {
    return encoderPosition;
}

bool Encoder::buttonPressed() const {
    return encoderButton;
}

void Keys::begin() {
}

bool Keys::pressed(int index) const {
    return index >= 0 && index < 32 && (keyBits.load() & (1u << index));
}

// ---------------------------------------------------------------- сценарій (налагодження без людини)
// --script "wait 500; enc 1; tap 180 180; key 4; shot out.bmp; quit"
//   wait MS · enc N (кроки енкодера) · tap X Y · drag X1 Y1 X2 Y2 · key I (індекс кнопки, натиснути+відпустити)
//   shot FILE (кадр у BMP) · text (написи на екрані з координатами) · quit
namespace {

void saveBmp(const char* path) {
    std::vector<uint8_t> px;
    const int stride = (W * 3 + 3) & ~3;
    px.resize(size_t(stride) * H);
    {
        std::lock_guard<std::mutex> l(fbMutex);
        for (int y = 0; y < H; y++) {
            uint8_t* row = &px[size_t(H - 1 - y) * stride]; // BMP — знизу вгору
            for (int x = 0; x < W; x++) {
                const uint16_t c = fb[size_t(y) * W + x];
                row[x * 3 + 0] = uint8_t((c & 0x1F) << 3);
                row[x * 3 + 1] = uint8_t(((c >> 5) & 0x3F) << 2);
                row[x * 3 + 2] = uint8_t(((c >> 11) & 0x1F) << 3);
            }
        }
    }
    FILE* f = fopen(path, "wb");
    if (!f)
        return;
    const uint32_t dataSize = uint32_t(px.size()), fileSize = 54 + dataSize;
    uint8_t h[54] = {'B', 'M'};
    auto put32 = [&](int o, uint32_t v) {
        for (int i = 0; i < 4; i++)
            h[o + i] = uint8_t(v >> (8 * i));
    };
    put32(2, fileSize);
    put32(10, 54);
    put32(14, 40);
    put32(18, uint32_t(W));
    put32(22, uint32_t(H));
    h[26] = 1;
    h[28] = 24;
    put32(34, dataSize);
    fwrite(h, 1, 54, f);
    fwrite(px.data(), 1, px.size(), f);
    fclose(f);
    os::log("[sim] shot %s\n", path);
}

void runScript(std::string script) {
    size_t i = 0;
    while (i < script.size()) {
        size_t j = script.find(';', i);
        if (j == std::string::npos)
            j = script.size();
        char cmd[16] = {};
        char arg[260] = {};
        int a = 0, b = 0, c = 0, d = 0;
        const std::string line = script.substr(i, j - i);
        i = j + 1;
        if (sscanf(line.c_str(), " %15s", cmd) != 1)
            continue;
        if (!strcmp(cmd, "wait") && sscanf(line.c_str(), " %*s %d", &a) == 1) {
            std::this_thread::sleep_for(std::chrono::milliseconds(a));
        } else if (!strcmp(cmd, "enc") && sscanf(line.c_str(), " %*s %d", &a) == 1) {
            encoderSteps += a;
        } else if (!strcmp(cmd, "btn") && sscanf(line.c_str(), " %*s %d", &a) == 1) {
            encoderButton = a != 0; // кнопка енкодера: btn 1 — натиснути, btn 0 — відпустити
        } else if (!strcmp(cmd, "tap") && sscanf(line.c_str(), " %*s %d %d", &a, &b) == 2) {
            touchX = a;
            touchY = b;
            touchDown = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            touchDown = false;
        } else if (!strcmp(cmd, "press") && sscanf(line.c_str(), " %*s %d %d", &a, &b) == 2) {
            touchX = a; // утримувати до release (напр. press X Y; enc 1; release)
            touchY = b;
            touchDown = true;
        } else if (!strcmp(cmd, "release")) {
            touchDown = false;
        } else if (!strcmp(cmd, "drag") && sscanf(line.c_str(), " %*s %d %d %d %d", &a, &b, &c, &d) == 4) {
            touchX = a;
            touchY = b;
            touchDown = true;
            for (int k = 1; k <= 10; k++) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                touchX = a + (c - a) * k / 10;
                touchY = b + (d - b) * k / 10;
            }
            touchDown = false;
        } else if (!strcmp(cmd, "key") && sscanf(line.c_str(), " %*s %d", &a) == 1) {
            keyBits |= (1u << a);
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            keyBits &= ~(1u << a);
        } else if (!strcmp(cmd, "kbd") && sscanf(line.c_str(), " %*s %x %x", &a, &b) >= 1) {
            kbd::report(uint8_t(b), nullptr, 0); // kbd КОД [МОДИФІКАТОРИ] (hex, USB HID) — натиснути й відпустити
            const uint8_t k = uint8_t(a);
            kbd::report(uint8_t(b), &k, 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            kbd::report(0, nullptr, 0);
        } else if (!strcmp(cmd, "type") && line.find("type ") != std::string::npos) { // type ТЕКСТ — клавішами US-розкладки
            static const char PLAIN[] = "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\\0;'`,./";
            static const char UPPER[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\0\0\0\0\0_+{}|\0:\"~<>?";
            for (const char* p = line.c_str() + line.find("type ") + 5; *p; p++) {
                const char* q = static_cast<const char*>(memchr(PLAIN, *p, sizeof(PLAIN) - 1));
                const char* u = q ? nullptr : static_cast<const char*>(memchr(UPPER, *p, sizeof(UPPER) - 1));
                if (!q && !u)
                    continue;
                const uint8_t k = uint8_t(4 + (q ? q - PLAIN : u - UPPER));
                kbd::report(u ? 2 : 0, &k, 1);
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                kbd::report(0, nullptr, 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
        } else if (!strcmp(cmd, "shot") && sscanf(line.c_str(), " %*s %259s", arg) == 1) {
            saveBmp(arg);
        } else if (!strcmp(cmd, "ram") && sscanf(line.c_str(), " %*s %d %d", &a, &b) == 2) { // вільно КБ: внутрішня, PSRAM; 0 — як завжди
            sim::freeRamKb = uint32_t(a);
            sim::freePsramKb = uint32_t(b);
        } else if (!strcmp(cmd, "oom") && sscanf(line.c_str(), " %*s %d", &a) == 1) { // new від a КБ — bad_alloc; 0 — як завжди
            oomFrom = a ? size_t(a) * 1024 : SIZE_MAX;
        } else if (!strcmp(cmd, "text")) {
            const std::string t = sim::screenText ? sim::screenText() : "";
            printf("@text\n%s", t.c_str());
        } else if (!strcmp(cmd, "quit")) {
            fflush(stdout);
            std::_Exit(0);
        } else {
            os::log("[sim] script: unknown '%s'\n", line.c_str());
        }
    }
}

// --stdin: рядок — сценарій; "@ok" — виконано
void runStdin() {
    char line[1024];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        runScript(line);
        printf("@ok\n");
        fflush(stdout);
    }
}

} // namespace

// ---------------------------------------------------------------- вікно
namespace sim {

// Падіння: код, адреса й стек (з PDB — імена функцій і рядки) у stderr, бо Release-збірка падає мовчки
std::string (*screenText)() = nullptr;

LONG WINAPI crashFilter(EXCEPTION_POINTERS* ep) {
    HANDLE proc = GetCurrentProcess(), thread = GetCurrentThread();
    fprintf(stderr, "\n*** crash: exception 0x%08lx at %p\n", ep->ExceptionRecord->ExceptionCode,
            ep->ExceptionRecord->ExceptionAddress);
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(proc, nullptr, TRUE);
    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 f = {};
    f.AddrPC.Offset = ctx.Rip;
    f.AddrFrame.Offset = ctx.Rbp;
    f.AddrStack.Offset = ctx.Rsp;
    f.AddrPC.Mode = f.AddrFrame.Mode = f.AddrStack.Mode = AddrModeFlat;
    for (int i = 0; i < 40 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &f, &ctx, nullptr,
                                          SymFunctionTableAccess64, SymGetModuleBase64, nullptr); i++) {
        char buf[sizeof(SYMBOL_INFO) + 256] = {};
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 d = 0;
        IMAGEHLP_LINE64 line = {sizeof(line)};
        DWORD ld = 0;
        const bool hasSym = SymFromAddr(proc, f.AddrPC.Offset, &d, sym);
        const bool hasLine = SymGetLineFromAddr64(proc, f.AddrPC.Offset, &ld, &line);
        fprintf(stderr, "  %p %s%s%s:%lu\n", reinterpret_cast<void*>(f.AddrPC.Offset), hasSym ? sym->Name : "?",
                hasLine ? "  " : "", hasLine ? line.FileName : "", hasLine ? line.LineNumber : 0);
    }
    fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}


void init(int argc, char** argv) {
    SetUnhandledExceptionFilter(crashFilter);
#ifdef _DEBUG
    // Debug-збірка: перевірка купи на кожному виділенні (NILKA_HEAPCHECK=1), звіт CRT — у stderr зі стеком
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_WARN, _CRTDBG_FILE_STDERR);
    _CrtSetReportHook2(_CRT_RPTHOOK_INSTALL, [](int, char* msg, int*) -> int {
        fputs(msg, stderr);
        printStack("CRT report");
        return FALSE;
    });
    if (getenv("NILKA_HEAPCHECK"))
        _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_CHECK_ALWAYS_DF);
#endif
    if (getenv("NILKA_TRACE_EXIT")) {
        AddVectoredExceptionHandler(1, [](EXCEPTION_POINTERS* ep) -> LONG {
            const DWORD c = ep->ExceptionRecord->ExceptionCode;
            if ((c & 0xF0000000) == 0xC0000000) {
                char b[96];
                const int n = snprintf(b, sizeof b, "\n*** exception 0x%08lx at %p, thread %lu\n", c,
                                       ep->ExceptionRecord->ExceptionAddress, GetCurrentThreadId());
                DWORD w;
                WriteFile(GetStdHandle(STD_ERROR_HANDLE), b, DWORD(n), &w, nullptr);
                if (c == 0xC0000374)
                    printStack("heap corruption");
            }
            return EXCEPTION_CONTINUE_SEARCH;
        });
    }
    signal(SIGABRT, [](int) { printStack("abort"); });
    std::set_terminate([] {
        printStack("std::terminate");
        _exit(3);
    });
    if (getenv("NILKA_TRACE_EXIT"))
        atexit([] { printStack("exit"); });
#if NILKA_HAS_TDECK_KBD || NILKA_HAS_TCA8418
    keyboard = true;
    kbd::attach(true);
#endif
    // Без людини (--script, --stdin) вікно сховане: тести запускають симулятор десятками, і кожен забирав би фокус.
    // --show — показати й тоді, але фокуса не брати
    bool scripted = false, show = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--script") || !strcmp(argv[i], "--stdin"))
            scripted = true;
        if (!strcmp(argv[i], "--show"))
            show = true;
        if (!strcmp(argv[i], "--zoom") && i + 1 < argc)
            zoom = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--kbd")) {
            if (!keyboard)
                kbd::attach(true);
            keyboard = true;
        }
        else if (!strcmp(argv[i], "--script") && i + 1 < argc)
            std::thread([s = std::string(argv[++i])] {
                std::this_thread::sleep_for(std::chrono::milliseconds(300)); // дати системі стартувати
                runScript(s);
            }).detach();
        else if (!strcmp(argv[i], "--stdin"))
            std::thread(runStdin).detach();
    }
    if (zoom < 1)
        zoom = 1;
    if (zoom > 6)
        zoom = 6;
    SetProcessDPIAware(); // без цього Windows розтягує вікно (розмито); масштаб — лише --zoom

    HINSTANCE inst = GetModuleHandleA(nullptr);
    WNDCLASSA wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = "nilka_sim";
    RegisterClassA(&wc);

    const DWORD style = WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME & ~WS_MAXIMIZEBOX;
    RECT r = {0, 0, W * zoom, H * zoom};
    AdjustWindowRect(&r, style, FALSE);

    char title[128];
    snprintf(title, sizeof(title), "nilka sim - %s %dx%d%s", NILKA_BOARD_NAME, W, H, NILKA_DISPLAY_ROUND ? " round" : "");
    hwnd = CreateWindowA("nilka_sim", title, style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    if (!scripted)
        ShowWindow(hwnd, SW_SHOW);
    else if (show)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    SetTimer(hwnd, 1, 16, nullptr);

    os::log("[sim] %s. Mouse = touch, wheel = encoder, arrows/Z/X/C/V/Backspace/Space = keys\n", title);
}

int run() {
    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    // Робочі потоки (lvgl, input) нескінченні й від'єднані — завершуємо процес без деструкторів статиків
    if (getenv("NILKA_TRACE_EXIT"))
        fprintf(stderr, "*** message loop ended (wParam %d)\n", int(msg.wParam));
    fflush(stdout);
    std::_Exit(0);
}

} // namespace sim

} // namespace nilka

#endif // NILKA_SIM
