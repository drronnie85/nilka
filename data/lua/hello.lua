-- Приклад скрипта nilka (data/ -> LittleFS: pio run -t uploadfs). Запуск — з файлового менеджера
-- (Flash/lua/hello.lua) або в telnet: lua /flash/lua/hello.lua
print("Hello from " .. sys.version() .. " on " .. sys.board())

local i = sys.info()
print(("RAM free: %d KB, PSRAM free: %d KB"):format(i.heap_free // 1024, i.psram_free // 1024))
print("WiFi: " .. wifi.state() .. " " .. wifi.ip())

for _, e in ipairs(fs.list("/flash") or {}) do
  print((e.dir and "[d] " or "    ") .. e.name)
end

local choice = ui.menu("Pick a color", {"Red", "Green", "Blue"})
if choice then
  local name = ui.input("Your name", "nilka")
  ui.alert("Hello", (name or "?") .. "\nchose #" .. choice)
end

for n = 3, 1, -1 do
  print(n .. "...")
  sys.sleep(500)
end
print("done")
