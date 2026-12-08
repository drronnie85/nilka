# LVGL 9 містить ARM-асемблер (draw/sw/blend/neon, helium) у .S файлах.
# На ESP32 (Xtensa) вони не потрібні, а асемблер падає на C-заголовках (typedef),
# які тягнуться через ланцюжок include. Тож просто не компілюємо .S з LVGL.
Import("env")


def skip_lvgl_asm(node):
    path = node.get_abspath().replace("\\", "/")
    if "/lvgl/" in path and path.endswith(".S"):
        return None
    return node


env.AddBuildMiddleware(skip_lvgl_asm, "*.S")
