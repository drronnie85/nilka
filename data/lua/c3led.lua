-- @name    Світлодіод C3
-- @desc    Вмикає й вимикає світлодіод на модулі розширення (ESP32-C3 SuperMini)
-- @author  nilka
-- @version 1.0
-- @icon    charge

-- Світлодіод модуля — пін "LED" ("EXT 8" на C3 SuperMini). Він світить нулем: 0 — горить, 1 — згас.
-- Тап / енкодер / A — перемкнути. Поки модуль на зв'язку з хостом, світлодіодом керує хост,
-- без зв'язку модуль знову показує ним свій стан.

nilka.need_gui() -- графічний: з оболонки — помилка
local on = false
local pin = nil
local W, H, CX, CY, R

local function apply()
    if pin then
        ext.write(pin, on and 0 or 1)
    end
end

-- Модуль (пере)підключився — знайти пін і поставити поточний стан
local function attach()
    pin = ext.pin("LED") or "EXT 8"
    ext.mode(pin, "out", on and 0 or 1)
end

function nilka.init()
    W, H = display.width, display.height
    CX, CY = W // 2, H // 2
    R = math.min(W, H) // 2
    if ext.ready() then attach() end
end

function nilka.update(dt)
    if not pin and ext.ready() then attach() end
    if pin and not ext.ready() then pin = nil end -- модуль загубився: після повернення — знову attach
    local s = controller.get_state()
    if s.activate or (s.rotate or 0) ~= 0 then
        on = not on
        apply()
    end
end

function nilka.draw()
    display.clear(0x101418)
    local ready = pin ~= nil
    local col = (on and ready) and 0x3C8CFF or 0x2A333C
    local r = R // 2
    if on and ready then
        display.fill_circle(CX, CY, r + 14, 0x16304F) -- світіння
    end
    display.fill_circle(CX, CY, r, col)
    display.text(on and "ON" or "OFF", CX, CY - 24, 0xFFFFFF, 48, "center")
    local status
    if not ext.available then
        status = "немає модуля розширення"
    elseif ready then
        status = "тап — перемкнути"
    else
        status = "модуль: " .. ext.state()
    end
    display.text(status, CX, CY + r + 22, ready and 0x9AA4AE or 0xFF8A2E, 14, "center")
end
