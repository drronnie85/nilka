# Сумісність з KeiraOS

[Зміст](README.md)

Більшість скриптів для Keira (Лілка) запускаються без змін: `lilka` = `nilka`;
`display.color565/fill_screen/draw_*/print/set_cursor/...`, `resources.load_image/rotate_image/delete/
read_file/write_file/load_audio`, `util.time/sleep/exit/free_ram`, `math.clamp/lerp/map/dist/rotate/...`,
`console.print`, `audio.play/stop/set_volume/...`. Абсолютні шляхи поза `/flash` і `/sd` відраховуються від
кореня SD (`/gps` → `/sd/gps`).
