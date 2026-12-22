#pragma once
// Жест «налаштування» — швидка панель /rom/apps/quick (Lua); усі налаштування — тека стола /rom/share/settings, з неї або зі столу.

// Відкрити (жест / кнопка «налаштування»): Lua-скрипт, корінь позначає себе
// ui::AppManager::markSettings — тоді повторний виклик лише закриває все над ним
void launchSettings();
