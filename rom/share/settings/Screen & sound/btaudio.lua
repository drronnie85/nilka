-- @type desklet
require "setting"
-- Колонка чи навушники через BT-міст: стан; тап — сторінка пристроїв
return {
  icon = "bluetooth", name = _("BT audio"), open = app("bluetooth", "audio"),
  visible = function() return btaudio.supported end,
  value = function()
    if not btaudio.available then return "—" end
    local st = btaudio.status()
    return st.state == "idle" and _("off") or _(st.state_name)
  end,
}
