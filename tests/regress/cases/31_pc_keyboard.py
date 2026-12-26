"""Клавіатура для ПК: сполучення по Bluetooth, друк, клавіші, розкладка, USB; закрили — Bluetooth не видно."""
import re

BOARDS = ("knob", "lilka")


def run(t):
    log = lambda: (t.work / "sim.log").read_text("utf-8", "replace")
    state = lambda kb: t.lua(f"print({kb}.status().state)").strip()

    def sent(pattern, what):
        t.wait(lambda: re.search(pattern, log()), what)

    t.sh.sudo("lua -e 'ble.set_enabled(true)'")
    t.restart()
    t.lua("screensaver.wake(600)")
    t.open("Settings")
    t.open("Connections")
    t.open("Keyboard for PC")
    t.hasnt(" ".join(t.items()), "Type text", "без комп'ютера друкувати нікуди")

    t.open("Bluetooth")
    t.see("482915")  # код для ПК
    t.shot("code")
    t.wait(lambda: state("blekeyboard") == "ready", "сполучено", 12)
    t.see("Type text")
    t.shot("ready")
    t.open("Type text")
    t.enter("Hi")
    sent(r"\[blehid\] keys mods=02 0B(?s:.*)\[blehid\] keys mods=00 0C", "надруковано Hi")

    t.open("^Keys")
    t.open("Ctrl.C")
    sent(r"\[blehid\] keys mods=01 06", "Ctrl+C")
    t.open("^Win$")
    sent(r"\[blehid\] keys mods=08", "Win")
    t.back()
    t.open("^Media")
    t.open("Louder")
    sent(r"\[blehid\] media 00E9", "гучніше")
    t.back()

    t.open("PC layout")
    t.open("Any")
    t.see("Any")

    t.back()
    t.wait(lambda: state("blekeyboard") == "off", "закрили — вимкнено")
    t.open("Keyboard for PC")  # збережений комп'ютер — сам
    t.wait(lambda: state("blekeyboard") == "ready", "підключився сам", 12)
    t.find("Any")  # розкладка запам'яталась

    t.open("^USB")
    t.answer()
    t.wait(lambda: state("usbkeyboard") == "ready", "USB", 12)
    t.open("Type text")
    t.enter("a")
    sent(r"\[usbkbd\] keys", "кабель має перевагу")
    t.back()
    t.wait(lambda: state("blekeyboard") == "off", "Bluetooth знову вимкнено")
