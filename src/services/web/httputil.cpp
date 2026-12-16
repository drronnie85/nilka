#include "httputil.h"

#include <ctype.h>
#include <nilka.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace httputil {

namespace net = nilka::net;

namespace {

constexpr size_t MAX_HEADER = 4096;

std::string urlDecode(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') {
            r += ' ';
        } else if (s[i] == '%' && i + 2 < s.size()) {
            const char hex[3] = {s[i + 1], s[i + 2], 0};
            r += char(strtol(hex, nullptr, 16));
            i += 2;
        } else {
            r += s[i];
        }
    }
    return r;
}

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower(uint8_t(c)));
    return s;
}

} // namespace

// Читати до кінця заголовків; false — клієнт пішов / тайм-аут / завеликий
bool readRequest(int sock, Request& r) {
    std::string buf;
    char tmp[512];
    uint32_t last = nilka::os::millis();
    size_t end;
    while ((end = buf.find("\r\n\r\n")) == std::string::npos) {
        const int n = net::recv(sock, tmp, sizeof(tmp));
        if (n < 0 || buf.size() > MAX_HEADER)
            return false;
        if (n == 0) {
            if (nilka::os::millis() - last > IO_TIMEOUT_MS)
                return false;
            nilka::os::sleepMs(5);
            continue;
        }
        last = nilka::os::millis();
        buf.append(tmp, size_t(n));
    }
    r.body = buf.substr(end + 4);
    buf.resize(end);
    size_t pos = buf.find("\r\n");
    const std::string first = buf.substr(0, pos);
    const size_t s1 = first.find(' '), s2 = first.find(' ', s1 + 1);
    if (s1 == std::string::npos)
        return false;
    r.method = first.substr(0, s1);
    std::string target = first.substr(s1 + 1, s2 == std::string::npos ? std::string::npos : s2 - s1 - 1);
    const size_t q = target.find('?');
    r.path = target.substr(0, q);
    r.query = q == std::string::npos ? "" : target.substr(q + 1);
    while (pos != std::string::npos && pos < buf.size()) {
        const size_t next = buf.find("\r\n", pos + 2);
        const std::string line = buf.substr(pos + 2, next == std::string::npos ? std::string::npos : next - pos - 2);
        const size_t c = line.find(':');
        if (c != std::string::npos) {
            size_t v = c + 1;
            while (v < line.size() && line[v] == ' ')
                v++;
            r.headers[lower(line.substr(0, c))] = line.substr(v);
        }
        pos = next;
    }
    return true;
}

void respond(int sock, int code, const char* type, const void* body, size_t n, const char* extra) {
    const char* text = code == 200 ? "OK" : code == 302 ? "Found" : code == 401 ? "Unauthorized" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : code == 400 ? "Bad Request" : "Error";
    char head[256];
    snprintf(head, sizeof(head),
             "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: no-store\r\n%sConnection: close\r\n\r\n",
             code, text, type, unsigned(n), extra);
    net::send(sock, head, strlen(head));
    if (n)
        net::send(sock, body, n, IO_TIMEOUT_MS);
}

void respondText(int sock, int code, const std::string& s) {
    respond(sock, code, "text/plain; charset=utf-8", s.data(), s.size());
}

bool readBody(int sock, Request& r, size_t max) {
    auto it = r.headers.find("content-length");
    const size_t total = it == r.headers.end() ? 0 : size_t(strtoul(it->second.c_str(), nullptr, 10));
    if (total == 0 || total > max)
        return false;
    char tmp[256];
    uint32_t last = nilka::os::millis();
    while (r.body.size() < total) {
        const int n = net::recv(sock, tmp, sizeof(tmp));
        if (n < 0 || (n == 0 && nilka::os::millis() - last > IO_TIMEOUT_MS))
            return false;
        if (n == 0) {
            nilka::os::sleepMs(5);
            continue;
        }
        last = nilka::os::millis();
        r.body.append(tmp, size_t(n));
    }
    r.body.resize(total);
    return true;
}

std::map<std::string, std::string> parseForm(const std::string& body) {
    std::map<std::string, std::string> m;
    size_t pos = 0;
    while (pos < body.size()) {
        size_t end = body.find('&', pos);
        if (end == std::string::npos)
            end = body.size();
        const size_t eq = body.find('=', pos);
        if (eq != std::string::npos && eq < end)
            m[urlDecode(body.substr(pos, eq - pos))] = urlDecode(body.substr(eq + 1, end - eq - 1));
        pos = end + 1;
    }
    return m;
}

std::string jsonEscape(const std::string& s) {
    std::string r;
    for (char c : s) {
        if (c == '"' || c == '\\')
            r += '\\';
        if (uint8_t(c) >= 0x20)
            r += c;
    }
    return r;
}

} // namespace httputil
