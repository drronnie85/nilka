-- @name    curl
-- @desc    Transfer a URL over HTTP(S)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). -d @- — тіло зі stdin. Коди: 0, 1 — помилка мережі, 22 — -f і код >= 400.
local getopt = require("getopt")
local opts, a = getopt(arg, {
    usage = "curl [-o FILE] [-X METHOD] [-d DATA|@-] [-i] [-f] URL",
    desc = "HTTP(S) request; the response body goes to stdout (or -o FILE)",
    {"o", "output", "write the body to FILE", arg = "FILE"},
    {"X", "request", "method (GET, POST, PUT, DELETE...)", arg = "METHOD"},
    {"d", "data", "request body (@- - from stdin); default method POST", arg = "DATA"},
    {"i", "include", "print the status line first"},
    {"v", "verbose", "same as -i"},
    {"f", "fail", "exit code 22 on HTTP >= 400"},
    {"s", "silent", "(accepted, no progress anyway)"},
    min = 1, max = 1,
})
local url = a[1]
if not url:find("://", 1, true) then url = "http://" .. url end
local body = opts.data
if body == "@-" then body = term.stdin() ~= "none" and io.read("a") or "" end
local req = {url = url, method = opts.request or (body and "POST" or "GET"), body = body}
if opts.output then req.file = fs.path(opts.output) end
local r = http.execute(req)
if not r or (r.code or -1) < 0 then
    io.stderr:write("curl: ", r and r.error or "request failed", "\n")
    os.exit(1)
end
if opts.include or opts.verbose then
    local n = r.size or 0
    local size = n < 1024 and (n .. " B") or n < 1048576 and string.format("%.1f KB", n / 1024)
        or string.format("%.1f MB", n / 1048576)
    io.write(string.format("HTTP %d, %s\n\n", r.code, size))
end
if not req.file and r.response then io.write(r.response) end
if opts.fail and r.code >= 400 then os.exit(22) end
