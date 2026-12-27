-- Хеш файлу частинами (пам'яті треба ~32 КБ, без PSRAM — 4, хоч який файл): спільне для sha256sum, md5sum, cksum, pkg.
local M = {}

-- file("/sd/x.zip", "sha256") -> hex, розмір | nil, помилка; "-" — stdin
function M.file(name, algo)
    local h = crypto.hash(algo)
    if name == "-" then
        if term.stdin() == "none" then return nil, "no input" end -- фонова команда: не відкривати діалог
        local d = io.read("a") or ""
        return h:update(d):hex(), #d
    end
    if fs.is_dir(name) then return nil, name .. ": is a directory" end
    local f, err = io.open(name, "rb")
    if not f then return nil, name .. ": " .. tostring(err):gsub("^.*: ", "") end
    local size, part = 0, sys.heap().psram.total > 0 and 16384 or 2048
    while true do
        local d, e = f:read(part)
        if not d then
            f:close()
            if e then return nil, name .. ": " .. e end
            return h:hex(), size
        end
        h:update(d)
        size = size + #d
    end
end

-- Команда цілком: show(hex, розмір, ім'я) -> рядок
function M.main(prog, algo, files, show)
    if #files == 0 then files = {"-"} end
    local failed = false
    for _i, f in ipairs(files) do
        local hex, size = M.file(f, algo)
        if hex then
            print(show(hex, size, f))
        else
            io.stderr:write(prog, ": ", size, "\n")
            failed = true
        end
    end
    if failed then os.exit(1) end
end

return M
