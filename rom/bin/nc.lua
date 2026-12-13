-- @name    nc
-- @desc    TCP client and server (netcat)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Інтерактивно: набране рядками — у сокет, отримане — на екран; ^C / ^D — кінець.
-- З конвеєра (або без термінала): надіслати stdin, вивести відповідь до закриття або -w секунд тиші.
local getopt = require("getopt")
local opts, a = getopt(arg, {
    usage = "nc [-w SEC] HOST PORT | nc -l PORT",
    desc = "Connect to HOST:PORT or wait for a connection (-l)",
    {"l", "listen", "wait for one incoming connection"},
    {"w", "wait", "quit after SEC seconds of silence (pipe mode, default 2)", arg = "SEC"},
    min = 1, max = 2,
})
local idle = math.floor((tonumber(opts.wait or 2) or 2) * 1000)
local input = term.stdin()
local tty = input == "tty"
local sock
if opts.listen then
    local srv, err = net.listen(tonumber(a[#a]) or 0, 1)
    if not srv then
        io.stderr:write("nc: can't listen on ", a[#a], ": ", tostring(err), "\n")
        os.exit(1)
    end
    io.stderr:write("listening on port ", a[#a], " ...\n")
    local peer
    sock, peer = net.accept(srv)
    net.close(srv)
    if not sock then os.exit(1) end
    io.stderr:write("connection from ", tostring(peer), "\n")
else
    if #a < 2 then
        io.stderr:write("usage: nc [-w SEC] HOST PORT | nc -l PORT\n")
        os.exit(2)
    end
    local err
    sock, err = net.connect(a[1], tonumber(a[2]) or 0, 5000)
    if not sock then
        io.stderr:write("nc: ", a[1], ":", a[2], ": ", tostring(err), "\n")
        os.exit(1)
    end
end

if not tty then
    local data = input == "pipe" and io.read("a") or nil
    if data and #data > 0 and not net.send(sock, data) then io.stderr:write("nc: send failed\n") end
    local last = sys.millis()
    while sys.millis() - last < idle do
        local d, err = net.receive(sock, 512, 50)
        if d then
            io.write(d)
            last = sys.millis()
        elseif err == "connection closed" then
            break
        end
    end
    net.close(sock)
    os.exit(0)
end

-- Інтерактивно: власне відлуння рядка, Enter — надіслати
local line = ""
while true do
    local d, err = net.receive(sock, 512, 0)
    if d then
        io.write(d)
    elseif err == "connection closed" then
        io.stderr:write("\n[connection closed]\n")
        break
    end
    local k = term.getkey(d and 0 or 20)
    if k == "ctrl+d" or k == "ctrl+c" then break end
    if k == "enter" then
        io.write("\n")
        if not net.send(sock, line .. "\n") then break end
        line = ""
    elseif k == "backspace" then
        if #line > 0 then
            line = line:gsub("[\x80-\xbf]*.$", "", 1)
            term.write("\b \b")
        end
    elseif k == "tab" then
        line = line .. "\t"
        term.write("\t")
    elseif k and #k >= 1 and not k:find("^%a%a") then -- звичайний символ (назви клавіш — "up", "ctrl+x"...)
        line = line .. k
        term.write(k)
    end
end
net.close(sock)
