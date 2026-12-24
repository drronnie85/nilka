# Наскрізний номер збірки: кожен `pio run` збільшує лічильник у tools/build_number.txt (у git — щоб номери не
# повторювались) і пише src/system/build_info.h (не в git). Версія ОС = дата збірки + номер: 2026.12.11.3489.
# Заголовок включає лише src/system/version.cpp — перекомпілюється один файл.
# Той самий скрипт — і в extbridge: лічильник свій (extbridge/tools/build_number.txt), заголовок — custom_build_info.
import datetime
import os

Import("env")

# Лічильник росте лише при справжній збірці: індексатор IDE (pio project metadata / idedata), clean і т.п.
# теж виконують extra_scripts — тоді лише переконуємось, що заголовок є.
targets = set(COMMAND_LINE_TARGETS)  # noqa: F821 (SCons)
dump = env.IsIntegrationDump() if hasattr(env, "IsIntegrationDump") else False
building = not dump and not (targets & {"clean", "cleanall", "idedata", "__idedata", "envdump", "menuconfig", "size"})

root = env.subst("$PROJECT_DIR")
counter = os.path.join(root, "tools", "build_number.txt")
header = os.path.join(root, env.GetProjectOption("custom_build_info", "src/system/build_info.h"))

try:
    with open(counter, encoding="utf-8") as f:
        number = int(f.read().strip() or 0)
except (OSError, ValueError):
    number = 0
if building:
    number += 1
    with open(counter, "w", encoding="utf-8", newline="\n") as f:
        f.write("%d\n" % number)
elif os.path.exists(header):
    Return()  # noqa: F821 (SCons)

date = datetime.date.today().strftime("%Y.%m.%d")
with open(header, "w", encoding="utf-8", newline="\n") as f:
    f.write("// Згенеровано tools/build_number.py — не редагувати, не комітити\n")
    f.write("#pragma once\n")
    f.write("#define NILKA_BUILD_NUMBER %d\n" % number)
    f.write('#define NILKA_BUILD_DATE "%s"\n' % date)

if building:
    print("%s build %s.%d" % (env["PIOENV"], date, number))
