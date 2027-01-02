// nilka::http у симуляторі — WinHTTP (редиректи й TLS — системні)
#ifdef NILKA_SIM
#include "../filesystem.h"
#include "../http.h"
#include "../net.h"
#include "../os.h"

#include <stdio.h>

#include <string>

#include <windows.h>
#include <winhttp.h>

namespace nilka {
namespace http {

namespace {
std::wstring widen(const std::string& s) {
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), &w[0], int(w.size()));
    return w;
}

std::string lastError(const char* what) {
    return std::string(what) + " failed (" + std::to_string(GetLastError()) + ")";
}
} // namespace

Response execute(const Request& r) {
    Response res;
    const std::wstring url = widen(r.url);
    URL_COMPONENTS u = {};
    u.dwStructSize = sizeof(u);
    wchar_t host[256] = L"", path[2048] = L"";
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) {
        res.error = "bad url";
        return res;
    }
    if (os::appTag()) {
        char h[512] = "";
        WideCharToMultiByte(CP_UTF8, 0, host, -1, h, sizeof(h), nullptr, nullptr);
        if (net::ownAddress(h)) {
            res.error = "permission denied: own address";
            return res;
        }
    }
    // Одна сесія на весь час роботи: WinHTTP сам тримає з'єднання відкритими між запитами (keep-alive)
    static const HINTERNET s = [] {
        const std::wstring ua = widen(USER_AGENT);
        return WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }();
    HINTERNET c = s ? WinHttpConnect(s, host, u.nPort, 0) : nullptr;
    const std::wstring method = widen(r.method.empty() ? "GET" : r.method);
    HINTERNET q = c ? WinHttpOpenRequest(c, method.c_str(), path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                    : nullptr;
    auto done = [&] {
        if (q)
            WinHttpCloseHandle(q);
        if (c)
            WinHttpCloseHandle(c);
    };
    if (!q) {
        res.error = lastError("connect");
        done();
        return res;
    }
    const int t = int(r.timeoutMs);
    WinHttpSetTimeouts(q, t, t, t, t);
    std::wstring extra;
    for (const auto& f : r.headers)
        extra += widen(f.first + ": " + f.second + "\r\n");
    if (!extra.empty()) {
        DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(q, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof(never));
    }
    if (!WinHttpSendRequest(q, extra.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra.c_str(), DWORD(extra.size()), LPVOID(r.body.data()), DWORD(r.body.size()), DWORD(r.body.size()), 0) ||
        !WinHttpReceiveResponse(q, nullptr)) {
        res.error = lastError("request");
        done();
        return res;
    }
    DWORD code = 0, len = sizeof(code);
    WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
    res.code = int(code);

    FILE* f = nullptr;
    if (!r.file.empty()) {
        makeParents(r.file);
        f = fs::open(r.file, "wb");
        if (!f) {
            res.code = -1;
            res.error = "can't open " + r.file;
            done();
            return res;
        }
    }
    bool ok = true;
    char buf[8192];
    for (;;) {
        DWORD n = 0;
        if (!WinHttpReadData(q, buf, sizeof(buf), &n)) {
            ok = false;
            res.error = lastError("read");
            break;
        }
        if (n == 0)
            break;
        if (f && fwrite(buf, 1, n, f) != n) {
            ok = false;
            res.error = "write failed";
            break;
        }
        if (!f)
            res.body.append(buf, n);
        res.size += n;
    }
    done();
    if (f) {
        fclose(f);
        if (!ok || res.code < 200 || res.code >= 300)
            fs::remove(r.file);
    }
    if (!ok) {
        res.body.clear();
        res.code = -1;
    }
    return res;
}

void closeIdle() {
    // з'єднаннями керує сесія WinHTTP
}

} // namespace http
} // namespace nilka

#endif
