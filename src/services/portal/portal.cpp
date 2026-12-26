#include "portal.h"

#include <nilka.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <string>
#include <vector>

#include "services/network/network.h"
#include "services/web/httputil.h"
#include "system/users.h"

namespace portal {

namespace {

namespace net = nilka::net;
namespace wifi = nilka::wifi;
using namespace httputil;
using nilka::os::log;

constexpr uint32_t BUSY_MS = 120000;
constexpr size_t MAX_BODY = 1024;

std::atomic<bool> want{false};
std::atomic<bool> used{false};
std::atomic<uint32_t> lastUse{0};
bool running = false; // під mtx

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

const char PAGE[] = R"html(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>nilka WiFi</title>
<style>
body{font-family:system-ui,sans-serif;background:#16181d;color:#e6e6e6;max-width:440px;margin:1.5em auto;padding:0 1em}
h1{font-size:1.3em}#list{border:1px solid #333;border-radius:8px;overflow:hidden;margin-bottom:1em}
#list div{padding:.7em .9em;border-bottom:1px solid #2a2d34;display:flex;justify-content:space-between;cursor:pointer}
#list div.on{background:#24406f}#list small{color:#9aa}
label{display:block;margin:.8em 0 .2em;color:#9aa}
input{width:100%;box-sizing:border-box;padding:.6em;font-size:1em;background:#22252c;color:#fff;border:1px solid #444;border-radius:6px}
button{background:#2f6fde;color:#fff;border:0;border-radius:6px;padding:.7em 1.3em;font-size:1em;margin-top:1em}
button:disabled{background:#555}#msg{margin-top:1em;white-space:pre-line}
</style></head><body>
<h1>nilka WiFi</h1>
<div id="list"></div>
<form id="f">
<label id="l1"></label><input name="ssid" id="ssid" maxlength="32" autocapitalize="none" required>
<label id="l2"></label><input name="pass" id="pass" type="password" maxlength="63">
<label id="l3"></label><input name="root" id="root" type="password" required>
<button id="go"></button> <button type="button" id="re"></button>
</form><div id="msg"></div>
<script>
const uk=/^uk/.test(navigator.language||'');
const T=uk?{n:'Мережа',p:'Пароль мережі',r:'Пароль root цього пристрою',g:'Підключити',s:'Оновити',w:'Шукаю мережі…',
c:'Підключаюсь… Телефон може на мить втратити зв’язок.',ok:'Підключено. Адреса пристрою: ',e:'Не вдалося: ',x:'Немає зв’язку з пристроєм',v:'збережена'}:
{n:'Network',p:'Network password',r:'root password of this device',g:'Connect',s:'Refresh',w:'Looking for networks…',
c:'Connecting… The phone may lose the link for a moment.',ok:'Connected. Device address: ',e:'Failed: ',x:'No link to the device',v:'saved'};
const $=id=>document.getElementById(id),msg=t=>$('msg').textContent=t,wait=ms=>new Promise(r=>setTimeout(r,ms));
$('l1').textContent=T.n;$('l2').textContent=T.p;$('l3').textContent=T.r;$('go').textContent=T.g;$('re').textContent=T.s;
async function scan(){
  $('re').disabled=true;$('list').textContent=T.w;let d={};
  for(let i=0;i<20;i++){
    try{d=await(await fetch('/scan'+(i?'':'?new=1'))).json();}catch(e){d={};}
    if(d.networks)break;await wait(1000);
  }
  $('re').disabled=false;$('list').textContent=d.networks?'':T.x;
  for(const n of d.networks||[]){
    const r=document.createElement('div'),s=document.createElement('small');
    r.append(n.ssid);s.textContent=(n.saved?T.v+' ':'')+(n.secure?'🔒 ':'')+n.rssi+' dBm';r.append(s);
    r.onclick=()=>{for(const o of $('list').children)o.className='';r.className='on';$('ssid').value=n.ssid;$('pass').focus();};
    $('list').append(r);
  }
}
$('re').onclick=scan;
$('f').onsubmit=async ev=>{
  ev.preventDefault();$('go').disabled=true;msg(T.c);
  try{
    const r=await fetch('/connect',{method:'POST',body:new URLSearchParams(new FormData($('f')))});
    if(!r.ok){msg(T.e+await r.text());$('go').disabled=false;return;}
  }catch(e){}
  for(let i=0;i<30;i++){
    await wait(1000);let s;
    try{s=await(await fetch('/status')).json();}catch(e){continue;}
    if(s.state=='connected'){msg(T.ok+s.ip+'\n'+s.host+'.local');return;}
    if(s.state=='disconnected'){msg(T.e+s.error);break;}
  }
  $('go').disabled=false;
};
scan();
</script></body></html>)html";

void respondJson(int sock, const std::string& j) {
    respond(sock, 200, "application/json", j.data(), j.size());
}

std::string scanJson() {
    std::vector<wifi::Network> v;
    const int n = wifi::scanResult(v);
    if (n == -2)
        wifi::startScan();
    if (n < 0)
        return "{\"scanning\":true}";
    std::string j = "{\"networks\":[";
    for (size_t i = 0; i < v.size(); i++) {
        j += i ? ",{\"ssid\":\"" : "{\"ssid\":\"";
        j += jsonEscape(v[i].ssid) + "\",\"rssi\":" + std::to_string(v[i].rssi);
        j += v[i].secure ? ",\"secure\":true" : ",\"secure\":false";
        j += network::isSaved(v[i].ssid) ? ",\"saved\":true}" : ",\"saved\":false}";
    }
    return j + "]}";
}

const char* stateName(wifi::State s) {
    return s == wifi::State::Connected ? "connected" : s == wifi::State::Connecting ? "connecting" : "disconnected";
}

void connectRequest(int sock, Request& r, const std::string& peer) {
    if (!readBody(sock, r, MAX_BODY))
        return respondText(sock, 400, "bad request");
    auto form = parseForm(r.body);
    const std::string ssid = form["ssid"], pass = form["pass"];
    if (ssid.empty() || ssid.size() > 32)
        return respondText(sock, 400, "network name: 1..32 bytes");
    if (!pass.empty() && (pass.size() < 8 || pass.size() > 63))
        return respondText(sock, 400, "network password: 8..63 characters");
    if (!users::checkRemote("root", form["root"], peer)) {
        nilka::os::sleepMs(500);
        return respondText(sock, 403, "wrong root password");
    }
    log("[portal] connect to %s\n", ssid.c_str());
    respondText(sock, 200, "OK");
    nilka::os::sleepMs(200); // відповідь — до того, як точка змінить канал
    if (!pass.empty() || !network::connectSaved(ssid))
        network::connect(ssid, pass);
}

void handle(int sock, const std::string& peer, const std::string& base) {
    Request r;
    if (!readRequest(sock, r))
        return;
    const bool get = r.method == "GET";
    const bool ours = (get && (r.path == "/" || r.path == "/scan" || r.path == "/status")) ||
                      (r.method == "POST" && r.path == "/connect");
    if (!ours) { // перевірки мережі телефоном (generate_204, hotspot-detect.html...) -> наша сторінка
        const std::string loc = "Location: " + base + "/\r\n";
        return respond(sock, 302, "text/plain", "", 0, loc.c_str());
    }
    lastUse = nilka::os::millis();
    used = true;
    if (r.path == "/")
        return respond(sock, 200, "text/html; charset=utf-8", PAGE, sizeof(PAGE) - 1);
    if (r.path == "/scan") {
        if (r.query == "new=1" && wifi::state() != wifi::State::Connecting)
            wifi::startScan();
        return respondJson(sock, scanJson());
    }
    if (r.path == "/status")
        return respondJson(sock, std::string("{\"state\":\"") + stateName(wifi::state()) + "\",\"error\":\"" +
                                     jsonEscape(wifi::toString(wifi::lastError())) + "\",\"ssid\":\"" +
                                     jsonEscape(wifi::ssid()) + "\",\"ip\":\"" + jsonEscape(wifi::ip()) +
                                     "\",\"host\":\"" + jsonEscape(wifi::hostname()) + "\"}");
    connectRequest(sock, r, peer);
}

// Відповідь DNS: на кожен запит A — наша адреса, на решту — порожньо
void dnsReply(int sock, const uint8_t ip[4]) {
    uint8_t b[512 + 16];
    net::UdpPeer from;
    const int n = net::recvFrom(sock, b, 512, from);
    if (n < 17 || (b[2] & 0xF8) != 0 || b[4] != 0 || b[5] != 1) // запит, opcode 0, одне питання
        return;
    int p = 12;
    while (p < n && b[p] != 0) {
        if (b[p] > 63)
            return;
        p += b[p] + 1;
    }
    if (p + 5 > n)
        return;
    const bool a = b[p + 1] == 0 && b[p + 2] == 1;
    p += 5;
    b[2] = uint8_t(0x84 | (b[2] & 1)); // відповідь, авторитетна
    b[3] = 0;
    memset(b + 6, 0, 6);
    if (a) {
        b[7] = 1;
        const uint8_t rr[12] = {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 10, 0, 4}; // ім'я — з питання, TTL 10 с
        memcpy(b + p, rr, 12);
        memcpy(b + p + 12, ip, 4);
        p += 16;
    }
    net::sendTo(sock, b, size_t(p), from);
}

// Одне життя точки: до want == false
void serve() {
    const std::string name = wifi::hostname();
    if (!wifi::startAp(name, network::apPassword())) {
        log("[portal] can't start AP\n");
        for (int i = 0; i < 50 && want; i++)
            nilka::os::sleepMs(100);
        want = false; // network спробує знову
        return;
    }
    const std::string addr = wifi::apIp();
    unsigned ip[4] = {};
    sscanf(addr.c_str(), "%u.%u.%u.%u", &ip[0], &ip[1], &ip[2], &ip[3]);
    const uint8_t ipb[4] = {uint8_t(ip[0]), uint8_t(ip[1]), uint8_t(ip[2]), uint8_t(ip[3])};
    int server = -1;
    const int dns = net::listenUdp(53);
    std::string base = "http://" + addr;
    log("[portal] AP %s, %s\n", name.c_str(), base.c_str());
    uint32_t retry = nilka::os::millis();
    while (want && wifi::apActive()) {
        if (server < 0 && int32_t(nilka::os::millis() - retry) >= 0) { // порт міг ще тримати web
            server = net::listenTcp(80, 4);
#ifdef NILKA_SIM
            if (server < 0 && (server = net::listenTcp(8080, 4)) >= 0)
                base += ":8080";
            if (server >= 0)
                log("[portal] page: %s\n", base.c_str());
#endif
            retry = nilka::os::millis() + 500;
        }
        if (dns >= 0)
            dnsReply(dns, ipb);
        std::string peer;
        const int c = server < 0 ? -1 : net::accept(server, &peer);
        if (c >= 0) {
            if (net::localIp(c) == addr) // лише з точки, не з домашньої мережі
                handle(c, peer, base);
            nilka::os::sleepMs(20); // дати клієнту дочитати
            net::close(c);
            continue;
        }
        nilka::os::sleepMs(20);
    }
    want = false;
    net::close(server);
    net::close(dns);
    wifi::stopAp();
    used = false;
    log("[portal] stopped\n");
}

void task(void*) {
    for (;;) {
        nilka::os::survive("portal", serve);
        Guard g;
        if (!want) {
            running = false;
            return;
        }
    }
}

} // namespace

void start() {
    Guard g;
    want = true;
    if (running)
        return;
    running = true;
    nilka::os::startTask("portal", task, nullptr, 8 * 1024, 1, -1, true); // flash — лише через prefs/wifi (runInternal)
}

void stop() {
    want = false;
}

bool active() {
    return want || wifi::apActive();
}

bool busy() {
    return used && nilka::os::millis() - lastUse < BUSY_MS;
}

} // namespace portal
