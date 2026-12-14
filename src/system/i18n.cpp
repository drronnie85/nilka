#include "i18n.h"

#include <nilka.h>

#include <string.h>

#include "users.h"

namespace ui {

namespace {

Lang current = Lang::En;

struct Pair {
    const char* en;
    const char* uk;
};

// Англійський рядок (точно як у коді) -> український
const Pair UK[] = {
    // Загальне
    {"Back", "Назад"},
    {"on", "увімк"},
    {"off", "вимк"},
    {"none", "немає"},
    {"set", "задано"},
    {"Loading...", "Завантаження..."},
    {"Out of memory", "Бракує пам'яті"},
    {"Can't open", "Недоступно"},
    {"Connect", "Підключити"},
    {"Disconnect", "Відключити"},
    {"Connected", "Підключено"},
    {"Connecting", "Підключення"},
    {"Not connected", "Не підключено"},
    {"Scan", "Шукати"},
    {"Scanning...", "Пошук..."},
    {"Password", "Пароль"},
    {"Users", "Користувачі"},
    {"Groups", "Групи"},
    {"Remove user?", "Видалити користувача?"},
    {"Add user", "Додати"},
    {"User name", "Ім'я користувача"},
    {"Password changed", "Пароль змінено"},
    {"Password: ", "Пароль: "},
    {"Off", "Вимкнено"},
    {"Waiting for WiFi", "Чекаю WiFi"},
    {"Client ", "Клієнт "},
    {"Clients: ", "Клієнтів: "},
    // Лаунчер, About
    {"Files", "Файли"},
    {"Settings", "Налаштування"},
    {"About", "Про пристрій"},
    {"Program", "Програма"},
    {"Board", "Плата"},
    {"Version", "Версія"},
    {"Needs", "Треба"},
    {"Date", "Дата"},
    {"Not on this device", "Немає на пристрої"},
    {"Run anyway?", "Запустити все одно?"},
    {"%d cores", "Ядер: %d"},
    {" round", " кругл."},
    {"touch", "сенсор"},
    {"encoder", "енкодер"},
    {"keys", "кнопки"},
    {"unknown compiler", "невідомий компілятор"},
    // Налаштування
    {"Network", "Мережа"},
    {"Display", "Екран"},
    {"Status bar", "Статусбар"},
    {"Rotation", "Поворот"},
    {"Brightness", "Яскравість"},
    {"Starting", "Запуск"},
    {"Updating ", "Оновлення "},
    {"Disconnected", "Відключено"},
    {"Wrong password", "Неправильний пароль"},
    {"Log in", "Вхід"},
    {"No saved state", "Стану немає"},
    {"Clear data", "Стерти дані"},
    {"Can't delete", "Не вдалося видалити"},
    {"Clear app data?", "Стерти дані застосунку?"},
    {"No app data", "Даних немає"},
    {"Data cleared", "Дані стерто"},
    {"Icon", "Іконка"},
    {"Default", "Типова"},
    {"current", "поточна"},
    {"Switch user", "Увійти як…"},
    {"Root password", "Пароль root"},
    {"Permission denied", "Немає прав"},
    {"Details", "Деталі"},
    {"Description", "Опис"},
    {"Log out", "Вийти"},
    {"Auto login", "Автовхід"},
    {"Active", "Активний"},
    {"Network not found", "Мережу не знайдено"},
    {"Connection failed", "Не вдалося підключитися"},
    {"bad size", "неправильний розмір"},
    {"compressed BMP is not supported", "стиснений BMP не підтримується"},
    {"unsupported bits per pixel", "непідтримувана глибина кольору"},
    {"truncated BMP", "BMP обрізаний"},
    {"image too big", "зображення завелике"},
    {"out of memory", "бракує пам'яті"},
    {"bad PNG", "пошкоджений PNG"},
    {"PNG too big (max ~3 Mpx)", "PNG завеликий (до ~3 Мп)"},
    {"no data", "немає даних"},
    {"unknown image format", "невідомий формат зображення"},
    {"Sound", "Звук"},
    {"Language", "Мова"},
    {"Test sound", "Тест звуку"},
    {"Test buzzer", "Тест баззера"},
    {"Volume", "Гучність"},
    {"Vibration", "Вібрація"},
    // Статусбар
    {"Memory", "Пам'ять"},
    {"Clock", "Годинник"},
    {"Battery", "Батарея"},
    {"icon", "значок"},
    {"value", "число"},
    // Bluetooth
    {"No speaker", "Колонку не вибрано"},
    {"Playing", "Грає"},
    // Розширення (nilka::ext)
    {"Extension", "Розширення"},
    {"Pins", "Піни"},
    {"Module", "Модуль"},
    {"State", "Стан"},
    {"Searching...", "Пошук..."},
    {"pins", "пінів"},
    {"Cancel", "Скасувати"},
    {"Pair", "Сполучити"},
    {"Pair new", "Новий модуль"},
    {"Forget module?", "Забути модуль?"},
    // WiFi
    {"Connecting to\n%s", "Підключення до\n%s"},
    {"Connected\n", "Підключено\n"},
    {"Timeout", "Час вичерпано"},
    {"A / B - back", "A / B — назад"},
    {"Tap - back", "Тап — назад"},
    {"Forget", "Забути"},
    {"Channel %u", "Канал %u"},
    // Файли
    {"Folder", "Папка"},
    {"Run", "Запустити"},
    {"Rename", "Нове ім'я"},
    {"View", "Переглянути"},
    {"File", "Файл"},
    {"choose", "обрати"},
    {"Image", "Картинка"},
    {"Script", "Скрипт"},
    {"Add", "Додати"},
    {"Can't write", "Не вдалося записати"},
    {"Factory reset", "Скидання"},
    {"Fill", "Тло"},
    {"Select", "Обрати"},
    {"No /home", "Немає /home"},
    {"Hold BOOT", "Тримай BOOT"},
    {"No BT bridge", "Немає моста"},
    {"From file", "З файлу"},
    {"All installed", "Усе є"},
    {"Reset all", "Скинути все"},
    {"Missing", "Немає"},
    {"MHz", "МГц"},
    {"Log", "Журнал"},
    {"Name", "Ім'я"},
    {"Sync", "Оновити час"},
    {"unknown", "невідомо"},
    {"Zone", "Пояс"},
    {"Devices", "Пристрої"},
    {"Servers", "Сервери"},
    {"Apps", "Застосунки"},
    {"Storage", "Сховище"},
    {"Kyiv", "Київ"},
    {"Warsaw", "Варшава"},
    {"London", "Лондон"},
    {"Istanbul", "Стамбул"},
    {"Dubai", "Дубай"},
    {"Tokyo", "Токіо"},
    {"New York", "Нью-Йорк"},
    {"Chicago", "Чикаго"},
    {"Seattle", "Сіетл"},
    {"Time zone", "Часовий пояс"},
    {"Date & time", "Дата й час"},
    {"Time", "Час"},
    {"No network", "Немає мережі"},
    {"Syncing…", "Синхронізація…"},
    {"Time synced (%+.1f s)", "Час синхронізовано (%+.1f с)"},
    {"Sync failed", "Не вдалося синхронізувати"},
    {"Device name", "Ім'я пристрою"},
    {"System", "Система"},
    {"Crash report", "Звіт про збій"},
    {"Keep WiFi", "Зберегти WiFi"},
    {"Reset settings and reboot?", "Скинути й перезавантажити?"},
    {"Apps, users and all files in /home will be removed", "Буде видалено застосунки, користувачів і всі файли в /home"},
    {"Only on /sd or /flash", "Лише на /sd чи /flash"},
    {"Wallpaper", "Шпалери"},
    {"Type", "Тип"},
    {"color", "колір"},
    {"image", "картинка"},
    {"script", "скрипт"},
    {"Color", "Колір"},
    {"Placement", "Режим"},
    {"center", "центр"},
    {"tile", "плитка"},
    {"stretch", "розтягнути"},
    {"fit", "вписати"},
    {"fill", "заповнити"},
    {"Not a MJPEG video", "Це не відео MJPEG"},
    {"Services", "Сервіси"},
    {"Service added", "Сервіс додано"},
    {"Remove service?", "Прибрати сервіс?"},
    {"Stop", "Зупинити"},
    {"Start", "Запустити"},
    {"Restart now", "Перезапуск"},
    {"Restart", "Рестарт"},
    {"Boot", "Автозапуск"},
    {"no", "ні"},
    {"on-failure", "при збої"},
    {"always", "завжди"},
    {"Enabled", "Увімкнено"},
    {"Remove", "Прибрати"},
    {"running", "працює"},
    {"stopping", "зупиняється"},
    {"restarting", "рестарт"},
    {"finished", "вийшов"},
    {"failed", "помилка"},
    {"error", "помилка"},
    {"stopped", "зупинено"},
    {"Delete", "Видалити"},
    {"Delete folder?", "Видалити папку?"},
    {"Delete file?", "Видалити файл?"},
    {"Forget network?", "Забути мережу?"},
    {"Forget speaker?", "Забути колонку?"},
    {"Yes", "Так"},
    {"No", "Ні"},
    {"SD card", "SD-картка"},
    {"Home folder", "Домашня папка"},
    {"USB drive", "USB-флешка"},
    {"Total", "Усього"},
    {"Used", "Зайнято"},
    {"Free", "Вільно"},
    {"No info", "Немає даних"},
    {"Not mounted", "Недоступно"},
    {"New folder", "Нова папка"},
    {"Can't read file", "Не вдалося прочитати файл"},
    // MadPlayer
    {"Finished", "Кінець"},
    {"Can't play", "Не вдалося відтворити"},
    {"No audio output", "Немає аудіовиходу"},
    // USB-флешка
    {"Starting...", "Запуск..."},
    {"Connect to PC", "Підключіть до ПК"},
    {"SD card will appear as a USB drive.\nBack - finish (restart)", "SD-картка з'явиться як USB-диск.\nНазад — завершити (перезапуск)"},
    {"Working...", "Обмін даними..."},
    {"Eject the drive on the PC,\nthen press Back (restart)", "Витягніть диск на ПК,\nпотім Назад (перезапуск)"},
    {"Ejected", "Витягнуто"},
    {"Restarting...", "Перезапуск..."},
    {"No SD card", "Немає SD-картки"},
    {"Insert a card and try again", "Вставте картку й спробуйте ще"},
    {"PC is using the drive - wait", "ПК працює з диском — зачекайте"},
    {"Desktop", "Робочий стіл"},
    {"To desktop", "На стіл"},
    {"Added to desktop", "Додано на робочий стіл"},
    {"Not found", "Не знайдено"},
    {"Remove from desktop?", "Прибрати з робочого столу?"},
    {"Power", "Сила"},
    {"default", "типово"},
    {"Format", "Форматувати"},
    {"Format SD card?", "Форматувати SD-картку?"},
    {"All files will be erased", "Усі файли буде стерто"},
    {"Formatting…", "Форматування…"},
    {"SD card formatted", "SD-картку відформатовано"},
    {"Format failed", "Не вдалося відформатувати"},
    {"Reset to defaults", "Скинути до типових"},
    {"Reset to defaults?", "Скинути до типових?"},
    {"No settings", "Порожньо"},
    {"Author", "Автор"},
    {"Tap - OK", "Тап — OK"},
    {"A - OK", "A — OK"},
    {"Previous run crashed", "Попередній запуск упав"},
    {"Reset state", "Скинути стан"},
    {"Reset state?", "Скинути стан?"},
    {"Progress and records will be deleted", "Прогрес і рекорди буде видалено"},
    {"State reset", "Стан скинуто"},
    {"Packages", "Пакети"},
    {"Open", "Відкрити"},
    {"Package", "Пакет"},
    {"Install package?", "Встановити пакет?"},
    {"Upgrade package?", "Оновити пакет?"},
    {"Reinstall package?", "Перевстановити пакет?"},
    {"Install older version?", "Встановити старішу версію?"},
    {"Installed", "Встановлено"},
    {"Installing…", "Встановлення…"},
    {"Removing…", "Видалення…"},
    {"Package installed", "Пакет встановлено"},
    {"Upgrade all", "Оновити все"},
    {"Available", "Доступні"},
    {"Loading…", "Завантаження…"},
    {"Update lists", "Оновити"},
    {"Updating…", "Оновлення…"},
    {"Lists updated", "Списки оновлено"},
    {"Upgrading…", "Оновлення…"},
    {"Packages upgraded", "Пакети оновлено"},
    {"Package upgraded", "Пакет оновлено"},
    {"Upgrade to", "Оновити до"},
    {"Depends", "Залежить від"},
    {"Needed by", "Потрібен для"},
    {"Failed", "Не вдалося"},
    {"Package removed", "Пакет видалено"},
    {"Remove package?", "Видалити пакет?"},
    {"Delete app data too?", "Видалити також дані?"},
    {"Settings, state and saved files of the app", "Налаштування, стан і збережені файли застосунку"},
    {"No packages", "Немає пакетів"},
    {"Not a package", "Це не пакет"},
    {"Busy", "Зайнято"},
};

} // namespace

void loadLanguage() {
    current = users::prefInt("ui", "lang", 0) == 1 ? Lang::Uk : Lang::En;
}

Lang language() {
    return current;
}

void setLanguage(Lang l) {
    current = l;
    users::putPrefInt("ui", "lang", l == Lang::Uk ? 1 : 0);
}

const char* languageShort(Lang l) {
    return l == Lang::Uk ? "ua" : "eng";
}

const char* languageName(Lang l) {
    return l == Lang::Uk ? "Українська" : "English";
}

const char* tr(const char* en) {
    if (!en || current == Lang::En)
        return en;
    for (const Pair& p : UK)
        if (strcmp(p.en, en) == 0)
            return p.uk;
    return en;
}

std::string trPair(const char* name, const char* value) {
    return std::string(tr(name)) + "\t" + tr(value);
}

} // namespace ui
