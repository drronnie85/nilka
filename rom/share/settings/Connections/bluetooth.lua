-- @type desklet
require "setting"
return {
  icon = "bluetooth", name = "Bluetooth", open = app("bluetooth"),
  visible = function() return btaudio.supported or btkeyboard.available end,
}
