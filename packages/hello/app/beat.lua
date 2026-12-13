-- Сервіс прикладу: раз на 10 с пише в лог (service hello-beat log)
service.interval = 10
local n = 0
function nilka.update()
    n = n + 1
    print(_("beat %d", n))
    service.set_status(_("beats: %d", n))
end
