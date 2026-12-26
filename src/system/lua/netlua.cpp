// Lua: net (TCP-сокети, як у Keira), mqtt (власний клієнт MQTT 3.1.1 поверх nilka::net), crypto,
// а також на Lua: httpserver (поверх net), transforms (матриці 2x2), geometry (перетини).
//
// net.connect(host, port [, timeout_ms]) -> fd | nil, err     net.listen(port [, backlog]) -> fd | nil, err
// net.accept(server [, timeout_ms = -1]) -> fd, ip | nil, err net.send(fd, data) -> n | nil, err
// net.receive(fd [, max = 1024 [, timeout_ms]]) -> data | nil, "timeout" / "connection closed"
// net.settimeout(fd, ms), net.close(fd). Сокети скрипта закриваються, коли він завершується.
// mqtt.connect{host, port = 1883, client_id, username, password, keepalive = 60} -> client | nil, err
// mqtt.subscribe/unsubscribe/publish(client, ...), mqtt.receive(client) -> {topic, payload} | nil,
// mqtt.connected(client), mqtt.disconnect(client). Лише TCP (без TLS); QoS 0/1/2 — підтвердження без повторів.
// crypto.encrypt/decrypt (AES-CBC, PKCS7, hex(IV + шифротекст) — як у Keira), md5, sha256 (hex), crc32,
// base64_encode/base64_decode, random(n).
#include <lua.hpp>
#include <nilka.h>
#include <string.h>

#include <deque>
#include <map>
#include <string>

#include "pkcrypto.h"
#include "runtime.h"

namespace luart {

namespace {

namespace net = nilka::net;
using nilka::os::millis;
using nilka::os::sleepMs;

// ---------------------------------------------------------------- net

// Сокети стану Lua (закрити наприкінці скрипта) і їхні тайм-аути
struct Sockets {
    std::map<int, uint32_t> timeout;
};
const char* const SOCKETS = "nilka.sockets";
constexpr uint32_t DEFAULT_TIMEOUT = 5000;

Sockets& sockets(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, SOCKETS);
    auto* s = *static_cast<Sockets**>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return *s;
}

int sockets_gc(lua_State* L) {
    Sockets** p = static_cast<Sockets**>(lua_touserdata(L, 1));
    if (*p) {
        for (auto& kv : (*p)->timeout)
            net::close(kv.first);
        delete *p;
        *p = nullptr;
    }
    return 0;
}

void track(lua_State* L, int fd) {
    sockets(L).timeout[fd] = DEFAULT_TIMEOUT;
}

int fail(lua_State* L, const char* err) {
    lua_pushnil(L);
    lua_pushstring(L, err);
    return 2;
}

int checkFd(lua_State* L, int i) {
    const int fd = int(luaL_checkinteger(L, i));
    if (!sockets(L).timeout.count(fd))
        luaL_error(L, "net: bad socket %d", fd);
    return fd;
}

int n_connect(lua_State* L) {
    const char* host = luaL_checkstring(L, 1);
    const int port = int(luaL_checkinteger(L, 2));
    const uint32_t to = uint32_t(luaL_optinteger(L, 3, DEFAULT_TIMEOUT));
    std::string err;
    const int fd = net::connectTcp(host, uint16_t(port), to, &err);
    if (fd < 0)
        return fail(L, err.c_str());
    track(L, fd);
    sockets(L).timeout[fd] = to;
    lua_pushinteger(L, fd);
    return 1;
}

int n_listen(lua_State* L) {
    const int port = int(luaL_checkinteger(L, 1));
    const int fd = net::listenTcp(uint16_t(port), int(luaL_optinteger(L, 2, 5)));
    if (fd < 0)
        return fail(L, "can't listen (port busy?)");
    track(L, fd);
    lua_pushinteger(L, fd);
    return 1;
}

int n_accept(lua_State* L) {
    const int server = checkFd(L, 1);
    const lua_Integer to = luaL_optinteger(L, 2, -1);
    const uint32_t start = millis();
    for (;;) {
        std::string peer;
        const int c = net::accept(server, &peer);
        if (c >= 0) {
            track(L, c);
            lua_pushinteger(L, c);
            lua_pushstring(L, peer.c_str());
            return 2;
        }
        if ((to >= 0 && millis() - start >= uint32_t(to)) || aborted(L))
            return fail(L, "timeout");
        sleepMs(5);
    }
}

int n_send(lua_State* L) {
    const int fd = checkFd(L, 1);
    size_t n;
    const char* d = luaL_checklstring(L, 2, &n);
    if (!net::send(fd, d, n, sockets(L).timeout[fd]))
        return fail(L, "send failed");
    lua_pushinteger(L, lua_Integer(n));
    return 1;
}

int n_receive(lua_State* L) {
    const int fd = checkFd(L, 1);
    const size_t max = size_t(luaL_optinteger(L, 2, 1024));
    lua_Integer to = luaL_optinteger(L, 3, -1);
    if (to < 0)
        to = sockets(L).timeout[fd];
    luaL_Buffer b;
    char* p = luaL_buffinitsize(L, &b, max ? max : 1);
    const uint32_t start = millis();
    for (;;) {
        const int n = net::recv(fd, p, max);
        if (n > 0) {
            luaL_pushresultsize(&b, size_t(n));
            return 1;
        }
        if (n < 0)
            return fail(L, "connection closed");
        if (millis() - start >= uint32_t(to) || aborted(L))
            return fail(L, "timeout");
        sleepMs(2);
    }
}

int n_settimeout(lua_State* L) {
    const int fd = checkFd(L, 1);
    sockets(L).timeout[fd] = uint32_t(luaL_checkinteger(L, 2));
    return 0;
}

int n_close(lua_State* L) {
    const int fd = int(luaL_checkinteger(L, 1));
    auto& t = sockets(L).timeout;
    if (t.erase(fd))
        net::close(fd);
    return 0;
}

// net.resolve(host) -> ip | nil
int n_resolve(lua_State* L) {
    {
        const std::string ip = net::resolve(luaL_checkstring(L, 1));
        if (ip.empty())
            lua_pushnil(L);
        else
            lua_pushstring(L, ip.c_str());
    }
    return 1;
}

// net.ping(ip [, timeout_ms = 1000]) -> rtt_ms, ttl | nil (ICMP echo)
int n_ping(lua_State* L) {
    int rtt, ttl = 0;
    {
        const std::string ip = luaL_checkstring(L, 1);
        rtt = net::ping(ip, uint32_t(luaL_optinteger(L, 2, 1000)), &ttl);
    }
    if (rtt < 0) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, rtt);
    lua_pushinteger(L, ttl);
    return 2;
}

// net.trace(ip, ttl [, timeout_ms = 1000]) -> addr, rtt_ms, reached | nil (крок traceroute)
int n_trace(lua_State* L) {
    const char* ip = luaL_checkstring(L, 1);
    const int ttl = int(luaL_checkinteger(L, 2));
    const uint32_t to = uint32_t(luaL_optinteger(L, 3, 1000));
    luaL_argcheck(L, ttl > 0 && ttl < 256, 2, "1..255");
    int rtt = 0;
    bool reached = false;
    {
        const std::string from = net::trace(ip, ttl, to, rtt, reached);
        if (from.empty())
            lua_pushnil(L);
        else
            lua_pushstring(L, from.c_str());
    }
    if (lua_isnil(L, -1))
        return 1;
    lua_pushinteger(L, rtt);
    lua_pushboolean(L, reached);
    return 3;
}

// net.connections() -> {{local_ip, local_port, remote_ip, remote_port, state}, ...}
int n_connections(lua_State* L) {
    const std::vector<net::Connection> v = net::connections();
    lua_createtable(L, int(v.size()), 0);
    for (size_t i = 0; i < v.size(); i++) {
        lua_createtable(L, 0, 5);
        lua_pushstring(L, v[i].localIp.c_str());
        lua_setfield(L, -2, "local_ip");
        lua_pushinteger(L, v[i].localPort);
        lua_setfield(L, -2, "local_port");
        lua_pushstring(L, v[i].remoteIp.c_str());
        lua_setfield(L, -2, "remote_ip");
        lua_pushinteger(L, v[i].remotePort);
        lua_setfield(L, -2, "remote_port");
        lua_pushstring(L, v[i].state);
        lua_setfield(L, -2, "state");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    return 1;
}

// ---------------------------------------------------------------- mqtt

const char* const MQTT = "nilka.mqtt";

struct Mqtt {
    int fd = -1;
    uint16_t keepalive = 60;
    uint16_t nextId = 1;
    uint32_t lastSend = 0;
    std::string in;
    std::deque<std::pair<std::string, std::string>>* queue = nullptr;
};

void putLen(std::string& s, size_t n) {
    do {
        uint8_t b = n % 128;
        n /= 128;
        if (n)
            b |= 0x80;
        s += char(b);
    } while (n);
}

void putStr(std::string& s, const std::string& v) {
    s += char(v.size() >> 8);
    s += char(v.size() & 0xFF);
    s += v;
}

bool sendPacket(Mqtt* m, uint8_t type, const std::string& body) {
    std::string p(1, char(type));
    putLen(p, body.size());
    p += body;
    if (m->fd < 0 || !net::send(m->fd, p.data(), p.size(), 5000)) {
        net::close(m->fd);
        m->fd = -1;
        return false;
    }
    m->lastSend = millis();
    return true;
}

std::string id16(uint16_t id) {
    return std::string{char(id >> 8), char(id & 0xFF)};
}

// Прочитати доступне, розібрати пакети. connack — сюди код CONNACK (якщо прийшов)
void pump(Mqtt* m, int* connack = nullptr) {
    if (m->fd < 0)
        return;
    char buf[1024];
    for (;;) {
        const int n = net::recv(m->fd, buf, sizeof(buf));
        if (n < 0) {
            net::close(m->fd);
            m->fd = -1;
            return;
        }
        if (n == 0)
            break;
        m->in.append(buf, size_t(n));
    }
    for (;;) {
        if (m->in.size() < 2)
            break;
        size_t len = 0, mul = 1, i = 1;
        bool ok = false;
        while (i < m->in.size() && i < 5) {
            const uint8_t b = uint8_t(m->in[i++]);
            len += (b & 127) * mul;
            mul *= 128;
            if (!(b & 0x80)) {
                ok = true;
                break;
            }
        }
        if (!ok || m->in.size() < i + len)
            break;
        const uint8_t type = uint8_t(m->in[0]);
        const std::string body = m->in.substr(i, len);
        m->in.erase(0, i + len);
        switch (type >> 4) {
            case 2: // CONNACK
                if (connack && body.size() >= 2)
                    *connack = uint8_t(body[1]);
                break;
            case 3: { // PUBLISH
                const int qos = (type >> 1) & 3;
                if (body.size() < 2)
                    break;
                const size_t tl = size_t(uint8_t(body[0])) << 8 | uint8_t(body[1]);
                size_t off = 2 + tl;
                if (off > body.size())
                    break;
                std::string topic = body.substr(2, tl);
                uint16_t pid = 0;
                if (qos) {
                    if (off + 2 > body.size())
                        break;
                    pid = uint16_t(uint8_t(body[off]) << 8 | uint8_t(body[off + 1]));
                    off += 2;
                }
                m->queue->emplace_back(std::move(topic), body.substr(off));
                if (m->queue->size() > 64) // скрипт не читає — старі викидаємо
                    m->queue->pop_front();
                if (qos == 1)
                    sendPacket(m, 0x40, id16(pid)); // PUBACK
                else if (qos == 2)
                    sendPacket(m, 0x50, id16(pid)); // PUBREC
                break;
            }
            case 5: // PUBREC на наш QoS 2 -> PUBREL
                if (body.size() >= 2)
                    sendPacket(m, 0x62, body.substr(0, 2));
                break;
            case 6: // PUBREL -> PUBCOMP
                if (body.size() >= 2)
                    sendPacket(m, 0x70, body.substr(0, 2));
                break;
            default: // PUBACK, PUBCOMP, SUBACK, UNSUBACK, PINGRESP
                break;
        }
    }
    if (m->fd >= 0 && m->keepalive && millis() - m->lastSend > uint32_t(m->keepalive) * 500)
        sendPacket(m, 0xC0, ""); // PINGREQ
}

Mqtt* checkMqtt(lua_State* L) {
    return static_cast<Mqtt*>(luaL_checkudata(L, 1, MQTT));
}

std::string optField(lua_State* L, const char* k, const char* def = "") {
    lua_getfield(L, 1, k);
    std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : def;
    lua_pop(L, 1);
    return v;
}

int m_connect(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const std::string host = optField(L, "host");
    if (host.empty())
        return fail(L, "host required");
    lua_getfield(L, 1, "port");
    const int port = int(luaL_optinteger(L, -1, 1883));
    lua_getfield(L, 1, "keepalive");
    const int keep = int(luaL_optinteger(L, -1, 60));
    lua_pop(L, 2);
    std::string cid = optField(L, "client_id");
    if (cid.empty()) {
        char b[24];
        snprintf(b, sizeof(b), "nilka-%06x", unsigned(millis() & 0xFFFFFF));
        cid = b;
    }
    const std::string user = optField(L, "username"), pass = optField(L, "password");
    std::string err;
    const int fd = net::connectTcp(host, uint16_t(port), 5000, &err);
    if (fd < 0)
        return fail(L, err.c_str());
    Mqtt* m = static_cast<Mqtt*>(lua_newuserdatauv(L, sizeof(Mqtt), 0));
    new (m) Mqtt();
    m->queue = new std::deque<std::pair<std::string, std::string>>();
    luaL_setmetatable(L, MQTT);
    m->fd = fd;
    m->keepalive = uint16_t(keep);
    std::string body;
    putStr(body, "MQTT");
    body += char(4); // 3.1.1
    uint8_t flags = 0x02; // clean session
    if (!user.empty())
        flags |= 0x80;
    if (!pass.empty())
        flags |= 0x40;
    body += char(flags);
    body += char(keep >> 8);
    body += char(keep & 0xFF);
    putStr(body, cid);
    if (!user.empty())
        putStr(body, user);
    if (!pass.empty())
        putStr(body, pass);
    if (!sendPacket(m, 0x10, body))
        return fail(L, "send failed");
    int code = -1;
    const uint32_t start = millis();
    while (code < 0 && m->fd >= 0 && millis() - start < 5000 && !aborted(L)) {
        pump(m, &code);
        if (code < 0)
            sleepMs(10);
    }
    if (code != 0) {
        net::close(m->fd);
        m->fd = -1;
        static const char* const why[] = {"", "bad protocol", "client id rejected", "server unavailable", "bad username or password", "not authorized"};
        return fail(L, code < 0 ? "no CONNACK" : code < 6 ? why[code] : "refused");
    }
    return 1;
}

int m_connected(lua_State* L) {
    Mqtt* m = checkMqtt(L);
    pump(m);
    lua_pushboolean(L, m->fd >= 0);
    return 1;
}

int m_subscribe(lua_State* L, bool sub) {
    Mqtt* m = checkMqtt(L);
    const std::string topic = luaL_checkstring(L, 2);
    std::string body = id16(m->nextId++);
    putStr(body, topic);
    if (sub)
        body += char(luaL_optinteger(L, 3, 0) & 3);
    if (!sendPacket(m, sub ? 0x82 : 0xA2, body))
        return fail(L, "not connected");
    lua_pushboolean(L, 1);
    return 1;
}

int m_sub(lua_State* L) {
    return m_subscribe(L, true);
}

int m_unsub(lua_State* L) {
    return m_subscribe(L, false);
}

int m_publish(lua_State* L) {
    Mqtt* m = checkMqtt(L);
    const std::string topic = luaL_checkstring(L, 2);
    size_t n;
    const char* payload = luaL_optlstring(L, 3, "", &n);
    const int qos = int(luaL_optinteger(L, 4, 0) & 3);
    const bool retain = lua_toboolean(L, 5);
    std::string body;
    putStr(body, topic);
    if (qos)
        body += id16(m->nextId++);
    body.append(payload, n);
    if (!sendPacket(m, uint8_t(0x30 | qos << 1 | (retain ? 1 : 0)), body))
        return fail(L, "not connected");
    pump(m);
    lua_pushboolean(L, 1);
    return 1;
}

int m_receive(lua_State* L) {
    Mqtt* m = checkMqtt(L);
    pump(m);
    if (m->queue->empty()) {
        lua_pushnil(L);
        return 1;
    }
    auto msg = std::move(m->queue->front());
    m->queue->pop_front();
    lua_createtable(L, 0, 2);
    lua_pushlstring(L, msg.first.data(), msg.first.size());
    lua_setfield(L, -2, "topic");
    lua_pushlstring(L, msg.second.data(), msg.second.size());
    lua_setfield(L, -2, "payload");
    return 1;
}

int m_disconnect(lua_State* L) {
    Mqtt* m = checkMqtt(L);
    if (m->fd >= 0) {
        sendPacket(m, 0xE0, "");
        net::close(m->fd);
        m->fd = -1;
    }
    return 0;
}

int m_gc(lua_State* L) {
    Mqtt* m = static_cast<Mqtt*>(luaL_checkudata(L, 1, MQTT));
    if (m->fd >= 0)
        net::close(m->fd);
    m->fd = -1;
    delete m->queue;
    m->queue = nullptr;
    m->~Mqtt();
    return 0;
}

// ---------------------------------------------------------------- crypto

std::string checkKey(lua_State* L, int i) {
    size_t n;
    const char* k = luaL_checklstring(L, i, &n);
    if (n != 16 && n != 24 && n != 32)
        luaL_error(L, "crypto: key must be 16, 24 or 32 bytes (got %d)", int(n));
    return std::string(k, n);
}

int c_encrypt(lua_State* L) {
    size_t n;
    const char* plain = luaL_checklstring(L, 1, &n);
    const std::string key = checkKey(L, 2);
    const size_t pad = 16 - n % 16;
    std::string buf(plain, n);
    buf.append(pad, char(pad));
    uint8_t iv[16];
    nilka::crypto::random(iv, 16);
    std::string out(buf.size(), '\0');
    if (!nilka::crypto::aesCbc(true, reinterpret_cast<const uint8_t*>(key.data()), key.size(), iv,
                               reinterpret_cast<const uint8_t*>(buf.data()), reinterpret_cast<uint8_t*>(&out[0]), buf.size()))
        return fail(L, "encrypt failed");
    const std::string hex = nilka::crypto::toHex(iv, 16) + nilka::crypto::toHex(out.data(), out.size());
    lua_pushlstring(L, hex.data(), hex.size());
    return 1;
}

int c_decrypt(lua_State* L) {
    std::string bin;
    if (!nilka::crypto::fromHex(luaL_checkstring(L, 1), bin) || bin.size() < 32 || bin.size() % 16)
        return fail(L, "bad data");
    const std::string key = checkKey(L, 2);
    std::string out(bin.size() - 16, '\0');
    if (!nilka::crypto::aesCbc(false, reinterpret_cast<const uint8_t*>(key.data()), key.size(),
                               reinterpret_cast<const uint8_t*>(bin.data()), reinterpret_cast<const uint8_t*>(bin.data()) + 16,
                               reinterpret_cast<uint8_t*>(&out[0]), out.size()))
        return fail(L, "decrypt failed");
    const size_t pad = uint8_t(out.back());
    if (pad < 1 || pad > 16 || pad > out.size())
        return fail(L, "wrong key or data");
    for (size_t i = out.size() - pad; i < out.size(); i++)
        if (uint8_t(out[i]) != pad)
            return fail(L, "wrong key or data");
    lua_pushlstring(L, out.data(), out.size() - pad);
    return 1;
}

// crypto.aes_ctr(data, key, iv) -> string: шифрує й розшифровує; iv — 16 байтів, лічильник — весь блок (big-endian)
int c_aes_ctr(lua_State* L) {
    size_t n, kn, ivn;
    const char* d = luaL_checklstring(L, 1, &n);
    const char* k = luaL_checklstring(L, 2, &kn);
    const char* iv = luaL_checklstring(L, 3, &ivn);
    luaL_argcheck(L, kn == 16 || kn == 24 || kn == 32, 2, "key must be 16, 24 or 32 bytes");
    luaL_argcheck(L, ivn == 16, 3, "iv must be 16 bytes");
    luaL_Buffer b;
    char* out = luaL_buffinitsize(L, &b, n);
    {
        nilka::crypto::AesCtr c(reinterpret_cast<const uint8_t*>(k), kn, reinterpret_cast<const uint8_t*>(iv));
        c.crypt(reinterpret_cast<const uint8_t*>(d), reinterpret_cast<uint8_t*>(out), n);
    }
    luaL_pushresultsize(&b, n);
    return 1;
}

// crypto.x25519(priv) -> відкритий ключ; crypto.x25519(priv, peer) -> спільний секрет | nil, err. Усе — по 32 байти
int c_x25519(lua_State* L) {
    size_t n, pn = 0;
    const char* priv = luaL_checklstring(L, 1, &n);
    const char* peer = luaL_optlstring(L, 2, nullptr, &pn);
    luaL_argcheck(L, n == 32, 1, "key must be 32 bytes");
    luaL_argcheck(L, !peer || pn == 32, 2, "key must be 32 bytes");
    uint8_t out[32];
    if (!peer)
        nilka::crypto::x25519Public(reinterpret_cast<const uint8_t*>(priv), out);
    else if (!nilka::crypto::x25519(reinterpret_cast<const uint8_t*>(priv), reinterpret_cast<const uint8_t*>(peer), out))
        return fail(L, "bad peer key");
    lua_pushlstring(L, reinterpret_cast<const char*>(out), sizeof out);
    return 1;
}

int c_md5(lua_State* L) {
    size_t n;
    const char* d = luaL_checklstring(L, 1, &n);
    uint8_t h[16];
    nilka::crypto::md5(d, n, h);
    lua_pushstring(L, nilka::crypto::toHex(h, 16).c_str());
    return 1;
}

int c_sha256(lua_State* L) {
    size_t n;
    const char* d = luaL_checklstring(L, 1, &n);
    uint8_t h[32];
    nilka::crypto::sha256(d, n, h);
    lua_pushstring(L, nilka::crypto::toHex(h, 32).c_str());
    return 1;
}

int c_crc32(lua_State* L) {
    size_t n;
    const char* d = luaL_checklstring(L, 1, &n);
    lua_pushinteger(L, lua_Integer(nilka::crypto::crc32(d, n)));
    return 1;
}

// crypto.hash("sha256" | "md5" | "crc32") -> h; h:update(s) -> h; h:hex()
constexpr const char* HASH = "nilka.hash";

nilka::crypto::Hash& hashArg(lua_State* L) {
    auto** p = static_cast<nilka::crypto::Hash**>(luaL_checkudata(L, 1, HASH));
    luaL_argcheck(L, *p, 1, "closed hash");
    return **p;
}

int c_hash(lua_State* L) {
    static const char* const KINDS[] = {"md5", "sha256", "crc32", nullptr};
    const int k = luaL_checkoption(L, 1, nullptr, KINDS);
    auto** p = static_cast<nilka::crypto::Hash**>(lua_newuserdatauv(L, sizeof(void*), 0));
    *p = nullptr;
    luaL_setmetatable(L, HASH);
    *p = new nilka::crypto::Hash(nilka::crypto::Hash::Kind(k));
    return 1;
}

int h_update(lua_State* L) {
    size_t n;
    const char* d = luaL_checklstring(L, 2, &n);
    hashArg(L).update(d, n);
    lua_settop(L, 1);
    return 1;
}

int h_hex(lua_State* L) {
    nilka::crypto::Hash& h = hashArg(L);
    h.hex();
    lua_pushstring(L, h.hex().c_str());
    return 1;
}

int h_gc(lua_State* L) {
    auto** p = static_cast<nilka::crypto::Hash**>(luaL_checkudata(L, 1, HASH));
    delete *p;
    *p = nullptr;
    return 0;
}

int c_b64enc(lua_State* L) {
    size_t n;
    const char* d = luaL_checklstring(L, 1, &n);
    lua_pushstring(L, nilka::crypto::base64Encode(d, n).c_str());
    return 1;
}

int c_b64dec(lua_State* L) {
    std::string out;
    if (!nilka::crypto::base64Decode(luaL_checkstring(L, 1), out))
        return fail(L, "bad base64");
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int c_random(lua_State* L) {
    const lua_Integer n = luaL_checkinteger(L, 1);
    luaL_argcheck(L, n >= 0 && n <= 65536, 1, "0..65536");
    std::string s(size_t(n), '\0');
    if (n)
        nilka::crypto::random(&s[0], size_t(n));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

// ---------------------------------------------------------------- Lua-частина

const char HTTPSERVER[] = R"lua(
-- httpserver: простий HTTP/1.0-сервер поверх net (запит — таблиця, відповідь закриває з'єднання)
local STATUS = {[200]="OK", [201]="Created", [204]="No Content", [301]="Moved Permanently", [302]="Found",
  [304]="Not Modified", [400]="Bad Request", [401]="Unauthorized", [403]="Forbidden", [404]="Not Found",
  [405]="Method Not Allowed", [500]="Internal Server Error", [503]="Service Unavailable"}
httpserver = {}
function httpserver.listen(port, backlog) return net.listen(port, backlog) end
function httpserver.close(fd) return net.close(fd) end
function httpserver.accept(server, timeout_ms)
  local fd, ip = net.accept(server, timeout_ms)
  if not fd then return nil, ip end
  local buf = ""
  while not buf:find("\r\n\r\n", 1, true) do
    local d, err = net.receive(fd, 2048, 5000)
    if not d then net.close(fd) return nil, err end
    buf = buf .. d
    if #buf > 16384 then net.close(fd) return nil, "header too large" end
  end
  local head, body = buf:match("^(.-)\r\n\r\n(.*)$")
  local method, target = head:match("^(%S+)%s+(%S+)")
  if not method then net.close(fd) return nil, "bad request" end
  local path, query = target:match("^([^?]*)%??(.*)$")
  local headers = {}
  for k, v in head:gmatch("\r\n([^:\r\n]+):[ \t]*([^\r\n]*)") do headers[k:lower()] = v end
  local len = tonumber(headers["content-length"] or "0") or 0
  while #body < len do
    local d = net.receive(fd, math.min(4096, len - #body), 5000)
    if not d then break end
    body = body .. d
  end
  return {fd = fd, client_ip = ip, method = method, path = path, query = query, headers = headers, body = body}
end
function httpserver.respond(fd, status, headers, body)
  body = body or ""
  local h = {"HTTP/1.0 " .. status .. " " .. (STATUS[status] or "Status")}
  local has = {}
  for k, v in pairs(headers or {}) do h[#h + 1] = k .. ": " .. tostring(v); has[k:lower()] = true end
  if not has["content-type"] then h[#h + 1] = "Content-Type: text/html; charset=utf-8" end
  h[#h + 1] = "Content-Length: " .. #body
  h[#h + 1] = "Connection: close"
  net.send(fd, table.concat(h, "\r\n") .. "\r\n\r\n" .. body)
  net.close(fd)
end

)lua";

const char TRANSFORMS[] = R"lua(
-- transforms: лінійне перетворення 2x2 (масштаб, поворот за годинниковою в градусах); display.image(img, x, y, t)
local T = {}
T.__index = T
local function mk(a, b, c, d) return setmetatable({a = a, b = b, c = c, d = d}, T) end
transforms = {new = function() return mk(1, 0, 0, 1) end}
transform = transforms
function T:multiply(o) -- self * o: спершу o, потім self
  return mk(self.a * o.a + self.b * o.c, self.a * o.b + self.b * o.d, self.c * o.a + self.d * o.c, self.c * o.b + self.d * o.d)
end
function T:scale(x, y) return mk(x, 0, 0, y or x):multiply(self) end
function T:rotate(deg)
  local r = math.rad(deg)
  local c, s = math.cos(r), math.sin(r)
  return mk(c, -s, s, c):multiply(self)
end
function T:inverse()
  local det = self.a * self.d - self.b * self.c
  if det == 0 then error("transform is not invertible") end
  return mk(self.d / det, -self.b / det, -self.c / det, self.a / det)
end
function T:vtransform(x, y) return self.a * x + self.b * y, self.c * x + self.d * y end
function T:get() return {{self.a, self.b}, {self.c, self.d}} end
function T:set(m) self.a, self.b, self.c, self.d = m[1][1], m[1][2], m[2][1], m[2][2] end

)lua";

const char GEOMETRY[] = R"lua(
geometry = {}
local function orient(ax, ay, bx, by, cx, cy) return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax) end
local function onSeg(ax, ay, bx, by, px, py)
  return math.min(ax, bx) <= px and px <= math.max(ax, bx) and math.min(ay, by) <= py and py <= math.max(ay, by)
end
function geometry.intersect_lines(ax, ay, bx, by, cx, cy, dx, dy)
  local d1, d2 = orient(cx, cy, dx, dy, ax, ay), orient(cx, cy, dx, dy, bx, by)
  local d3, d4 = orient(ax, ay, bx, by, cx, cy), orient(ax, ay, bx, by, dx, dy)
  if ((d1 > 0 and d2 < 0) or (d1 < 0 and d2 > 0)) and ((d3 > 0 and d4 < 0) or (d3 < 0 and d4 > 0)) then return true end
  return (d1 == 0 and onSeg(cx, cy, dx, dy, ax, ay)) or (d2 == 0 and onSeg(cx, cy, dx, dy, bx, by))
      or (d3 == 0 and onSeg(ax, ay, bx, by, cx, cy)) or (d4 == 0 and onSeg(ax, ay, bx, by, dx, dy))
end
function geometry.intersect_aabb(ax, ay, aw, ah, bx, by, bw, bh)
  return ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah
end
function geometry.point_in_rect(px, py, x, y, w, h) return px >= x and px < x + w and py >= y and py < y + h end
function geometry.point_in_circle(px, py, cx, cy, r) return (px - cx) ^ 2 + (py - cy) ^ 2 <= r * r end
function geometry.intersect_circles(ax, ay, ar, bx, by, br) return (ax - bx) ^ 2 + (ay - by) ^ 2 <= (ar + br) ^ 2 end
)lua";

} // namespace

static void openNet(lua_State* L) {
    // Сокети скрипта: закриваються збирачем сміття при lua_close
    auto** p = static_cast<Sockets**>(lua_newuserdatauv(L, sizeof(Sockets*), 0));
    *p = new Sockets();
    lua_newtable(L);
    lua_pushcfunction(L, sockets_gc);
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, SOCKETS);

    static const luaL_Reg netFns[] = {
        {"connect", n_connect}, {"listen", n_listen}, {"accept", n_accept}, {"send", n_send},
        {"receive", n_receive}, {"settimeout", n_settimeout}, {"close", n_close}, {"resolve", n_resolve}, {"ping", n_ping}, {"trace", n_trace}, {"connections", n_connections}, {nullptr, nullptr},
    };
    luaL_newlib(L, netFns);
    lua_setglobal(L, "net");
}

static void openMqtt(lua_State* L) {

    luaL_newmetatable(L, MQTT);
    lua_pushcfunction(L, m_gc);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);
    static const luaL_Reg mqttFns[] = {
        {"connect", m_connect}, {"connected", m_connected}, {"subscribe", m_sub}, {"unsubscribe", m_unsub},
        {"publish", m_publish}, {"receive", m_receive}, {"disconnect", m_disconnect}, {nullptr, nullptr},
    };
    luaL_newlib(L, mqttFns);
    lua_setglobal(L, "mqtt");
}

static void openCrypto(lua_State* L) {

    static const luaL_Reg hashFns[] = {{"update", h_update}, {"hex", h_hex}, {"__gc", h_gc}, {nullptr, nullptr}};
    luaL_newmetatable(L, HASH);
    luaL_setfuncs(L, hashFns, 0);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);
    static const luaL_Reg cryptoFns[] = {
        {"encrypt", c_encrypt}, {"decrypt", c_decrypt}, {"aes_ctr", c_aes_ctr}, {"x25519", c_x25519}, {"md5", c_md5}, {"sha256", c_sha256}, {"crc32", c_crc32}, {"hash", c_hash},
        {"base64_encode", c_b64enc}, {"base64_decode", c_b64dec}, {"random", c_random}, {nullptr, nullptr},
    };
    luaL_newlib(L, cryptoFns);
    lua_setglobal(L, "crypto");
}

// Модуль на Lua: код сам кладе глобальні (у закрите оточення — lazy.cpp)
static void chunk(lua_State* L, const char* code, size_t n, const char* name) {
    if (luaL_loadbuffer(L, code, n, name) != LUA_OK)
        lua_error(L);
    lua_call(L, 0, 0);
}

static void openHttpserver(lua_State* L) {
    chunk(L, HTTPSERVER, sizeof(HTTPSERVER) - 1, "=httpserver");
}

static void openTransforms(lua_State* L) {
    chunk(L, TRANSFORMS, sizeof(TRANSFORMS) - 1, "=transforms");
}

static void openGeometry(lua_State* L) {
    chunk(L, GEOMETRY, sizeof(GEOMETRY) - 1, "=geometry");
}

extern const Module NET_MODULES[];
const Module NET_MODULES[] = {
    {"net", openNet, true},
    {"mqtt", openMqtt},
    {"crypto", openCrypto},
    {"httpserver", openHttpserver},
    {"transforms", openTransforms},
    {"transform", openTransforms},
    {"geometry", openGeometry},
    {nullptr, nullptr},
};

} // namespace luart
