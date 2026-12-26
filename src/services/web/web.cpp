#include "web.h"

#include <lvgl.h>
#include <nilka.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "services/network/network.h"
#include "services/portal/portal.h"
#include "services/web/httputil.h"
#include "system/notify.h"
#include "system/screenshot.h"
#include "system/users.h"
#include "system/version.h"

namespace web {

namespace {

namespace net = nilka::net;
namespace prefs = nilka::prefs;
using nilka::os::log;
using namespace httputil;

const char* NS = "web";
constexpr uint32_t POLL_MS = 20;

nilka::os::RecursiveMutex& mtx() {
    static nilka::os::RecursiveMutex m;
    return m;
}

struct Guard {
    Guard() {
        mtx().lock();
    }
    ~Guard() {
        mtx().unlock();
    }
};

bool on = false;
bool started = false;
bool running = false;
int listenPort = 0; // під mtx
int progress = -1; // OTA, %

const char PAGE[] = R"html(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>nilka</title>
<style>
body{font-family:system-ui,sans-serif;background:#16181d;color:#e6e6e6;max-width:520px;margin:2em auto;padding:0 1em}
h1{font-size:1.4em}table{border-collapse:collapse;width:100%}td{padding:.3em .5em;border-bottom:1px solid #333}
td:first-child{color:#9aa}button{background:#2f6fde;color:#fff;border:0;border-radius:6px;padding:.6em 1.2em;font-size:1em}
button:disabled{background:#555}progress{width:100%;height:1.2em}#msg{margin-top:1em}a{color:#7ab}
</style></head><body>
<h1>nilka</h1>
<table id="info"></table>
<h2>Firmware update</h2>
<p><input type="file" id="file" accept=".bin"></p>
<p><button id="go">Upload</button></p>
<progress id="bar" value="0" max="100" hidden></progress>
<div id="msg"></div>
<p><a href="/screenshot.png" target="_blank">Screenshot</a></p>
<script>
const $=id=>document.getElementById(id);
fetch('/info').then(r=>r.json()).then(i=>{
  $('info').innerHTML=Object.entries(i).map(([k,v])=>`<tr><td>${k}</td><td>${v}</td></tr>`).join('');
});
$('go').onclick=()=>{
  const f=$('file').files[0];
  if(!f){$('msg').textContent='Choose firmware.bin';return;}
  const x=new XMLHttpRequest();
  x.open('POST','/update');
  $('go').disabled=true;$('bar').hidden=false;
  x.upload.onprogress=e=>{if(e.lengthComputable)$('bar').value=e.loaded*100/e.total;};
  x.onload=()=>{$('msg').textContent=x.status==200?'Done, rebooting…':'Error: '+x.responseText;
    if(x.status==200)setTimeout(()=>location.reload(),15000);else $('go').disabled=false;};
  x.onerror=()=>{$('msg').textContent='Connection lost';$('go').disabled=false;};
  x.send(f);
};
</script></body></html>)html";

// HTTP Basic -> uid користувача (users); -1 — немає / неправильний пароль
int authorized(const Request& r, const std::string& peer) {
    auto it = r.headers.find("authorization");
    if (it == r.headers.end() || it->second.compare(0, 6, "Basic ") != 0)
        return -1;
    std::string up;
    if (!nilka::crypto::base64Decode(it->second.substr(6), up))
        return -1;
    const size_t c = up.find(':');
    if (c == std::string::npos)
        return -1;
    users::User u;
    if (!users::checkRemote(up.substr(0, c), up.substr(c + 1), peer) || !users::find(up.substr(0, c), u)) {
        nilka::os::sleepMs(500);
        return -1;
    }
    return u.uid;
}

std::string infoJson() {
    const nilka::sys::Info i = nilka::sys::info();
    char buf[640];
    snprintf(buf, sizeof(buf),
             "{\"name\":\"%s\",\"board\":\"%s\",\"version\":\"%s\",\"partition\":\"%s\",\"ip\":\"%s\","
             "\"heap_free\":%u,\"psram_free\":%u,\"uptime_s\":%u}",
             jsonEscape(nilka::wifi::hostname()).c_str(), jsonEscape(i.board).c_str(), jsonEscape(nilkaVersion()).c_str(),
             jsonEscape(nilka::ota::runningPartition()).c_str(), jsonEscape(nilka::wifi::ip()).c_str(),
             unsigned(nilka::sys::freeHeap()), unsigned(i.freePsram), unsigned(nilka::os::millis() / 1000));
    return buf;
}

// Тіло запиту -> OTA
void update(int sock, Request& r) {
    auto it = r.headers.find("content-length");
    const size_t total = it == r.headers.end() ? 0 : size_t(strtoul(it->second.c_str(), nullptr, 10));
    if (total < 1024)
        return respondText(sock, 400, "Content-Length required");
    if (!nilka::ota::begin(total))
        return respondText(sock, 500, "OTA begin failed: " + nilka::ota::error());
    log("[web] OTA %u bytes\n", unsigned(total));
    ui::notify(LV_SYMBOL_DOWNLOAD " Firmware update…", 3000);
    size_t got = 0;
    bool ok = true;
    if (!r.body.empty()) {
        ok = nilka::ota::write(r.body.data(), r.body.size());
        got = r.body.size();
    }
    std::vector<uint8_t> buffer(4096); // лише на час оновлення (PSRAM), не статичний у внутрішній RAM
    uint8_t* const buf = buffer.data();
    uint32_t last = nilka::os::millis();
    while (ok && got < total) {
        const int n = net::recv(sock, buf, std::min(buffer.size(), total - got));
        if (n < 0) {
            ok = false;
            break;
        }
        if (n == 0) {
            if (nilka::os::millis() - last > IO_TIMEOUT_MS)
                ok = false;
            nilka::os::sleepMs(2);
            continue;
        }
        last = nilka::os::millis();
        ok = nilka::ota::write(buf, size_t(n));
        got += size_t(n);
        Guard g;
        progress = int(got * 100 / total);
    }
    {
        Guard g;
        progress = -1;
    }
    if (!ok) {
        nilka::ota::abort();
        log("[web] OTA failed at %u\n", unsigned(got));
        ui::notify("Update failed", 3000, ui::NotifyKind::Error);
        return respondText(sock, 500, "Upload failed");
    }
    if (!nilka::ota::end()) {
        const std::string e = nilka::ota::error();
        log("[web] OTA end: %s\n", e.c_str());
        ui::notify("Update failed: " + e, 4000, ui::NotifyKind::Error);
        return respondText(sock, 500, "Bad firmware: " + e);
    }
    respondText(sock, 200, "OK");
    log("[web] OTA ok, rebooting\n");
    ui::notify(LV_SYMBOL_OK " Updated, rebooting…", 3000);
    nilka::os::sleepMs(1500);
    nilka::sys::reboot();
}

void handle(int sock, const std::string& peer) {
    Request r;
    if (!readRequest(sock, r))
        return;
    const int uid = authorized(r, peer);
    if (uid < 0)
        return respond(sock, 401, "text/plain", "Login required", 14, "WWW-Authenticate: Basic realm=\"nilka\"\r\n");
    if (r.method == "GET" && (r.path == "/" || r.path == "/index.html"))
        return respond(sock, 200, "text/html; charset=utf-8", PAGE, sizeof(PAGE) - 1);
    if (r.method == "GET" && r.path == "/info") {
        const std::string j = infoJson();
        return respond(sock, 200, "application/json", j.data(), j.size());
    }
    if (r.method == "GET" && r.path == "/screenshot.png") {
        if (!users::maySeeScreen(uid))
            return respondText(sock, 403, "Screenshot: only for the user on the screen or an administrator");
        std::vector<uint8_t> png;
        if (!ui::screenshotPng(png))
            return respondText(sock, 500, "out of memory");
        return respond(sock, 200, "image/png", png.data(), png.size());
    }
    if (r.method == "POST" && r.path == "/update") {
        if (uid != users::ROOT_UID)
            return respondText(sock, 403, "Firmware update: root only");
        // Проти CSRF: чужа сторінка в браузері адміністратора (той самий Basic у кеші) не може надіслати прошивку —
        // браузер додає Origin; наша сторінка — той самий хост. curl без Origin — можна.
        auto o = r.headers.find("origin");
        auto h = r.headers.find("host");
        if (o != r.headers.end() &&
            (h == r.headers.end() || (o->second != "http://" + h->second && o->second != "https://" + h->second)))
            return respondText(sock, 403, "Firmware update: foreign origin");
        return update(sock, r);
    }
    respondText(sock, 404, "Not found");
}

bool wantListen() {
    Guard g;
#ifdef NILKA_SIM
    return on && !portal::active();
#else
    return on && nilka::wifi::state() == nilka::wifi::State::Connected && !portal::active(); // порт 80 — один на двох
#endif
}

void task(void*) {
    int server = -1;
    for (;;) {
        if (server < 0) {
            Guard g;
            if (!on) {
                running = false;
                return;
            }
        }
        const bool want = wantListen();
        if (!want && server >= 0) {
            net::close(server);
            server = -1;
            Guard g;
            listenPort = 0;
            log("[web] stopped\n");
        } else if (want && server < 0) {
            int p = 80;
            server = net::listenTcp(uint16_t(p), 4);
#ifdef NILKA_SIM
            if (server < 0)
                server = net::listenTcp(uint16_t(p = 8080), 4);
#endif
            if (server >= 0) {
                {
                    Guard g;
                    listenPort = p;
                }
                log("[web] listening on port %d\n", p);
                network::announce();
            } else {
                nilka::os::sleepMs(2000);
            }
        }
        if (server >= 0) {
            std::string peer;
            const int c = net::accept(server, &peer);
            if (c >= 0) {
                nilka::os::survive("web", [&] { handle(c, peer); });
                nilka::os::sleepMs(20); // дати клієнту дочитати
                net::close(c);
                continue;
            }
        }
        nilka::os::sleepMs(POLL_MS);
    }
}

void startTask() {
    if (running)
        return;
    running = true;
    // Внутрішній стек: OTA пише у flash
    nilka::os::startTask("web", task, nullptr, 8 * 1024, 1, -1);
}

} // namespace

void begin() {
    Guard g;
    if (started)
        return;
    started = true;
    on = prefs::getInt(NS, "enabled", 0) != 0;
    if (on)
        startTask();
}

void setEnabled(bool v) {
    {
        Guard g;
        on = v;
        prefs::putInt(NS, "enabled", v ? 1 : 0);
        if (on && started)
            startTask();
    }
    network::announce();
}

bool enabled() {
    Guard g;
    return on;
}

int port() {
    Guard g;
    return listenPort;
}

std::string status() {
    Guard g;
    if (!on)
        return "Off";
    if (progress >= 0)
        return "Updating " + std::to_string(progress) + "%";
#ifdef NILKA_SIM
    return listenPort ? "http://127.0.0.1:" + std::to_string(listenPort) : "Starting";
#else
    if (nilka::wifi::state() != nilka::wifi::State::Connected)
        return "Waiting for WiFi";
    return "http://" + nilka::wifi::hostname() + ".local";
#endif
}

} // namespace web
