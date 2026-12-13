-- @name    wget
-- @desc    Download files over HTTP(S)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Повідомлення — у stderr (вивід лишається для -O -).
-- Коди виходу: 0 — готово, 1 — помилка мережі або сервера (>= 400), 2 — неправильні аргументи.
local getopt = require("getopt")
local opts, urls = getopt(arg, {
    usage = "wget [-q] [-O FILE|-] URL...",
    desc = "Download files over HTTP(S). Without -O the name is taken from the URL.",
    {"q", "quiet", "no messages"},
    {"O", "output-document", "save to FILE (- - to stdout)", arg = "FILE"},
    min = 1,
})
if opts.output_document and #urls > 1 and opts.output_document ~= "-" then
    io.stderr:write("wget: -O FILE takes one URL\n")
    os.exit(2)
end

local function say(...)
    if not opts.quiet then io.stderr:write(...) end
end

local function size(n)
    if n < 1024 then return n .. " B" end
    if n < 1024 * 1024 then return string.format("%.1f KB", n / 1024) end
    return string.format("%.1f MB", n / 1024 / 1024)
end

-- Ім'я файлу з URL: останній сегмент шляху без ?query; порожньо — index.html
local function urlFile(url)
    local p = url:gsub("[?#].*$", "")
    local path = p:match("^%a[%w+.-]*://[^/]*(/.*)$") or ""
    local name = path:match("([^/]*)$") or ""
    return name ~= "" and name or "index.html"
end

local failed = false
for _i, u in ipairs(urls) do
    local url = u:find("://", 1, true) and u or "http://" .. u
    local out = opts.output_document
    local toStdout = out == "-"
    local file = not toStdout and fs.path(out or urlFile(url)) or nil
    say("Downloading ", url, " ...\n")
    local res = http.execute{url = url, file = file}
    if res.code < 0 then
        io.stderr:write("wget: ", res.error or "error", "\n")
        failed = true
    elseif res.code >= 400 then
        if file then fs.remove(file) end
        io.stderr:write("wget: server returned ", res.code, "\n")
        failed = true
    elseif toStdout then
        io.write(res.response or "")
    else
        say("saved ", file, " (", size(res.size), ")\n")
    end
end
if failed then os.exit(1) end
