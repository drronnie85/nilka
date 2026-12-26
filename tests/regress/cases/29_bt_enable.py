"""BT-аудіо за вмиканням: вимкнене — без таска й моста, вмикається назад; модуль розширення без сполучення не працює."""


def run(t):
    sh = t.sh
    val = lambda e: t.lua(f"print({e})").strip()
    t.wait(lambda: val("btaudio.available") == "true", "міст відповів")
    t.has(sh.run("lua -e 'print(pcall(btaudio.set_enabled, false))'"), "need root")
    t.equal(val("btaudio.enabled"), "true")
    sh.sudo("lua -e 'btaudio.set_enabled(false)'")
    t.wait(lambda: val("btaudio.available") == "false", "міст закрито")
    t.equal(val("btaudio.status().state"), "idle")

    t.lua('ui.launch("/rom/apps/bluetooth/bluetooth.lua", "audio")')
    t.see("BT.(audio|аудіо)")
    t.gone("Scan|Шукати")
    t.restart()
    t.equal(val("btaudio.enabled"), "false", "зберігається")
    t.equal(val("btaudio.available"), "false")
    for _ in range(3):  # швидкі перемикання: таск закривається й відкривається
        sh2 = t.sh
        sh2.sudo("lua -e 'btaudio.set_enabled(true) btaudio.set_enabled(false) btaudio.set_enabled(true)'")
    t.wait(lambda: val("btaudio.available") == "true", "знову працює")
    t.sh.sudo("lua -e 'btaudio.scan()'")
    t.wait(lambda: val("#btaudio.devices() > 0") == "true", "пошук", 15)

    t.has(t.sh.sudo("ext"), "(?i)off|not paired|не спол")
