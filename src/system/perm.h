#pragma once
// Дозволи Lua-застосунків (як на Android): мережа, файли, мікрофон... — лише коли дозволив користувач.
//
// Застосунок — будь-який Lua-файл поза /rom. Таск, що його виконує, несе мітку (os::appTag), її успадковує все, що він
// запустив (os.execute, фонові команди, http). Мітка 0 — система або сам користувач: без обмежень; uid 0 (схвалений
// ui.require_admin, sudo lua) — теж. Ключ застосунку: "pkg:NAME" (пакет) або шлях + sha256 (власний скрипт: змінили — питати знову).
//
// Дозволи: net, files, wifi, mic, ble, pins, shell і оголошені пакетами (gps: -- @provides gps "Координати GPS"); ієрархія через крапку (net покриває net.http); "*" — повна
// довіра (і до особистих файлів) — лише командою perm. Відповіді — /etc/permissions/<користувач>.conf (пише лише ядро):
//   [pkg:tracker]
//   net=allow
// Питання (діалог / термінал) — lua/permlua.cpp; тут — стан, сховище й правила для файлів.
#include <string>
#include <vector>

namespace perm {

enum class Answer { Ask, Allow, Deny };
const char* answerName(Answer a); // "ask" | "allow" | "deny"

struct Kind {
    std::string name;
    std::string title; // мовою системи
    std::string icon;
    std::string package; // "" — вбудований; інакше його оголосив цей пакет (@provides)
};
// Вбудовані + оголошені встановленими пакетами (сканується раз, до зміни пакетів чи мови)
std::vector<Kind> kinds();
bool kind(const std::string& name, Kind* out = nullptr); // net.http -> net; false — невідомий
bool valid(const std::string& name); // відомий або "*"
bool wellFormed(const std::string& name); // лише вигляд: a-z 0-9 _ .
void packagesChanged(); // пакет встановлено / видалено
// Чи може пакет оголосити дозвіл name: не вбудований і не чужий
bool canProvide(const std::string& package, const std::string& name, std::string* err);

// Оголошений сервісом: -- @provides gps "Координати GPS" icon=gps
struct Provide {
    std::string name, title, icon;
    bool config = false; // з цим дозволом видно й налаштування скрипта, що його оголосив
};

// Оголошений у маніфесті: -- @permission net "Завантажувати мапу"
struct Need {
    std::string name, reason;
};

// Що просять скрипти встановленого пакета (title, script — його назва й головний скрипт)
std::vector<Need> packageNeeds(const std::string& name, std::string* title = nullptr, std::string* script = nullptr);

// ---------------------------------------------------------------- застосунок, що працює

struct Start {
    std::string script;
    std::vector<std::string> userFiles; // шляхи, які набрав / вибрав сам користувач (nano FILE): доступні без files
    bool screen = false; // може питати на екрані
    int pid = 0;
};
int begin(const Start& s); // нова мітка для поточного таску (0 — без обмежень: /rom, root)
void end(int tag);
std::string title(int tag);
std::string id(int tag);
std::string script(int tag);
std::string reason(int tag, const std::string& name);
bool canAskOnScreen(int tag);

// Обмежений поточний таск? (мітка є й не root)
bool restricted();
// Стан дозволу застосунку: збережене -> відповідь до закриття -> Ask (пакет не оголосив — Deny)
Answer state(int tag, const std::string& name);
bool declared(int tag, const std::string& name); // свій скрипт — завжди так
void answer(int tag, const std::string& name, bool yes, bool remember);
bool firstNotice(int tag, const std::string& name); // true — ще не повідомляли (за цей запуск)

// Файли: правила для поточного таску (хук прав users)
bool mayAccess(const std::string& path, bool write);
bool wantsFiles(const std::string& path); // треба спитати files
void grant(int tag, const std::string& path, bool folder); // вибрано користувачем (ui.pick_file / pick_folder)
bool ownDir(const std::string& path); // своя appdata застосунку (сама тека чи всередині)
bool mkdirOwn(const std::string& path); // тека на шляху до своєї appdata: створити попри заборону; false — не така

// ---------------------------------------------------------------- перегляд і зміна (не для застосунків)

struct Item {
    std::string name, reason;
    Answer answer = Answer::Ask;
    bool declared = false;
};
struct App {
    std::string id, title, script;
    std::vector<Item> items;
    std::vector<int> pids; // працює зараз
};
// Застосунок із сервісом від service: відповіді спільні для пристрою (service.conf), бо фоном працює не людина.
// Зберігає їх лише той, хто має sudo; в інших діють до закриття. user нижче — людина, підміна всередині
std::string idOf(const std::string& script); // "" — без обмежень (/rom)
std::string displayId(const std::string& id); // "pkg:gps" -> "gps"
std::vector<App> list(const std::string& user); // пакети з дозволами й усе, що збережено
bool find(const std::string& user, const std::string& idOrScript, App& out);
// Змінити збережене; root — будь-чиє, решта — своє, спільне — із sudo. Застосунку — ні
bool set(const std::string& user, const std::string& id, const std::string& name, Answer a, std::string* err = nullptr);
bool forget(const std::string& user, const std::string& id, std::string* err = nullptr); // усе про застосунок
std::vector<std::string> providedBy(const std::string& package); // імена дозволів, що їх оголосив пакет
// Пакет видалено: його відповіді й усі відповіді на його дозволи (provided) — в усіх користувачів
void forgetPackage(const std::string& name, const std::vector<std::string>& provided = {});
void forgetUser(const std::string& user);

// Папки для розробки: скрипт звідти питає один раз, зміна файлу відповідей не скидає (права ті самі, питання — лише нове).
// Лише підпапки своєї домашньої; у сервісів (відповіді service.conf) не діє
bool canTrustDir(const std::string& user, const std::string& dir, std::string* err = nullptr);
bool trustDir(const std::string& user, const std::string& dir, bool on, std::string* err = nullptr);
std::vector<std::string> trustedDirs(const std::string& user);
bool trustsDir(const std::string& user, const std::string& dir); // саме ця папка в переліку

} // namespace perm
