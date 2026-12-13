-- @name    hostname
-- @desc    Show or set the network name
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): hostname [NAME] ("" — за замовчуванням nilka-xxyyzz). Ім'я — mDNS, DHCP
if arg[1] == "-h" or arg[1] == "--help" then
    print("usage: hostname [NAME]   (\"\" - default)")
elseif arg[1] then
    wifi.set_hostname(arg[1])
else
    print(wifi.hostname())
end
