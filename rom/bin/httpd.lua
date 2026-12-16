-- @name    httpd
-- @desc    Share a folder over HTTP
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): папка — у браузері (списки й файли, лише читання) до ^C. Без пароля: бачить кожен
-- у мережі, хто знає адресу; доступно лише те, що може читати користувач, який запустив.
local getopt = require("getopt")
local opts, a = getopt(arg, {
    usage = "httpd [-p PORT] [-q] [DIR]",
    desc = "Share DIR (default - current) over HTTP, read only, no password; ^C stops",
    {"p", "port", "port (default 8000)", arg = "PORT"},
    {"q", "quiet", "don't print requests"},
    max = 1,
})
local port = math.tointeger(tonumber(opts.port or 8000) or 0) or 0
local root = fs.path(a[1] or ".")
if root ~= "/" then root = root:gsub("/+$", "") end
if not fs.is_dir(root) then
    io.stderr:write("httpd: ", root, ": no such directory\n")
    os.exit(1)
end
local srv = port > 0 and port < 65536 and net.listen(port, 4)
if not srv then
    io.stderr:write("httpd: can't listen on port ", tostring(opts.port or port), "\n")
    os.exit(1)
end
local ip = wifi.ip()
print(string.format("Serving %s on http://%s%s/  (^C - stop)", root, ip and ip ~= "" and ip or "127.0.0.1", port == 80 and "" or ":" .. port))

local TYPES = {html = "text/html; charset=utf-8", htm = "text/html; charset=utf-8", txt = "text/plain; charset=utf-8",
    lua = "text/plain; charset=utf-8", md = "text/plain; charset=utf-8", log = "text/plain; charset=utf-8",
    sh = "text/plain; charset=utf-8", conf = "text/plain; charset=utf-8", csv = "text/csv; charset=utf-8",
    css = "text/css", js = "text/javascript", json = "application/json", png = "image/png", jpg = "image/jpeg",
    jpeg = "image/jpeg", gif = "image/gif", bmp = "image/bmp", svg = "image/svg+xml", ico = "image/x-icon",
    mp3 = "audio/mpeg", wav = "audio/wav", pdf = "application/pdf", zip = "application/zip"}
local function escape(s) return (s:gsub('[&<>"]', {["&"] = "&amp;", ["<"] = "&lt;", [">"] = "&gt;", ['"'] = "&quot;"})) end
local function encode(s) return (s:gsub("[^%w%-%._~/]", function(c) return string.format("%%%02X", c:byte()) end)) end
local function size(n)
    if n < 1024 then return string.format("%d B", math.floor(n)) end
    if n < 1048576 then return string.format("%.1f KB", n / 1024) end
    return string.format("%.1f MB", n / 1048576)
end

local function reply(fd, status, headers, body)
    net.send(fd, "HTTP/1.0 " .. status .. "\r\nServer: nilka\r\nConnection: close\r\n" .. (headers or "") ..
        "Content-Length: " .. #body .. "\r\n\r\n" .. body)
end
local function err(fd, status)
    reply(fd, status, "Content-Type: text/plain\r\n", status .. "\n")
    return status
end
-- Шлях запиту -> шлях на пристрої; nil — поза папкою
local function target(url)
    local p = url:match("^[^?#]*"):gsub("%%(%x%x)", function(h) return string.char(tonumber(h, 16)) end)
    if p:sub(1, 1) ~= "/" or p:find("[%z\\]") then return nil end
    for part in p:gmatch("[^/]+") do
        -- FAT відкидає крапки й пробіли в кінці імені: "... " теж могло б вивести назовні
        if part:find("^[%. ]+$") then return nil end
    end
    return (root == "/" and "" or root) .. p:gsub("/+", "/"), p
end

local function serve(fd, request)
    local method, url = request:match("^(%u+) (%S+)")
    if not method then return err(fd, "400 Bad Request"), "?" end
    if method ~= "GET" and method ~= "HEAD" then return err(fd, "405 Method Not Allowed"), url end
    local path, shown = target(url)
    if not path then return err(fd, "403 Forbidden"), url end
    local bare = path:gsub("/+$", "")
    if bare == "" then bare = "/" end
    if fs.is_dir(bare) then
        if shown:sub(-1) ~= "/" then -- відносні посилання у списку працюють лише з "/" у кінці
            reply(fd, "301 Moved Permanently", "Location: " .. encode(shown) .. "/\r\n", "")
            return "301", url
        end
        if fs.exists(path .. "index.html") then
            path = path .. "index.html"
        else
            local items = fs.list(bare)
            if not items then return err(fd, "403 Forbidden"), url end
            local t = {"<!DOCTYPE html><meta charset=utf-8><meta name=viewport content='width=device-width'><title>", escape(shown),
                "</title><style>body{font:16px sans-serif;margin:1em}td{padding:.2em 1em .2em 0}</style><h3>", escape(shown),
                "</h3><table>"}
            if shown ~= "/" then t[#t + 1] = "<tr><td><a href='../'>../</a><td>" end
            for _i, e in ipairs(items) do
                local name = e.name .. (e.dir and "/" or "")
                t[#t + 1] = '<tr><td><a href="./' .. encode(name) .. '">' .. escape(name) .. "</a><td>" .. (e.dir and "" or size(e.size))
            end
            t[#t + 1] = "</table>"
            reply(fd, "200 OK", "Content-Type: text/html; charset=utf-8\r\n", table.concat(t))
            return "200", url
        end
    end
    local f = io.open(path, "rb")
    if not f then return err(fd, fs.exists(path) and "403 Forbidden" or "404 Not Found"), url end
    local n = f:seek("end")
    f:seek("set", 0)
    local ext = (path:match("%.(%w+)$") or ""):lower()
    net.send(fd, "HTTP/1.0 200 OK\r\nServer: nilka\r\nConnection: close\r\nContent-Type: " .. (TYPES[ext] or "application/octet-stream") ..
        "\r\nContent-Length: " .. n .. "\r\n\r\n")
    if method == "GET" then
        while true do
            local d = f:read(4096)
            if not d or not net.send(fd, d) then break end
        end
    end
    f:close()
    return "200", url
end

-- Браузери відкривають з'єднання наперед і мовчать: чекаємо запити від усіх одразу, не від одного
local waiting = {}
while true do
    local fd, peer = net.accept(srv, #waiting > 0 and 5 or 100)
    if fd then
        net.settimeout(fd, 5000)
        waiting[#waiting + 1] = {fd = fd, ip = peer, buf = "", since = sys.millis()}
    end
    for i = #waiting, 1, -1 do
        local c = waiting[i]
        local d, why = net.receive(c.fd, 2048, 0)
        if d then c.buf = c.buf .. d end
        local full = c.buf:find("\r\n\r\n", 1, true)
        if full or (not d and why ~= "timeout") or #c.buf > 8192 or sys.millis() - c.since > 10000 then
            table.remove(waiting, i)
            if full then
                local status, url = serve(c.fd, c.buf)
                if not opts.quiet then print(string.format("%s %s %s", c.ip, status:match("^%S+"), url)) end
            end
            net.close(c.fd)
        end
    end
end
