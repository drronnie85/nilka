-- @name    SSH
-- @desc    Connect to computers and servers: saved hosts, one tap to log in
-- @author  nilka
-- @icon    keyboard
-- Збережені хости — звичайний ~/.ssh/config (той самий файл читає команда ssh; чужі рядки й коментарі зберігаються).
-- Тап — з'єднатися: команда ssh у «Терміналі». Довгий тап / Menu — змінити, вхід без пароля, забути ключ хоста, видалити.

nilka.need_gui() -- графічний: з оболонки — помилка

local HOME = os.getenv("HOME")
local DIR = HOME .. "/.ssh"
local CONFIG, KEY = DIR .. "/config", DIR .. "/id_ed25519"

local function quote(s) return "'" .. s:gsub("'", "'\\''") .. "'" end

-- ---------------------------------------------------------------- ~/.ssh/config: шматки від Host до Host

local function load()
  local chunks = {{lines = {}}} -- перший — усе до першого Host
  local f = io.open(CONFIG)
  if not f then return chunks end
  for line in f:lines() do
    line = line:gsub("\r$", "")
    local key, value = line:match("^%s*(%a+)[%s=]+(.-)%s*$")
    key = key and key:lower()
    if key == "host" or key == "match" then
      chunks[#chunks + 1] = {lines = {}, name = key == "host" and not value:find("[%s*?!]") and value:gsub('"', "") or nil}
    end
    local c = chunks[#chunks]
    c.lines[#c.lines + 1] = line
    if c.name and (key == "hostname" or key == "user" or key == "port") then c[key] = c[key] or value end
  end
  f:close()
  return chunks
end

local function save(chunks)
  fs.mkdir(DIR)
  local f, err = io.open(CONFIG, "w")
  if not f then return ui.alert(_("Cannot save"), tostring(err)) end
  for _i, c in ipairs(chunks) do
    for _k, line in ipairs(c.lines) do f:write(line, "\n") end
  end
  f:close()
end

local NAMES = {hostname = "HostName", user = "User", port = "Port"}
local function set(c, key, value)
  c[key] = value
  for i = 2, #c.lines do
    local k = c.lines[i]:match("^%s*(%a+)[%s=]")
    if k and k:lower() == key then
      if value then c.lines[i] = "    " .. NAMES[key] .. " " .. value else table.remove(c.lines, i) end
      return
    end
  end
  if value then table.insert(c.lines, 2, "    " .. NAMES[key] .. " " .. value) end
end

local function address(c)
  local a = c.hostname or c.name
  if c.user then a = c.user .. "@" .. a end
  if c.port and c.port ~= "22" then a = a .. ":" .. c.port end
  return a
end

-- ---------------------------------------------------------------- екрани

-- "user@host:port" -> user, host, port; nil — не адреса
local function parse(s)
  s = s:gsub("%s", "")
  local user, rest = s:match("^([^@]+)@(.+)$")
  rest = rest or s
  local host, port = rest:match("^([^:]+):(%d+)$")
  host = host or rest
  if host == "" or host:find("[^%w%.%-_:]") or host:sub(1, 1) == "-" then return end
  return user, host, port
end

local function ask_address(default)
  while true do
    local s = ui.input(_("Address (user@host)"), default, "plain")
    if not s or s == "" then return end
    local user, host, port = parse(s)
    if host then return user, host, port end
    ui.alert(_("Not an address"), s)
    default = s
  end
end

local function edit(chunks, c)
  local m = ui.Menu(c.name)
  local function build()
    m:clear()
    m:add("edit", _("Name"), c.name, function()
      local s = ui.input(_("Name"), c.name, "plain")
      s = s and s:gsub("[^%w%._%-]+", "-"):gsub("^%-+", "")
      if not s or s == "" or s == c.name then return end
      for _i, o in ipairs(chunks) do
        if o.name == s then return ui.alert(_("Already exists"), s) end
      end
      if not c.hostname then set(c, "hostname", c.name) end
      c.name, c.lines[1] = s, "Host " .. s
      save(chunks)
    end)
    m:add("home", _("Address"), address(c), function()
      local user, host, port = ask_address(address(c))
      if not host then return end
      set(c, "hostname", host)
      set(c, "user", user)
      set(c, "port", port)
      save(chunks)
    end)
  end
  m.on_show = build
  build()
  m:show()
end

local function add(chunks)
  local user, host, port = ask_address("")
  if not host then return end
  local name, n = host, 1
  local function used()
    for _i, c in ipairs(chunks) do
      if c.name == name then return true end
    end
  end
  while used() do
    n = n + 1
    name = host .. "-" .. n
  end
  local c = {name = name, lines = {"Host " .. name}}
  chunks[#chunks + 1] = c
  set(c, "hostname", host)
  set(c, "user", user)
  set(c, "port", port)
  save(chunks)
end

local function have_key() return fs.exists(KEY) end

local function make_key()
  if os.execute("ssh-keygen -q") then return true end
  ui.alert(_("Cannot save"), KEY)
end

local function key_menu()
  local m = ui.Menu(_("My key"))
  local function build()
    m:clear()
    if have_key() then
      m:add("eye", _("Show the public key"), function()
        local f = io.open(KEY .. ".pub")
        if f then
          ui.view_text(_("Public key"), f:read("a"))
          f:close()
        end
      end)
    else
      m:add("plus", _("Create a key"), function()
        if make_key() then build() end
      end)
    end
  end
  build()
  m:show()
end

local function connect(c) ui.open("terminal", "ssh " .. quote(c.name)) end

local function host_menu(chunks, c)
  local m = ui.Menu(c.name)
  m:add("right", _("Connect"), function()
    m:close()
    connect(c)
  end)
  m:add("edit", _("Edit"), function()
    m:close()
    edit(chunks, c)
  end)
  m:add("keyboard", _("Log in without a password"), function()
    if not ui.ask(_("Log in without a password"), _("Your key will be added to this host. It will ask for the password once.")) then return end
    if not have_key() and not make_key() then return end
    m:close()
    ui.open("terminal", "ssh-copy-id " .. quote(c.name))
  end)
  m:add("refresh", _("Forget the host key"), function()
    if not ui.ask(_("Forget the host key"), _("Do this only if the host was reinstalled."), false) then return end
    local h = (c.hostname or c.name):lower()
    if c.port and c.port ~= "22" then h = "[" .. h .. "]:" .. c.port end
    local ok = os.execute("ssh-keygen -R " .. quote(h) .. " > /dev/null 2>&1")
    ui.notify(ok and _("Forgotten") or _("Nothing to forget"))
  end)
  m:add("trash", _("Delete"), function()
    if not ui.ask(_("Delete the host?"), c.name, false) then return end
    for i, o in ipairs(chunks) do
      if o == c then table.remove(chunks, i) break end
    end
    save(chunks)
    return true
  end)
  m:show()
end

local m = ui.Menu("SSH")
local chunks, hosts
local function build()
  local sel = m:selected()
  chunks, hosts = load(), {}
  m:clear()
  for _i, c in ipairs(chunks) do
    if c.name then
      hosts[#hosts + 1] = c
      m:add("home", c.name, address(c) ~= c.name and address(c) or nil, function() connect(c) end)
    end
  end
  m:add("plus", _("Add a host"), function()
    add(chunks)
    build()
  end)
  m:add("keyboard", _("My key"), key_menu)
  if sel and sel <= m:count() then m:select(sel) end
end
m.on_menu = function(_m, i)
  if hosts[i] then host_menu(chunks, hosts[i]) end
end
m.on_show = build
build()
m:show()
