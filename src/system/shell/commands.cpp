// Аплети оболонки (busybox-подібні). Кожен: void(Shell&, const Args&); args[0] — ім'я команди.
#include "commands.h"

#include <algorithm>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <memory>

#include <nilka.h>

#include "apps/usbdrive/usbdriveapp.h"
#include "system/procs.h"
#include "services/network/network.h"
#include "system/appmanager.h"
#include "system/factoryreset.h"
#include "system/screenshot.h"
#include "system/ui.h"
#include "system/lua/runtime.h"
#include "system/screen.h"
#include "system/version.h"

namespace shell {

namespace fs = nilka::fs;
namespace wifi = nilka::wifi;

namespace {

// ---------------------------------------------------------------- утиліти

bool isRoot(const std::string& p) {
    return p == "/";
}

bool isDir(const std::string& p) {
    if (isRoot(p))
        return true;
    fs::Entry e;
    return fs::stat(p, e) && e.dir;
}

// Прапорці на кшталт -l, -r, -n 10; решта — операнди
struct Opts {
    std::string flags;
    Args rest;
    int n = -1;
};

Opts parse(const Args& a, bool takesN = false) {
    Opts o;
    for (size_t i = 1; i < a.size(); i++) {
        if (takesN && a[i] == "-n" && i + 1 < a.size()) {
            o.n = atoi(a[++i].c_str());
        } else if (a[i].size() > 1 && a[i][0] == '-' && o.rest.empty()) {
            o.flags += a[i].substr(1);
        } else {
            o.rest.push_back(a[i]);
        }
    }
    return o;
}

bool has(const Opts& o, char f) {
    return o.flags.find(f) != std::string::npos;
}

bool need(Shell& sh, const Args& a, size_t n) {
    if (a.size() > n)
        return true;
    const Command* c = findCommand(a[0]);
    sh.fail("usage: %s\n", c ? c->usage : a[0].c_str());
    return false;
}

FILE* openOrComplain(Shell& sh, const std::string& path, const char* mode) {
    FILE* f = fs::open(path, mode);
    if (!f)
        sh.fail("%s: can't open\n", path.c_str());
    return f;
}

bool copyFile(const std::string& from, const std::string& to) {
    FILE* in = fs::open(from, "rb");
    if (!in)
        return false;
    FILE* out = fs::open(to, "wb");
    if (!out) {
        fclose(in);
        return false;
    }
    char buf[1024];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    fclose(in);
    fclose(out);
    return ok;
}

// Якщо ціль — папка, копіюємо/переносимо всередину під тим самим ім'ям
std::string targetPath(const std::string& src, const std::string& dst) {
    return isDir(dst) ? fs::join(dst, fs::basename(src)) : dst;
}

// ---------------------------------------------------------------- команди

void cmdHelp(Shell& sh, const Args&);

void lsOne(Shell& sh, const Opts& o, const std::string& arg, bool header);

// ls [-l] [-S] [-r] [PATH...] — кілька операндів (маски): спершу файли, потім папки із заголовком
void cmdLs(Shell& sh, const Args& a) {
    const Opts o = parse(a);
    if (o.rest.size() <= 1)
        return lsOne(sh, o, o.rest.empty() ? "." : o.rest[0], false);
    std::vector<std::string> dirs;
    for (const std::string& r : o.rest) {
        fs::Entry e;
        const std::string p = sh.resolve(r);
        if (isRoot(p) || (fs::stat(p, e) && e.dir))
            dirs.push_back(r);
        else if (!fs::stat(p, e))
            sh.fail("ls: %s: no such file or directory\n", r.c_str());
        else if (has(o, 'l'))
            sh.o().printf("- %10s  %s\n", fs::formatSize(e.size).c_str(), r.c_str());
        else
            sh.o().printf("%s\n", r.c_str());
    }
    for (const std::string& d : dirs)
        lsOne(sh, o, d, true);
}

void lsOne(Shell& sh, const Opts& o, const std::string& arg, bool header) {
    const std::string p = sh.resolve(arg);
    std::vector<fs::Entry> list;
    if (isRoot(p)) {
        for (const std::string& r : fs::roots())
            if (fs::mounted(r.c_str())) {
                fs::Entry e;
                if (fs::stat(r, e))
                    list.push_back({r.substr(1), e.dir, e.size});
            }
    } else if (!fs::list(p, list)) {
        fs::Entry e;
        if (fs::stat(p, e))
            list.push_back(e);
        else
            return sh.fail("ls: %s: no such file or directory\n", p.c_str());
        list.back().name = arg; // файл — як його назвали
    }
    if (header)
        sh.o().printf("\n%s:\n", arg.c_str());
    // Як у Linux: за іменем (без регістру, папки разом з файлами); -S — за розміром (більші першими), -r — навпаки
    auto lessName = [](const fs::Entry& x, const fs::Entry& y) {
        const size_t n = std::min(x.name.size(), y.name.size());
        for (size_t i = 0; i < n; i++) {
            const int cx = tolower(uint8_t(x.name[i])), cy = tolower(uint8_t(y.name[i]));
            if (cx != cy)
                return cx < cy;
        }
        return x.name.size() < y.name.size();
    };
    if (has(o, 'S'))
        std::stable_sort(list.begin(), list.end(), [&](const fs::Entry& x, const fs::Entry& y) {
            return x.size != y.size ? x.size > y.size : lessName(x, y);
        });
    else
        std::stable_sort(list.begin(), list.end(), lessName);
    if (has(o, 'r'))
        std::reverse(list.begin(), list.end());
    for (auto& e : list) {
        if (has(o, 'l'))
            sh.o().printf("%c %10s  %s%s\n", e.dir ? 'd' : '-', e.dir ? "" : fs::formatSize(e.size).c_str(), e.name.c_str(), e.dir ? "/" : "");
        else
            sh.o().printf("%s%s\n", e.name.c_str(), e.dir ? "/" : "");
    }
}

void cmdCd(Shell& sh, const Args& a) {
    const std::string p = sh.resolve(a.size() > 1 ? a[1] : "/");
    if (!isDir(p))
        return sh.fail("cd: %s: not a directory\n", p.c_str());
    sh.cwd = p;
}

void cmdPwd(Shell& sh, const Args&) {
    sh.o().printf("%s\n", sh.cwd.c_str());
}

void cmdHexdump(Shell& sh, const Args& a) {
    const Opts o = parse(a, true);
    if (o.rest.empty())
        return (void)need(sh, a, 99);
    FILE* f = openOrComplain(sh, sh.resolve(o.rest[0]), "rb");
    if (!f)
        return;
    const long limit = o.n < 0 ? 512 : o.n;
    unsigned char b[16];
    long off = 0;
    size_t n;
    while (off < limit && (n = fread(b, 1, sizeof(b), f)) > 0) {
        if (long(n) > limit - off)
            n = size_t(limit - off);
        char line[80];
        int p = snprintf(line, sizeof(line), "%08lx ", off);
        for (size_t i = 0; i < 16; i++)
            p += i < n ? snprintf(line + p, sizeof(line) - p, " %02x", b[i]) : snprintf(line + p, sizeof(line) - p, "   ");
        p += snprintf(line + p, sizeof(line) - p, "  ");
        for (size_t i = 0; i < n; i++)
            line[p++] = (b[i] >= 32 && b[i] < 127) ? char(b[i]) : '.';
        line[p] = 0;
        sh.o().printf("%s\n", line);
        off += long(n);
    }
    fclose(f);
}

void cmdEcho(Shell& sh, const Args& a) {
    size_t i = 1;
    bool newline = true, esc = false;
    while (i < a.size() && a[i].size() > 1 && a[i][0] == '-' && a[i].find_first_not_of("neE", 1) == std::string::npos) {
        for (char f : a[i].substr(1)) {
            newline = newline && f != 'n';
            esc = f == 'e' ? true : f == 'E' ? false : esc;
        }
        i++;
    }
    for (; i < a.size(); i++) {
        if (esc) { // echo -e: \n \t \\ \e \c
            std::string s;
            for (size_t k = 0; k < a[i].size(); k++) {
                if (a[i][k] != '\\' || k + 1 >= a[i].size()) {
                    s += a[i][k];
                    continue;
                }
                const char c = a[i][++k];
                if (c == 'c') {
                    sh.o().print(s);
                    return;
                }
                s += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'e' ? '\x1b' : c == 'a' ? '\a' : c;
                if (!strchr("ntreac\\", c))
                    s.insert(s.size() - 1, 1, '\\');
            }
            sh.o().print(s);
        } else {
            sh.o().print(a[i]);
        }
        if (i + 1 < a.size())
            sh.o().print(" ");
    }
    if (newline)
        sh.o().print("\n");
}

void cmdTouch(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (FILE* f = openOrComplain(sh, sh.resolve(a[i]), "ab"))
            fclose(f);
}

void cmdMkdir(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (!fs::mkdir(sh.resolve(a[i])))
            sh.fail("mkdir: can't create %s\n", a[i].c_str());
}

void cmdRm(Shell& sh, const Args& a) {
    const Opts o = parse(a);
    if (o.rest.empty())
        return (void)need(sh, a, 99);
    for (auto& r : o.rest) {
        const std::string p = sh.resolve(r);
        fs::Entry e;
        if (!fs::stat(p, e)) {
            sh.fail("rm: %s: no such file\n", r.c_str());
        } else if (e.dir && !has(o, 'r')) {
            sh.o().printf("rm: %s: is a directory (use -r)\n", r.c_str());
        } else if (!(fs::removeAll(p))) {
            sh.fail("rm: can't remove %s\n", r.c_str());
        }
    }
}

void cmdRmdir(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (!isDir(sh.resolve(a[i])) || !fs::remove(sh.resolve(a[i])))
            sh.fail("rmdir: can't remove %s (not empty?)\n", a[i].c_str());
}

void cmdMv(Shell& sh, const Args& a) {
    if (!need(sh, a, 2))
        return;
    const std::string from = sh.resolve(a[1]);
    const std::string to = targetPath(from, sh.resolve(a[2]));
    // rename між /flash і /sd не працює — тоді копія + видалення
    if (!fs::rename(from, to) && !(copyFile(from, to) && fs::remove(from)))
        sh.fail("mv: can't move %s\n", a[1].c_str());
}

void cmdCp(Shell& sh, const Args& a) {
    if (!need(sh, a, 2))
        return;
    const std::string from = sh.resolve(a[1]);
    if (!copyFile(from, targetPath(from, sh.resolve(a[2]))))
        sh.fail("cp: can't copy %s\n", a[1].c_str());
}

void cmdDf(Shell& sh, const Args&) {
    sh.o().printf("%-8s %10s %10s %10s %4s\n", "Mount", "Size", "Used", "Free", "Use%");
    for (const char* r : {fs::FLASH, fs::SD}) {
        fs::Info i;
        if (!fs::info(r, i))
            continue;
        sh.o().printf(
            "%-8s %10s %10s %10s %3u%%\n", r, fs::formatSize(i.total).c_str(), fs::formatSize(i.used).c_str(), fs::formatSize(i.total - i.used).c_str(), unsigned(i.total ? i.used * 100 / i.total : 0)
        );
    }
}

// mount                          — що змонтовано
// mount /sd                      — змонтувати SD (вставили картку пізніше)
// mount [--bind] [-r] [-o bind,ro] SRC DST — bind: папка чи файл з /flash або /sd -> будь-який шлях (у /etc/fstab)
void cmdMount(Shell& sh, const Args& a) {
    if (a.size() == 1) {
        if (fs::mounted(fs::FLASH))
            sh.o().printf("flash on /flash type littlefs (rw)\n");
        if (fs::mounted(fs::SD))
            sh.o().printf("sd on /sd type vfat (rw)\n");
        for (const fs::Mount& m : fs::mounts())
            sh.o().printf("%s on %s type bind (%s)%s\n", m.source.c_str(), m.target.c_str(), m.readOnly ? "ro" : "rw",
                          fs::mounted(m.target.c_str()) ? "" : " unavailable");
        return;
    }
    bool ro = false;
    Args pos;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string& x = a[i];
        if (x == "--bind" || x == "-B" || x == "--rbind")
            continue;
        if (x == "-r" || x == "--read-only") {
            ro = true;
        } else if (x == "-w" || x == "--rw") {
            ro = false;
        } else if (x == "-o" && i + 1 < a.size()) {
            const std::string o = "," + a[++i] + ",";
            if (o.find(",ro,") != std::string::npos)
                ro = true;
            if (o.find(",rw,") != std::string::npos)
                ro = false;
        } else if (!x.empty() && x[0] == '-') {
            return sh.fail("mount: unknown option %s\n", x.c_str());
        } else {
            pos.push_back(x);
        }
    }
    if (pos.size() == 1 && sh.resolve(pos[0]) == fs::SD) {
        if (!fs::mountSd())
            sh.o().printf("mount: no SD card\n");
        return;
    }
    if (pos.size() != 2)
        return sh.fail("usage: mount | mount /sd | mount [--bind] [-r|-o ro] SRC DST\n");
    std::string err;
    if (!fs::bind(sh.resolve(pos[0]), sh.resolve(pos[1]), ro, &err))
        sh.o().printf("mount: %s\n", err.c_str());
}

// umount /sd | umount DST (прибрати bind; /home повертається на /sd/home)
void cmdUmount(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    const std::string p = sh.resolve(a[1]);
    if (p == fs::SD) {
        if (fs::volumeOf(sh.cwd) == fs::SD) // cwd на картці (зокрема /home на SD)
            sh.cwd = "/";
        fs::unmountSd();
    } else if (p == fs::ETC) {
        sh.o().printf("umount: /etc: built in (/sd/etc, without SD /flash/etc)\n");
    } else if (p == fs::VAR) {
        sh.o().printf("umount: /var: built in (/sd/var, without SD /flash/var)\n");
    } else if (p == fs::TMP) {
        sh.o().printf("umount: /tmp: built in (/sd/tmp, without SD /flash/tmp; cleared at boot)\n");
    } else if (fs::isMountPoint(p)) {
        if (sh.cwd == p || sh.cwd.compare(0, p.size() + 1, p + "/") == 0)
            sh.cwd = "/";
        if (!fs::unbind(p))
            sh.fail("umount: %s: can't write /etc/fstab\n", a[1].c_str());
    } else {
        sh.fail("umount: %s: not mounted\n", a[1].c_str());
    }
}

// prefs — налаштування (NVS): list [NS] | get NS KEY | set NS KEY VALUE | rm NS [KEY] | reset [--keep-wifi]
void cmdPrefs(Shell& sh, const Args& a) {
    namespace prefs = nilka::prefs;
    const std::string op = a.size() > 1 ? a[1] : "list";
    if (op == "list" || op == "ls") {
        for (const prefs::Item& i : prefs::list(a.size() > 2 ? a[2].c_str() : nullptr)) {
            // Паролі (wifi p<хеш>, telnet/ftp pass) — сховані; prefs get показує
            const bool secret = i.key == "pass" || (i.ns == "wifi" && i.key.size() > 1 && i.key[0] == 'p' && isxdigit(uint8_t(i.key[1])));
            sh.o().printf("%s %s = %s\n", i.ns.c_str(), i.key.c_str(), secret ? "******" : i.value.c_str());
        }
    } else if (op == "get" && a.size() == 4) {
        if (!prefs::has(a[2].c_str(), a[3].c_str()))
            sh.fail("prefs: %s %s: not set\n", a[2].c_str(), a[3].c_str());
        else
            sh.o().printf("%s\n", prefs::getString(a[2].c_str(), a[3].c_str()).c_str());
    } else if (op == "set" && a.size() >= 5) {
        if (a[2].size() > 15 || a[3].size() > 15) {
            sh.o().print("prefs: namespace and key - up to 15 chars\n");
            return;
        }
        std::string v = a[4];
        for (size_t i = 5; i < a.size(); i++)
            v += " " + a[i];
        if (!prefs::putString(a[2].c_str(), a[3].c_str(), v))
            sh.fail("prefs: can't write\n");
    } else if (op == "rm" && (a.size() == 3 || a.size() == 4)) {
        const bool ok = a.size() == 4 ? prefs::remove(a[2].c_str(), a[3].c_str()) : prefs::clear(a[2].c_str());
        if (!ok)
            sh.o().print("prefs: nothing removed\n");
    } else if (op == "reset" && (a.size() == 2 || (a.size() == 3 && a[2] == "--keep-wifi"))) {
        // Скидання — Lua-скрипт reset (тут без підтвердження й перезавантаження, як раніше)
        sh.runLine(std::string("reset -y") + (a.size() == 3 ? " --keep-wifi" : ""));
    } else {
        sh.fail("usage: prefs [list [NS]] | get NS KEY | set NS KEY VALUE | rm NS [KEY] | reset [--keep-wifi]\n");
    }
}

void cmdFree(Shell& sh, const Args&) {
    // min — найменше вільне з моменту старту, block — найбільший суцільний шматок
    auto row = [&sh](const char* name, const nilka::sys::Heap& h) {
        sh.o().printf("%-6s %9s %9s %9s %9s\n", name, fs::formatSize(h.total).c_str(), fs::formatSize(h.free).c_str(),
                      fs::formatSize(h.minFree).c_str(), fs::formatSize(h.largest).c_str());
    };
    sh.o().printf("%-6s %9s %9s %9s %9s\n", "", "total", "free", "min", "block");
    row("RAM", nilka::sys::heapInternal());
    const nilka::sys::Heap ps = nilka::sys::heapPsram();
    if (ps.total)
        row("PSRAM", ps);
}

// Таски: стек (розмір / найбільше використано / де), ядро, пріоритет. Сума стеків у внутрішній RAM — внизу.
// mkfs /sd — форматувати картку (FAT), без питань, як у Linux
void cmdMkfs(Shell& sh, const Args& a) {
    if (a.size() != 2 || sh.resolve(a[1]) != fs::SD)
        return sh.fail("usage: mkfs /sd  (erases the SD card)\n");
    if (fs::volumeOf(sh.cwd) == fs::SD)
        sh.cwd = "/";
    if (fs::formatSd())
        sh.o().print("done\n");
    else
        sh.fail("mkfs: failed\n");
}

void cmdScreenshot(Shell& sh, const Args& a) {
    std::string err;
    const std::string p = ui::screenshot(a.size() > 1 ? sh.resolve(a[1]) : std::string(), &err);
    if (p.empty())
        sh.o().printf("screenshot: %s\n", err.c_str());
    else
        sh.o().printf("%s\n", p.c_str());
}

void cmdUptime(Shell& sh, const Args&) {
    const uint32_t s = nilka::os::millis() / 1000;
    sh.o().printf("up %u days, %02u:%02u:%02u\n", unsigned(s / 86400), unsigned(s / 3600 % 24), unsigned(s / 60 % 60), unsigned(s % 60));
}

// Відомості з About (Program / Board) у стилі Linux: uname, lscpu, lshw, neofetch
std::string inputs() {
    const ui::Screen& s = ui::screen();
    std::string in;
    auto add = [&in](const char* n) {
        if (!in.empty())
            in += ", ";
        in += n;
    };
    if (s.has(nilka::CapTouch))
        add("touch");
    if (s.has(nilka::CapEncoder))
        add("encoder");
    if (s.has(nilka::CapKeys))
        add("keys");
    return in;
}

std::string mib(uint32_t bytes) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%u MiB", unsigned(bytes / (1024 * 1024)));
    return buf;
}

// uname [-a|-s|-n|-r|-v|-m]: ім'я ОС, вузол (плата), версія (дата.номер збірки), збірка, апаратура (чип)
void cmdUname(Shell& sh, const Args& a) {
    const nilka::sys::Info i = nilka::sys::info();
    std::string flags = a.size() > 1 && a[1].size() > 1 && a[1][0] == '-' ? a[1].substr(1) : "s";
    if (flags.find('a') != std::string::npos)
        flags = "snrvm";
    std::string out;
    auto add = [&out](const std::string& v) {
        if (!out.empty())
            out += ' ';
        out += v;
    };
    for (char f : flags) {
        if (f == 's')
            add(NILKA_OS_NAME);
        else if (f == 'n')
            add(i.board);
        else if (f == 'r')
            add(nilkaVersion());
        else if (f == 'v')
            add(std::string("LVGL ") + std::to_string(LVGL_VERSION_MAJOR) + "." + std::to_string(LVGL_VERSION_MINOR) + "." +
                std::to_string(LVGL_VERSION_PATCH) + " " + nilkaCompiler());
        else if (f == 'm')
            add(i.chip);
        else {
            sh.fail("uname: unknown option -%c\n", f);
            return;
        }
    }
    sh.o().printf("%s\n", out.c_str());
}

void cmdLscpu(Shell& sh, const Args&) {
    const nilka::sys::Info i = nilka::sys::info();
    sh.o().printf("Model name:   %s\n", i.chip.c_str());
    sh.o().printf("CPU(s):       %d\n", i.cores);
    if (i.cpuMhz)
        sh.o().printf("CPU MHz:      %d\n", i.cpuMhz);
    if (i.flash)
        sh.o().printf("Flash:        %s\n", mib(i.flash).c_str());
    if (i.psram)
        sh.o().printf("PSRAM:        %s\n", mib(i.psram).c_str());
    sh.o().printf("RAM:          %u KiB\n", unsigned(nilka::sys::totalHeap() / 1024));
}

void cmdLshw(Shell& sh, const Args&) {
    const nilka::sys::Info i = nilka::sys::info();
    const ui::Screen& s = ui::screen();
    sh.o().printf("board     %s\n", i.board);
    sh.o().printf("cpu       %s, %d cores", i.chip.c_str(), i.cores);
    if (i.cpuMhz)
        sh.o().printf(", %d MHz", i.cpuMhz);
    sh.o().printf("\n");
    sh.o().printf("display   %dx%d%s\n", int(s.w), int(s.h), s.round ? " round" : "");
    sh.o().printf("input     %s\n", inputs().c_str());
    sh.o().printf("audio     %s%s%s\n", nilka::audio::available() ? "i2s" : "-", nilka::buzzer::hardware() ? ", buzzer" : "",
                  nilka::vibro::available() ? ", vibro" : "");
    if (!i.mac.empty())
        sh.o().printf("network   wifi %s\n", i.mac.c_str());
    sh.o().printf("storage   flash%s\n", fs::mounted(fs::SD) ? ", sd" : "");
    if (i.resetReason && i.resetReason[0])
        sh.o().printf("reset     %s\n", i.resetReason);
}

// SD-картка як USB-флешка (як Files -> USB drive): COM-порт і /sd зникнуть; «витягти» на ПК — перезапуск
void cmdUsbdrive(Shell& sh, const Args&) {
    if (!nilka::usbdrive::available()) {
        sh.o().printf("usbdrive: no SD card\n");
        return;
    }
    sh.o().printf("SD card -> USB drive. This console and /sd go away;\n"
                  "eject the drive on the PC and the device restarts.\n");
    nilka::os::sleepMs(300); // дати виводу дійти до ПК
    ui::post([] {
        ui::AppManager::open(new UsbDriveApp());
    });
}

void cmdNeofetch(Shell& sh, const Args&) {
    const nilka::sys::Info i = nilka::sys::info();
    const ui::Screen& s = ui::screen();
    const uint32_t up = nilka::os::millis() / 1000;
    const nilka::sys::Heap ram = nilka::sys::heapInternal(), ps = nilka::sys::heapPsram();
    char line[10][72];
    snprintf(line[0], sizeof(line[0]), "%s@%s", NILKA_OS_NAME, i.board);
    snprintf(line[1], sizeof(line[1]), "OS:      %s %s", NILKA_OS_NAME, nilkaVersion());
    snprintf(line[2], sizeof(line[2]), "Host:    %s", i.board);
    snprintf(line[3], sizeof(line[3]), "Kernel:  LVGL %d.%d.%d, %s", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH,
             nilkaCompiler());
    snprintf(line[4], sizeof(line[4]), "Uptime:  %uh %02um %02us", unsigned(up / 3600), unsigned(up / 60 % 60), unsigned(up % 60));
    snprintf(line[5], sizeof(line[5]), "CPU:     %s x%d", i.chip.c_str(), i.cores);
    if (i.cpuMhz)
        snprintf(line[5] + strlen(line[5]), sizeof(line[5]) - strlen(line[5]), " @ %d MHz", i.cpuMhz);
    snprintf(line[6], sizeof(line[6]), "Memory:  %u / %u KiB", unsigned((ram.total - ram.free) / 1024), unsigned(ram.total / 1024));
    snprintf(line[7], sizeof(line[7]), "PSRAM:   %u / %u KiB", unsigned((ps.total - ps.free) / 1024), unsigned(ps.total / 1024));
    snprintf(line[8], sizeof(line[8]), "Display: %dx%d%s", int(s.w), int(s.h), s.round ? " round" : "");
    snprintf(line[9], sizeof(line[9]), "Input:   %s", inputs().c_str());
    static const char* const LOGO[] = {"   .-\"\"\"-.  ", "  /  _ _  \\ ", " |  (o o)  |", " |   \\_/   |",
                                       "  \\       / ", "   '-...-'  ", "            ", "            ",
                                       "            ", "            "};
    for (int k = 0; k < 10; k++)
        sh.o().printf("%s  %s\n", LOGO[k], line[k]);
}

void cmdIfconfig(Shell& sh, const Args&) {
    const nilka::sys::Info i = nilka::sys::info();
    sh.o().printf("wlan0  %s\n", wifi::toString(wifi::state()));
    if (!i.mac.empty())
        sh.o().printf("       HWaddr %s\n", i.mac.c_str());
    if (wifi::state() == wifi::State::Connected)
        sh.o().printf("       inet %s  ssid %s  rssi %d dBm\n", wifi::ip().c_str(), wifi::ssid().c_str(), wifi::rssi());
}

void cmdWifi(Shell& sh, const Args& a) {
    const std::string sub = a.size() > 1 ? a[1] : "status";
    if (sub == "status") {
        cmdIfconfig(sh, a);
    } else if (sub == "on" || sub == "off") {
        network::setEnabled(sub == "on");
    } else if (sub == "scan") {
        if (!wifi::startScan())
            return sh.o().print("wifi: off (wifi on)\n");
        std::vector<wifi::Network> nets;
        int n = -1;
        for (int t = 0; t < 100 && (n = wifi::scanResult(nets)) == -1; t++)
            nilka::os::sleepMs(100);
        if (n < 0)
            return sh.fail("wifi: scan failed\n");
        for (auto& w : nets)
            sh.o().printf("%4d dBm  ch%-2u  %-9s %s%s\n", w.rssi, w.channel, w.security, w.ssid.c_str(), network::isSaved(w.ssid) ? "  [saved]" : "");
    } else if (sub == "connect" && a.size() > 2) {
        if (a.size() > 3)
            network::connect(a[2], a[3]);
        else if (!network::connectSaved(a[2]))
            network::connect(a[2], "");
        for (int t = 0; t < 200 && wifi::state() == wifi::State::Connecting; t++)
            nilka::os::sleepMs(100);
        if (wifi::state() == wifi::State::Connected)
            sh.o().printf("connected, ip %s\n", wifi::ip().c_str());
        else
            sh.fail("wifi: %s\n", wifi::toString(wifi::lastError()));
    } else if (sub == "disconnect") {
        network::disconnect();
    } else if (sub == "forget" && a.size() > 2) {
        network::forget(a[2]);
    } else {
        sh.fail("usage: wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID]\n");
    }
}

void cmdSleep(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    const uint32_t ms = uint32_t(atof(a[1].c_str()) * 1000), t0 = nilka::os::millis();
    while (nilka::os::millis() - t0 < ms) { // ^C — перервати
        if (sh.interrupted && sh.interrupted()) {
            sh.status = 130;
            return;
        }
        const uint32_t left = ms - (nilka::os::millis() - t0);
        nilka::os::sleepMs(left < 50 ? left : 50);
    }
}

void cmdClear(Shell& sh, const Args&) {
    sh.o().print("\x1b[2J\x1b[H");
}

void cmdReboot(Shell& sh, const Args&) {
    sh.o().print("rebooting...\n");
    nilka::os::sleepMs(200);
    nilka::sys::reboot();
}

// lua            — REPL (exit — вийти)
// lua -e CODE    — виконати рядок
// lua FILE [ARG...]
void cmdLua(Shell& sh, const Args& args) {
    // "--shell-cwd" (ставить оболонка для команд з PATH): поточна папка — оболонки, не скрипта
    const bool shellCwd = args.size() > 2 && args[1] == "--shell-cwd";
    Args a = args;
    if (shellCwd)
        a.erase(a.begin() + 1);
    struct Vm {
        luart::Context ctx;
        lua_State* L = nullptr;
        ~Vm() {
            luart::close(L);
        }
    };
    auto vm = std::make_shared<Vm>();
    vm->ctx.out = &sh.o();
    vm->ctx.err = &sh.err();
    vm->ctx.cwd = sh.cwd;
    vm->ctx.env = sh.env;
    vm->ctx.aborted = sh.interrupted;
    if (sh.in) {
        // stdin з конвеєра: io.read читає його; кінець — як ^D
        vm->ctx.termEcho = false;
        auto data = std::make_shared<std::pair<std::string, size_t>>(*sh.in, 0);
        vm->ctx.readByte = [data](int) {
            if (data->second >= data->first.size())
                return 4;
            const char c = data->first[data->second++];
            return c == '\n' ? int('\r') : int(uint8_t(c));
        };
    } else if (sh.interactive()) {
        Shell* s = &sh;
        vm->ctx.readByte = [s](int timeoutMs) {
            return s->readByte(timeoutMs);
        };
    }
    vm->L = luart::open(&vm->ctx);
    if (!vm->L)
        return sh.fail("lua: out of memory\n");
    {
        std::string cmd;
        for (const std::string& w : a)
            cmd += (cmd.empty() ? "" : " ") + w;
        procs::rename(vm->ctx.pid, cmd.size() > 60 ? cmd.substr(0, 57) + "..." : cmd);
    }

    if (a.size() == 1) {
        sh.o().print("Lua 5.4 on nilka. 'exit' to leave, ^C interrupts.\n");
        sh.modePrompt = "> ";
        sh.mode = [vm](const std::string& line) {
            if (line == "exit" || line == "quit")
                return false;
            luart::replLine(vm->L, line);
            return true;
        };
        return;
    }
    bool ok = true;
    if (a[1] == "-e") {
        ok = a.size() < 3 || luart::runString(vm->L, a[2]);
    } else {
        const std::string path = sh.resolve(a[1]);
        if (!shellCwd)
            vm->ctx.cwd = nilka::fs::parent(path);
        ok = luart::runFile(vm->L, path, Args(a.begin() + 2, a.end()));
    }
    // $?: os.exit(code); помилка Lua — 1; інакше 0 (запис у io.stderr код не змінює)
    sh.status = vm->ctx.exited ? vm->ctx.exitCode : ok ? 0 : 1;
}

void runScriptCmd(Shell& sh, const Args& a, bool subshell) {
    if (!need(sh, a, 1))
        return;
    const std::string path = sh.resolve(a[1]);
    if (!sh.runScript(path, Args(a.begin() + 1, a.end()), subshell)) // $0 — ім'я скрипта
        sh.fail("%s: can't open %s\n", a[0].c_str(), path.c_str());
}

void cmdSh(Shell& sh, const Args& a) {
    runScriptCmd(sh, a, true);
}

void cmdSource(Shell& sh, const Args& a) {
    runScriptCmd(sh, a, false);
}

void cmdExit(Shell& sh, const Args& a) {
    sh.quit = true;
    if (a.size() > 1)
        sh.status = atoi(a[1].c_str());
}

// export [NAME=VALUE | NAME]... — без аргументів: список (як env)
void cmdEnv(Shell& sh, const Args& a) {
    if (a.size() < 2 || a[0] == "env") {
        for (const auto& kv : sh.env)
            sh.o().printf("%s=%s\n", kv.first.c_str(), kv.second.c_str());
        sh.o().printf("PWD=%s\n", sh.cwd.c_str());
        return;
    }
    for (size_t i = 1; i < a.size(); i++) {
        const size_t eq = a[i].find('=');
        if (eq == std::string::npos) {
            sh.env.emplace(a[i], ""); // export NAME — лише оголосити
        } else if (eq > 0) {
            sh.env[a[i].substr(0, eq)] = a[i].substr(eq + 1);
        }
    }
}

void cmdUnset(Shell& sh, const Args& a) {
    for (size_t i = 1; i < a.size(); i++)
        sh.env.erase(a[i]);
}

void cmdWhich(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        if (findCommand(a[i])) {
            sh.o().printf("%s: shell built-in\n", a[i].c_str());
            continue;
        }
        const std::string p = sh.which(a[i]);
        if (p.empty())
            sh.fail("%s: not found\n", a[i].c_str());
        else
            sh.o().printf("%s\n", p.c_str());
    }
}

// dmesg [-c] [-p]: лог поточного запуску (-c — потім очистити), -p — хвіст попереднього (до скидання)
void cmdDmesg(Shell& sh, const Args& a) {
    bool clear = false, prev = false, follow = false;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-c")
            clear = true;
        else if (a[i] == "-p")
            prev = true;
        else if (a[i] == "-w")
            follow = true;
        else if (a[i] == "-D" || a[i] == "-E") { // лог у консоль (Serial): вимкнути / увімкнути
            nilka::syslog::setConsole(a[i] == "-E");
            return;
        } else {
            sh.fail("usage: dmesg [-c] [-p] [-w] [-D|-E]\n");
            return;
        }
    }
    if (follow) { // як tail -f: нове — по мірі появи, ^C — вийти
        uint64_t pos = 0;
        while (!(sh.interrupted && sh.interrupted())) {
            std::string chunk;
            nilka::syslog::readFrom(pos, chunk);
            if (!chunk.empty())
                sh.o().print(chunk);
            nilka::os::sleepMs(200);
        }
        return;
    }
    if (prev) {
        const std::string p = nilka::syslog::previousBoot();
        if (p.empty())
            sh.o().print("dmesg: no log from the previous run (power-on start)\n");
        else
            sh.o().print(p);
        return;
    }
    sh.o().print(nilka::syslog::read());
    if (clear)
        nilka::syslog::clear();
}

const Command COMMANDS[] = {
    {"help", "help", cmdHelp},
    {"busybox", "busybox", cmdHelp},
    {"ls", "ls [-lSr] [path]", cmdLs},
    {"cd", "cd [dir]", cmdCd},
    {"pwd", "pwd", cmdPwd},
    {"hexdump", "hexdump [-n BYTES] FILE", cmdHexdump},
    {"echo", "echo [-n] [-e] TEXT... [> FILE]", cmdEcho},
    {"touch", "touch FILE...", cmdTouch},
    {"mkdir", "mkdir DIR...", cmdMkdir},
    {"rm", "rm [-r] PATH...", cmdRm},
    {"rmdir", "rmdir DIR...", cmdRmdir},
    {"mv", "mv FROM TO", cmdMv},
    {"cp", "cp FROM TO", cmdCp},
    {"df", "df", cmdDf},
    {"mount", "mount [/sd | [--bind] [-r] SRC DST]", cmdMount},
    {"umount", "umount /sd | DST", cmdUmount},
    {"prefs", "prefs [list [NS]] | get NS KEY | set NS KEY VAL | rm NS [KEY] | reset [--keep-wifi]", cmdPrefs},
    {"free", "free", cmdFree},
    {"uptime", "uptime", cmdUptime},
    {"screenshot", "screenshot [file.png]", cmdScreenshot},
    {"mkfs", "mkfs /sd", cmdMkfs},
    {"uname", "uname [-a|-s|-n|-r|-v|-m]", cmdUname},
    {"lscpu", "lscpu", cmdLscpu},
    {"lshw", "lshw", cmdLshw},
    {"neofetch", "neofetch", cmdNeofetch},
    {"usbdrive", "usbdrive  (SD card as a USB drive until ejected)", cmdUsbdrive},
    {"ifconfig", "ifconfig", cmdIfconfig},
    {"wifi", "wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID]", cmdWifi},
    {"sleep", "sleep SECONDS", cmdSleep},
    {"clear", "clear", cmdClear},
    {"reboot", "reboot", cmdReboot},
    {"lua", "lua [-e CODE | FILE [ARG...]]", cmdLua},
    {"sh", "sh FILE [ARG...]  (or ./FILE.sh)", cmdSh},
    {"source", "source FILE [ARG...]  (or . FILE)", cmdSource},
    {".", ". FILE [ARG...]", cmdSource},
    {"dmesg", "dmesg [-c] [-p] [-w] [-D|-E]  (system log; -p before the last reset, -w follow, -E/-D to console on/off; files: /var/log)", cmdDmesg},
    {"env", "env", cmdEnv},
    {"export", "export [NAME=VALUE]...  (also NAME=VALUE; use $NAME / ${NAME})", cmdEnv},
    {"unset", "unset NAME...", cmdUnset},
    {"which", "which NAME...  (PATH: NAME, NAME.sh, NAME.lua)", cmdWhich},
    {"exit", "exit", cmdExit},
    {"logout", "logout", cmdExit},
};

void cmdHelp(Shell& sh, const Args&) {
    sh.o().print("Commands (paths: /home /sd /flash /etc /tmp /var /proc; a | b, a; b, a && b, a || b, a &;\n"
                 "  redirect: > >> < 2> 2>&1; variables: $NAME $?):\n");
    size_t n;
    const Command* all = commands(n);
    for (size_t i = 0; i < n; i++)
        sh.o().printf("  %s\n", all[i].usage);
}

} // namespace

extern const Command TEXT_COMMANDS[];
extern const size_t TEXT_COMMANDS_COUNT;
extern const Command PROC_COMMANDS[];
extern const size_t PROC_COMMANDS_COUNT;
extern const Command NET_COMMANDS[];
extern const size_t NET_COMMANDS_COUNT;
extern const Command EXT_COMMANDS[];
extern const size_t EXT_COMMANDS_COUNT;
extern const Command MORE_COMMANDS[];
extern const size_t MORE_COMMANDS_COUNT;

const Command* commands(size_t& count) {
    static std::vector<Command> all = [] {
        std::vector<Command> v(COMMANDS, COMMANDS + sizeof(COMMANDS) / sizeof(COMMANDS[0]));
        v.insert(v.begin() + 2, TEXT_COMMANDS, TEXT_COMMANDS + TEXT_COMMANDS_COUNT);
        v.insert(v.begin() + 2 + long(TEXT_COMMANDS_COUNT), MORE_COMMANDS, MORE_COMMANDS + MORE_COMMANDS_COUNT);
        v.insert(v.end() - 2, PROC_COMMANDS, PROC_COMMANDS + PROC_COMMANDS_COUNT); // перед exit/logout
        v.insert(v.end() - 2, NET_COMMANDS, NET_COMMANDS + NET_COMMANDS_COUNT);
        v.insert(v.end() - 2, EXT_COMMANDS, EXT_COMMANDS + EXT_COMMANDS_COUNT);
        return v;
    }();
    count = all.size();
    return all.data();
}

const Command* findCommand(const std::string& name) {
    size_t n;
    const Command* all = commands(n);
    for (size_t i = 0; i < n; i++)
        if (name == all[i].name)
            return &all[i];
    return nullptr;
}

} // namespace shell
