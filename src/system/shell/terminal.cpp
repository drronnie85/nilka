#include "terminal.h"

#include "system/perm.h"
#include "system/pkg/pkg.h"
#include "system/procs.h"
#include "system/svc.h"
#include "system/users.h"

#include <stdio.h>
#include <string.h>

#include <ctype.h>
#include <nilka.h>

#include <algorithm>
#include <mutex>
#include <vector>

#include "commands.h"

namespace shell {

namespace {
constexpr size_t MAX_LINE = 1024;
constexpr size_t HISTORY = NILKA_LITE ? 16 : 64; // у пам'яті (↑↓)
// Без PSRAM довгі команди з файлу не беремо: 64 рядки по кілобайту на старті консолі забирали всю пам'ять (перезапуск)
constexpr size_t HISTORY_LINE = NILKA_LITE ? 200 : size_t(-1);
constexpr size_t HISTFILE_KEEP = 300; // у файлі після обрізання
constexpr size_t HISTFILE_MAX = 600; // довший — обрізати при вході
constexpr int MAX_LOGIN_TRIES = 3;

// Доповнення аргументів (Tab): файл правил на команду — /rom/share/complete/CMD, пакети — /usr/share/complete/CMD,
// свої — ~/.config/complete/CMD (перший знайдений з кінця списку). Рядок: "КОНТЕКСТ: СЛОВА", КОНТЕКСТ — попередні
// аргументи (* — будь-яке слово, ... у кінці — ще скільки завгодно; порожній — перший аргумент), СЛОВА — варіанти і джерела @commands @services @packages
// @avail @users @files @dirs. Нема правила для контексту — шляхи, як раніше.
const char* const COMPLETE_DIRS[] = {"~/.config/complete", "/usr/share/complete", "/rom/share/complete"};

std::vector<std::string> splitWords(const std::string& s) {
    std::vector<std::string> w;
    std::string cur;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            cur += s[++i];
        } else if (s[i] == ' ' || s[i] == '\t') {
            if (!cur.empty())
                w.push_back(cur);
            cur.clear();
        } else {
            cur += s[i];
        }
    }
    if (!cur.empty())
        w.push_back(cur);
    return w;
}

// Слова правила для аргументів args (без імені команди); false — правила немає
bool completionRule(Shell& sh, const std::string& cmd, const std::vector<std::string>& args, std::vector<std::string>& out) {
    if (cmd.find('/') != std::string::npos || cmd.empty())
        return false;
    std::string text;
    for (const char* d : COMPLETE_DIRS) {
        std::string dir = d;
        if (dir[0] == '~')
            dir = sh.getenv("HOME") + dir.substr(1);
        if (FILE* f = nilka::fs::open(dir + "/" + cmd, "rb")) {
            char buf[512];
            size_t n;
            while ((n = fread(buf, 1, sizeof buf, f)) > 0 && text.size() < 8192)
                text.append(buf, n);
            fclose(f);
            break;
        }
    }
    if (text.empty())
        return false;
    bool found = false;
    int best = -1;
    size_t from = 0;
    while (from < text.size()) {
        size_t e = text.find('\n', from);
        if (e == std::string::npos)
            e = text.size();
        std::string l = text.substr(from, e - from);
        from = e + 1;
        if (!l.empty() && l.back() == '\r')
            l.pop_back();
        const size_t colon = l.find(':');
        if (l.empty() || l[0] == '#' || colon == std::string::npos)
            continue;
        std::vector<std::string> ctx = splitWords(l.substr(0, colon));
        const bool rest = !ctx.empty() && ctx.back() == "..."; // далі — будь-скільки слів
        if (rest)
            ctx.pop_back();
        if (rest ? args.size() < ctx.size() : ctx.size() != args.size())
            continue;
        bool match = true;
        int score = 0; // збіглося буквально (точніші правила перекривають * і ...)
        for (size_t i = 0; i < ctx.size() && match; i++) {
            match = ctx[i] == "*" || ctx[i] == args[i];
            score += ctx[i] != "*";
        }
        score = score * 2 + !rest;
        if (!match || score < best)
            continue;
        if (score > best)
            out.clear();
        best = score;
        found = true;
        for (const std::string& w : splitWords(l.substr(colon + 1)))
            out.push_back(w);
    }
    return found;
}

// Джерело @NAME -> слова
void completionSource(Shell& sh, const std::string& src, std::vector<std::string>& out) {
    if (src == "@commands") {
        size_t n = 0;
        const Command* cmds = commands(n);
        for (size_t i = 0; i < n; i++)
            out.push_back(cmds[i].name);
        const std::string path = sh.getenv("PATH");
        size_t from = 0;
        while (from <= path.size()) {
            size_t c = path.find(':', from);
            if (c == std::string::npos)
                c = path.size();
            const std::string dir = path.substr(from, c - from);
            from = c + 1;
            std::vector<nilka::fs::Entry> es;
            if (dir.empty() || !nilka::fs::list(sh.resolve(dir), es))
                continue;
            for (const auto& e : es) {
                if (e.dir)
                    continue;
                std::string nm = e.name;
                for (const char* ext : {".sh", ".lua"}) {
                    const size_t k = strlen(ext);
                    if (nm.size() > k && nm.compare(nm.size() - k, k, ext) == 0)
                        nm.resize(nm.size() - k);
                }
                out.push_back(nm);
            }
        }
    } else if (src == "@services") {
        for (const ::svc::Info& i : ::svc::list())
            out.push_back(i.name);
    } else if (src == "@packages") {
        for (const ::pkg::Info& i : ::pkg::installed())
            out.push_back(i.name);
    } else if (src == "@permissions") {
        for (const ::perm::Kind& k : ::perm::kinds())
            out.push_back(k.name);
    } else if (src == "@avail") { // кеш індексів pkg.lua: name = "X" у списку packages
        std::vector<nilka::fs::Entry> es;
        nilka::fs::list("/var/lib/pkg/lists", es);
        for (const auto& e : es) {
            FILE* f = nilka::fs::open(std::string("/var/lib/pkg/lists/") + e.name, "rb");
            if (!f)
                continue;
            char l[256];
            bool inPackages = false;
            while (fgets(l, sizeof l, f)) {
                if (strstr(l, "packages"))
                    inPackages = true;
                const char* p = strstr(l, "name = \"");
                if (!inPackages || !p)
                    continue;
                p += 8;
                const char* q = strchr(p, '"');
                if (q)
                    out.emplace_back(p, q);
            }
            fclose(f);
        }
    } else if (src == "@users") {
        for (const ::users::User& u : ::users::list())
            if (!::users::isSystem(u.name))
                out.push_back(u.name);
    }
}
} // namespace

namespace {
thread_local bool inJob = false; // таск "cmd"
}

// Вивід сеансу, спільний із задачами: задача може пережити сеанс — тоді пише в нікуди
class Terminal::TermOut : public Output {
public:
    explicit TermOut(Output& o) : target(&o), slow(o.throttle()) {
    }
    void write(const char* s, size_t n) override {
        {
            std::lock_guard<std::recursive_mutex> l(m);
            if (target)
                target->write(s, n);
        }
        if (slow && inJob) // таск сеансу чекати не може: саме він віддає вивід клієнтові
            slow();
    }
    void detach() {
        std::lock_guard<std::recursive_mutex> l(m);
        target = nullptr;
    }

private:
    std::recursive_mutex m;
    Output* target;
    std::function<void()> slow;
};

// Ввід задачі: байти від термінала, поки вона на передньому плані
struct JobInput {
    std::mutex m;
    std::string buf;
    std::atomic<bool> gone{false};
};

struct Terminal::Job {
    int id = 0;
    int pid = 0;
    std::string line;
    std::shared_ptr<Shell> sh;
    std::shared_ptr<Output> out; // вивід Shell (TermOut): задача може пережити сеанс — тримати, поки працює
    std::shared_ptr<JobInput> io;
    std::atomic<bool> done{false};
    std::atomic<bool> foreground{false}; // зараз на передньому плані (jobs його не показує)
    bool ok = true;
    int status = 0;
    bool stopped() const {
        return (sh->sig->load() & Shell::SIG_STOP) != 0;
    }
};

// Задачі сеансу: їх читає й команда jobs (з таску задачі), тому окремо від Terminal і під м'ютексом
struct Terminal::Table {
    std::mutex m;
    std::vector<std::shared_ptr<Job>> jobs;
    std::shared_ptr<Job> find(int id) { // 0 — остання
        for (auto it = jobs.rbegin(); it != jobs.rend(); ++it)
            if (!(*it)->done && (*it)->id && (id == 0 || (*it)->id == id))
                return *it;
        return nullptr;
    }
    int freeId() const { // найменший вільний номер, як у bash
        for (int id = 1;; id++) {
            bool used = false;
            for (const auto& j : jobs)
                used = used || j->id == id;
            if (!used)
                return id;
        }
    }
};

namespace {

// Реєстр сеансів для who / wall
struct Registered {
    Terminal::Session info;
    std::weak_ptr<Terminal::TermOut> out;
    std::atomic<bool>* redraw;
    const Terminal* term;
};
std::mutex regMutex;
std::vector<Registered> registry;

const char* stateName(const Terminal::Job& j) {
    return j.done ? "Done" : j.stopped() ? "Stopped" : "Running";
}

void jobTask(void* p) {
    auto* holder = static_cast<std::shared_ptr<Terminal::Job>*>(p);
    std::shared_ptr<Terminal::Job> j = *holder;
    delete holder;
    inJob = true;
    struct Leave { // таск може бути спільним (os::spareStack)
        ~Leave() { inJob = false; }
    } leave;
    nilka::os::setUid(j->sh->uid); // команда — від імені користувача оболонки
    if (!nilka::os::survive("cmd", [&] { j->ok = j->sh->exec(j->line); }))
        j->sh->status = 126;
    j->status = j->sh->status;
    procs::remove(j->pid);
    j->sh->sig->fetch_and(~Shell::SIG_STOP);
    j->done = true;
}

} // namespace

Terminal::Terminal(Output& o, std::string autoLogin, std::string name)
    : tout(std::make_shared<TermOut>(o)), out(*tout), sh(std::make_shared<Shell>(*tout)), table(std::make_shared<Table>()),
      autoLogin(std::move(autoLogin)), name(std::move(name)) {
}

Terminal::~Terminal() {
    {
        std::lock_guard<std::mutex> l(regMutex);
        registry.erase(std::remove_if(registry.begin(), registry.end(), [this](const Registered& r) { return r.term == this; }),
                       registry.end());
    }
    tout->detach();
    { // як SIGHUP: задачі сеансу перервати (вони звільнять себе самі)
        std::lock_guard<std::mutex> l(table->m);
        for (auto& j : table->jobs) {
            j->io->gone = true;
            j->sh->sig->fetch_or(Shell::SIG_INT);
        }
    }
    if (pid)
        procs::remove(pid);
}

std::shared_ptr<Shell> Terminal::cloneShell() {
    auto n = std::make_shared<Shell>(*tout);
    n->cwd = sh->cwd;
    n->env = sh->env;
    n->functions = sh->functions;
    n->status = sh->status;
    n->listJobs = sh->listJobs;
    n->uid = sh->uid;
    n->suStack = sh->suStack;
    n->sudoUntil = sh->sudoUntil;
    return n;
}

void Terminal::start() {
    since = nilka::os::millis();
    // Команда jobs: задачі цього сеансу
    sh->listJobs = [t = table](Shell& s) {
        std::lock_guard<std::mutex> l(t->m);
        std::vector<const Job*> shown;
        for (const auto& j : t->jobs)
            if (j->id && !j->foreground)
                shown.push_back(j.get());
        for (size_t i = 0; i < shown.size(); i++)
            s.o().printf("[%d]%c  %-8s %s\n", shown[i]->id, i + 1 == shown.size() ? '+' : ' ', stateName(*shown[i]),
                         shown[i]->line.c_str());
    };
    // Сеанс — процес "sh" (ps, kill PID — закрити); команди — його дочірні процеси
    pid = procs::add("sh", "-sh (" + name + ")", [s = sessSig] { s->fetch_or(2); });
    sh->banner();
    if (autoLogin.empty())
        login = Login::User;
    else
        loggedIn(autoLogin);
    promptNow();
}

void Terminal::loggedIn(const std::string& user) {
    users::User u;
    if (!users::find(user, u)) {
        u.name = "root";
        u.uid = users::ROOT_UID;
        u.home = "/";
    }
    { // домашня папка (root — /home/root) з'являється з першим входом
        users::AsRoot r;
        nilka::fs::Entry e;
        if (!nilka::fs::stat(u.home, e))
            nilka::fs::mkdir(u.home);
    }
    sh->become(u.uid);
    applySize();
    nilka::fs::Entry e;
    if (nilka::fs::stat(u.home, e) && e.dir)
        sh->cwd = u.home;
    procs::setOwner(pid, u.uid);
    procs::rename(pid, "-sh (" + name + ", " + u.name + ")");
    sh->profile();
    loadHistory();
    registerSession();
}

void Terminal::promptNow() {
    if (login == Login::User)
        out.print("login: ");
    else if (login == Login::Password)
        out.print("Password: ");
    else
        out.print(sh->prompt().c_str());
}

void Terminal::applySize() {
    if (cols <= 0 || rows <= 0 || fg)
        return;
    sh->env["COLUMNS"] = std::to_string(cols);
    sh->env["LINES"] = std::to_string(rows);
}

void Terminal::resize(int c, int r, bool force) {
    if (c <= 0 || r <= 0 || (c == cols && r == rows && !(force && fg)))
        return;
    cols = c;
    rows = r;
    if (fg) {
        char b[32];
        snprintf(b, sizeof(b), "\x1b[8;%d;%dt", r, c);
        std::lock_guard<std::mutex> l(fg->io->m);
        if (fg->io->buf.size() < 4096)
            fg->io->buf += b;
        return; // env — після команди (poll)
    }
    applySize();
}

void Terminal::key(uint8_t c) {
    if (!alive_)
        return;
    if (fg) { // команда на передньому плані: усе — їй, крім ^Z
        const bool raw = fg->sh->rawKeys; // screen: ^Z і ^C — для сеансу всередині
        if (c == 0x1a && !raw) {
            stopForeground();
            return;
        }
        if (c == 0x03 && !raw)
            out.print("^C\n");
        std::lock_guard<std::mutex> l(fg->io->m);
        if (fg->io->buf.size() < 4096)
            fg->io->buf += char(c);
        return;
    }
    if (searching && esc == Esc::None) {
        if (c == 0x1b || (c < 0x20 && c != 0x12 && c != 0x7f && c != 0x08 && c != 0x03 && c != 0x07 && c != '\r' &&
                          c != '\n')) {
            searchEnd(true); // інша клавіша — взяти знайдене й обробити її як звичайно
        } else {
            searchKey(c);
            return;
        }
    }
    // ESC-послідовності: ESC [ (CSI, з числовим параметром для "~") і ESC O (SS3 — режим «application cursor»)
    if (esc == Esc::Esc) {
        esc = c == '[' ? Esc::Csi : c == 'O' ? Esc::Ss3 : Esc::None;
        escParam = 0;
        return;
    }
    if (esc == Esc::Csi || esc == Esc::Ss3) {
        if (c >= '0' && c <= '9') {
            escParam = escParam * 10 + (c - '0');
            return;
        }
        if (c >= 0x40 && c <= 0x7e) {
            esc = Esc::None;
            if (login == Login::None)
                escape(char(c), escParam);
        }
        return; // ';' та інше всередині — ковтаємо
    }
    if (c == 0x1b) {
        esc = Esc::Esc;
        return;
    }
    // Продовження символу UTF-8
    if (utf8Need) {
        if ((c & 0xC0) == 0x80) {
            utf8 += char(c);
            if (--utf8Need == 0) {
                insert(utf8);
                utf8.clear();
            }
            return;
        }
        utf8.clear(); // битий — відкинути
        utf8Need = 0;
    }

    const bool afterCr = lastCr;
    lastCr = c == '\r';
    if (c == '\r' || (c == '\n' && !afterCr)) {
        submit();
        return;
    }
    if (c == '\n' || c == 0)
        return; // \r\n або \r\0
    if (login != Login::None) { // вхід: ім'я з відлунням, пароль без; без редагування
        const bool echo = login == Login::User;
        if (c == 0x7f || c == 0x08) {
            if (!line.empty()) {
                line.pop_back();
                if (echo)
                    out.print("\b \b");
            }
        } else if (c == 0x03) {
            login = Login::User;
            line.clear();
            out.print("^C\n");
            promptNow();
        } else if (c == 0x04 && line.empty()) {
            out.print("\n");
            alive_ = false;
        } else if (c >= 0x20 && line.size() < 128) {
            line += char(c);
            if (echo)
                out.write(reinterpret_cast<const char*>(&c), 1);
        }
        return;
    }
    switch (c) {
        case 0x7f:
        case 0x08: // Backspace
            if (cur > 0)
                eraseRange(prevChar(cur), cur);
            return;
        case 0x01: // ^A
            moveTo(0);
            return;
        case 0x05: // ^E
            moveTo(line.size());
            return;
        case 0x02: // ^B
            moveTo(prevChar(cur));
            return;
        case 0x06: // ^F
            moveTo(nextChar(cur));
            return;
        case 0x15: // ^U
            eraseRange(0, cur);
            return;
        case 0x0b: // ^K
            eraseRange(cur, line.size());
            return;
        case 0x17: { // ^W — слово ліворуч (з пробілами перед ним)
            size_t p = cur;
            while (p > 0 && line[p - 1] == ' ')
                p--;
            while (p > 0 && line[p - 1] != ' ')
                p--;
            eraseRange(p, cur);
            return;
        }
        case 0x0c: // ^L
            out.print("\x1b[2J\x1b[H");
            redraw();
            return;
        case 0x12: // ^R — пошук в історії
            searching = true;
            searchQuery.clear();
            searchHit = -1;
            searchShow();
            return;
        case 0x09: // Tab
            complete();
            return;
        case 0x03: // ^C
            sh->cancelPending();
            line.clear();
            cur = 0;
            histPos = -1;
            out.print("^C\n");
            promptNow();
            return;
        case 0x04:
            if (!line.empty()) { // як Del
                if (cur < line.size())
                    eraseRange(cur, nextChar(cur));
                return;
            }
            out.print("\n");
            if (sh->mode) { // ^D у REPL — вийти з нього
                sh->mode = nullptr;
                promptNow();
            } else {
                alive_ = false;
            }
            return;
        default:
            break;
    }
    if (c < 0x20)
        return;
    if (c >= 0x80) { // початок UTF-8
        utf8Need = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
        if (utf8Need)
            utf8 = char(c);
        return;
    }
    insert(std::string(1, char(c)));
}

void Terminal::escape(char final, int param) {
    switch (final) {
        case 'A':
            historyStep(-1);
            break;
        case 'B':
            historyStep(1);
            break;
        case 'C':
            moveTo(nextChar(cur));
            break;
        case 'D':
            moveTo(prevChar(cur));
            break;
        case 'H':
            moveTo(0);
            break;
        case 'F':
            moveTo(line.size());
            break;
        case '~':
            if (param == 1 || param == 7)
                moveTo(0);
            else if (param == 4 || param == 8)
                moveTo(line.size());
            else if (param == 3 && cur < line.size())
                eraseRange(cur, nextChar(cur));
            break;
        default:
            break;
    }
}

size_t Terminal::prevChar(size_t pos) const {
    if (pos == 0)
        return 0;
    pos--;
    while (pos > 0 && (uint8_t(line[pos]) & 0xC0) == 0x80)
        pos--;
    return pos;
}

size_t Terminal::nextChar(size_t pos) const {
    if (pos >= line.size())
        return line.size();
    pos++;
    while (pos < line.size() && (uint8_t(line[pos]) & 0xC0) == 0x80)
        pos++;
    return pos;
}

// Символів (колонок) у шматку UTF-8
static size_t columns(const std::string& s, size_t from = 0, size_t to = std::string::npos) {
    size_t n = 0;
    to = std::min(to, s.size());
    for (size_t i = from; i < to; i++)
        if ((uint8_t(s[i]) & 0xC0) != 0x80)
            n++;
    return n;
}

static void back(Output& out, size_t n) {
    static const char bs[] = "\b\b\b\b\b\b\b\b\b\b\b\b\b\b\b\b";
    while (n) {
        const size_t k = std::min(n, sizeof(bs) - 1);
        out.write(bs, k);
        n -= k;
    }
}

void Terminal::insert(const std::string& s) {
    if (line.size() + s.size() > MAX_LINE)
        return;
    line.insert(cur, s);
    out.write(line.data() + cur, line.size() - cur); // вставлене і хвіст
    cur += s.size();
    back(out, columns(line, cur));
}

void Terminal::eraseRange(size_t from, size_t to) {
    if (from >= to)
        return;
    moveTo(from);
    const size_t gone = columns(line, from, to);
    line.erase(from, to - from);
    out.write(line.data() + cur, line.size() - cur);
    out.print(std::string(gone, ' '));
    back(out, columns(line, cur) + gone);
}

void Terminal::moveTo(size_t pos) {
    if (pos < cur)
        back(out, columns(line, pos, cur));
    else if (pos > cur)
        out.write(line.data() + cur, pos - cur);
    cur = pos;
}

void Terminal::replaceLine(const std::string& s) {
    moveTo(0);
    const size_t old = columns(line);
    line = s;
    out.print(line);
    const size_t now = columns(line);
    if (old > now) {
        out.print(std::string(old - now, ' '));
        back(out, old - now);
    }
    cur = line.size();
}

void Terminal::redraw() {
    promptNow();
    out.print(line);
    back(out, columns(line, cur));
}

namespace {

bool startsNoCase(const std::string& s, const std::string& prefix) {
    if (s.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); i++)
        if (tolower(uint8_t(s[i])) != tolower(uint8_t(prefix[i])))
            return false;
    return true;
}

std::string escapeSpaces(const std::string& s) {
    std::string r;
    for (char ch : s) {
        if (ch == ' ' || ch == '"' || ch == '\'' || ch == '\\')
            r += '\\';
        r += ch;
    }
    return r;
}

} // namespace

void Terminal::complete() {
    if (sh->mode)
        return; // REPL Lua — без доповнення
    // Слово під курсором: від пробілу (не екранованого) до курсора
    size_t ws = cur;
    while (ws > 0 && !(line[ws - 1] == ' ' && (ws < 2 || line[ws - 2] != '\\')))
        ws--;
    std::string word;
    for (size_t i = ws; i < cur; i++) {
        if (line[i] == '\\' && i + 1 < cur)
            i++;
        word += line[i];
    }
    // Попередні слова поточної команди (після останнього ; | &)
    size_t segStart = 0;
    for (size_t i = 0; i < ws; i++)
        if ((line[i] == ';' || line[i] == '|' || line[i] == '&') && (i == 0 || line[i - 1] != '\\'))
            segStart = i + 1;
    std::vector<std::string> prev = splitWords(line.substr(segStart, ws - segStart));
    // Обгортки: sudo/nohup/time/... CMD — доповнюємо CMD як команду
    static const char* const WRAPPERS[] = {"sudo", "nohup", "time", "watch", "command", "exec", "xargs", "env"};
    for (bool again = true; again && !prev.empty();) {
        again = false;
        for (const char* w : WRAPPERS)
            if (prev[0] == w) {
                prev.erase(prev.begin());
                while (!prev.empty() && prev[0][0] == '-') // sudo -u X — грубо: пропускаємо прапорці
                    prev.erase(prev.begin());
                again = true;
                break;
            }
    }
    const bool first = prev.empty();

    struct Cand {
        std::string name;
        bool dir;
    };
    std::vector<Cand> cands;
    std::string prefix = word; // що замінюється (частина після останнього /)
    auto addWord = [&](const std::string& nm) {
        if (!startsNoCase(nm, word))
            return;
        for (const Cand& x : cands)
            if (x.name == nm)
                return;
        cands.push_back({nm, false});
    };
    auto addPaths = [&](bool dirsOnly) {
        const size_t slash = word.rfind('/');
        const std::string dirPart = slash == std::string::npos ? std::string() : word.substr(0, slash + 1);
        prefix = slash == std::string::npos ? word : word.substr(slash + 1);
        std::string expanded = dirPart; // ~/ і ~user/ — як розгорне оболонка (у рядку лишається як є)
        if (!expanded.empty() && expanded[0] == '~') {
            const size_t e = expanded.find('/');
            const std::string who = expanded.substr(1, e - 1);
            std::string home;
            users::User u;
            if (who.empty())
                home = sh->getenv("HOME");
            else if (users::find(who, u))
                home = u.home;
            if (!home.empty())
                expanded = home + expanded.substr(e);
        }
        const std::string dir = expanded.empty() ? sh->cwd : sh->resolve(expanded);
        std::vector<nilka::fs::Entry> entries;
        if (dir == "/") {
            for (const std::string& r : nilka::fs::roots()) {
                nilka::fs::Entry e;
                if (nilka::fs::mounted(r.c_str()) && nilka::fs::stat(r, e))
                    entries.push_back({r.substr(1), e.dir, e.size});
            }
        } else {
            nilka::fs::list(dir, entries);
        }
        for (const auto& e : entries)
            if ((e.dir || !dirsOnly) && startsNoCase(e.name, prefix) && (e.name[0] != '.' || (!prefix.empty() && prefix[0] == '.')))
                cands.push_back({e.name, e.dir});
    };
    std::vector<std::string> rule;
    if (first && word.find('/') == std::string::npos) {
        std::vector<std::string> all;
        completionSource(*sh, "@commands", all);
        for (const std::string& nm : all)
            addWord(nm);
    } else if (!first && completionRule(*sh, prev[0], std::vector<std::string>(prev.begin() + 1, prev.end()), rule)) {
        bool files = false, dirs = false;
        for (const std::string& w : rule) {
            if (w == "@files" || w == "@dirs") {
                (w == "@files" ? files : dirs) = true;
            } else if (w[0] == '@') {
                std::vector<std::string> src;
                completionSource(*sh, w, src);
                for (const std::string& nm : src)
                    addWord(nm);
            } else if ((w[0] == '-') == (!word.empty() && word[0] == '-')) { // прапорці — лише коли почали з '-'
                addWord(w);
            }
        }
        if ((files || dirs) && (cands.empty() || word.find('/') != std::string::npos)) {
            cands.clear();
            addPaths(!files);
        }
    } else {
        addPaths(false);
    }
    if (cands.empty())
        return;
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        return a.name < b.name;
    });
    // Байти в рядку, що займає prefix (з екрануванням)
    size_t ps = cur;
    for (size_t left = prefix.size(); left > 0 && ps > ws; left--) {
        ps--;
        if (ps > ws && line[ps - 1] == '\\')
            ps--;
    }
    if (cands.size() == 1) {
        const Cand& c = cands[0];
        eraseRange(ps, cur);
        insert(escapeSpaces(c.name) + (c.dir ? "/" : " "));
        return;
    }
    // Спільна частина (без регістру; написання — з першого)
    size_t common = cands[0].name.size();
    for (const Cand& c : cands) {
        size_t k = 0;
        while (k < common && k < c.name.size() && tolower(uint8_t(c.name[k])) == tolower(uint8_t(cands[0].name[k])))
            k++;
        common = k;
    }
    if (common > prefix.size()) {
        eraseRange(ps, cur);
        insert(escapeSpaces(cands[0].name.substr(0, common)));
        return;
    }
    // Нема що додати — показати варіанти
    out.print("\n");
    size_t width = 0;
    for (const Cand& c : cands)
        width = std::max(width, columns(c.name) + (c.dir ? 1 : 0));
    const size_t perLine = std::max<size_t>(1, 78 / (width + 2));
    for (size_t i = 0; i < cands.size(); i++) {
        const std::string t = cands[i].name + (cands[i].dir ? "/" : "");
        out.print(t);
        const bool eol = (i + 1) % perLine == 0 || i + 1 == cands.size();
        out.print(eol ? std::string("\n") : std::string(width + 2 - columns(t), ' '));
    }
    redraw();
}

void Terminal::submit() {
    out.print("\n");
    std::string l = line;
    line.clear();
    cur = 0;
    histPos = -1;
    if (login == Login::User) {
        if (!l.empty()) {
            loginUser = l;
            login = Login::Password;
        }
        promptNow();
        return;
    }
    if (login == Login::Password) {
        if (users::checkRemote(loginUser, l, name)) {
            login = Login::None;
            nilka::os::log("[%s] %s logged in\n", name.c_str(), loginUser.c_str());
            if (users::defaultPassword(loginUser))
                out.print("\x1b[33mWarning: the default password is in use — change it with passwd\x1b[0m\n");
            loggedIn(loginUser);
        } else if (++tries >= MAX_LOGIN_TRIES) {
            out.print("Login incorrect\n");
            nilka::os::log("[%s] login failed: %s\n", name.c_str(), loginUser.c_str());
            alive_ = false;
            return;
        } else {
            nilka::os::sleepMs(1000);
            out.print("Login incorrect\n");
            login = Login::User;
        }
        promptNow();
        return;
    }
    if (!sh->mode && l.find('!') != std::string::npos) { // !! !n !$ ... — як у bash: показати розгорнутий рядок
        std::string x, err;
        if (!expandHistory(l, x, err)) {
            out.printf("sh: %s: event not found\n", err.c_str());
            promptNow();
            return;
        }
        if (x != l) {
            l = x;
            out.printf("%s\n", l.c_str());
        }
    }
    if (!l.empty() && (history.empty() || history.back() != l)) {
        history.push_back(l);
        if (history.size() > HISTORY)
            history.pop_front();
        appendHistory(l);
    }
    if (jobControl(l)) {
        if (!fg)
            promptNow();
        return;
    }
    // "cmd &" — фоном з виводом у термінал (усередині рядка "a & b" — як і раніше, Shell: у dmesg)
    std::string t = l;
    while (!t.empty() && t.back() == ' ')
        t.pop_back();
    if (!sh->mode && t.size() > 1 && t.back() == '&' && t[t.size() - 2] != '&' && !sh->needsMore(t)) {
        t.pop_back();
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
        startJob(t, true);
        promptNow();
        return;
    }
    if (l.find_first_not_of(' ') == std::string::npos && !sh->mode) {
        sh->exec(l); // порожній рядок — незакінчена конструкція може чекати продовження
        promptNow();
        return;
    }
    startJob(l, false);
}

void Terminal::startJob(const std::string& l, bool background) {
    auto j = std::make_shared<Job>();
    j->line = l;
    j->sh = background ? cloneShell() : sh;
    j->out = tout;
    j->io = std::make_shared<JobInput>();
    j->sh->sig->store(0);
    j->sh->resetInput();
    j->sh->setInput([io = j->io](uint8_t* b, size_t max) -> int {
        if (io->gone)
            return -1;
        std::lock_guard<std::mutex> g(io->m);
        const size_t n = std::min(max, io->buf.size());
        memcpy(b, io->buf.data(), n);
        io->buf.erase(0, n);
        return int(n);
    });
    j->pid = procs::add("cmd", l.size() > 60 ? l.substr(0, 57) + "..." : l, [s = j->sh->sig] { s->fetch_or(Shell::SIG_INT); }, pid);
    {
        std::lock_guard<std::mutex> g(table->m);
        if (background) // передній план отримує номер лише на ^Z
            j->id = table->freeId();
        table->jobs.push_back(j);
    }
    if (background) {
        out.printf("[%d] %d\n", j->id, j->pid);
    } else {
        j->foreground = true;
        fg = j;
    }
    // Стек: shell + fs + Lua (парсер рекурсивний); у PSRAM — flash через проксі fs
    auto* holder = new std::shared_ptr<Job>(j);
    if (nilka::os::startTask("cmd", jobTask, holder, STACK, 1, -1, true))
        return;
    delete holder; // стек не виділився: інакше сеанс чекав би команду вічно
    out.print(NILKA_LITE ? "out of memory: close the app on the screen and try again\n" : "out of memory\n");
    j->status = 126;
    procs::remove(j->pid);
    j->done = true;
}

// fg / bg [%N | N]
bool Terminal::jobControl(const std::string& l) {
    const Args a = split(l);
    if (a.empty() || (a[0] != "fg" && a[0] != "bg") || sh->mode)
        return false;
    int id = 0;
    if (a.size() > 1)
        id = atoi(a[1].c_str() + (a[1][0] == '%' ? 1 : 0));
    std::shared_ptr<Job> j;
    {
        std::lock_guard<std::mutex> g(table->m);
        j = table->find(id);
    }
    if (!j) {
        out.printf("%s: %s: no such job\n", a[0].c_str(), a.size() > 1 ? a[1].c_str() : "current");
        return true;
    }
    j->sh->sig->fetch_and(~Shell::SIG_STOP);
    if (a[0] == "fg") {
        out.printf("%s\n", j->line.c_str());
        j->foreground = true;
        fg = j;
    } else {
        out.printf("[%d]+ %s &\n", j->id, j->line.c_str());
    }
    return true;
}

void Terminal::stopForeground() {
    fg->sh->sig->fetch_or(Shell::SIG_STOP);
    {
        std::lock_guard<std::mutex> g(table->m);
        if (!fg->id)
            fg->id = table->freeId();
    }
    fg->foreground = false;
    out.printf("^Z\n[%d]+  Stopped  %s\n", fg->id, fg->line.c_str());
    if (fg->sh == sh) // задача забирає свою Shell, терміналу — копія
        sh = cloneShell();
    fg = nullptr;
    promptNow();
}

void Terminal::poll() {
    if (!alive_)
        return;
    if (fg && fg->done) {
        const bool ownShell = fg->sh == sh;
        const bool ok = fg->ok;
        // Набране наперед і не прочитане командою — у наступні рядки (як буфер tty); після ^C — відкинути
        std::string ahead = fg->sh->takeInput();
        {
            std::lock_guard<std::mutex> g(fg->io->m);
            ahead += fg->io->buf;
            fg->io->buf.clear();
        }
        if (ahead.find('\x03') != std::string::npos || fg->status == 130)
            ahead.clear();
        {
            std::lock_guard<std::mutex> g(table->m);
            table->jobs.erase(std::remove(table->jobs.begin(), table->jobs.end(), fg), table->jobs.end());
        }
        fg = nullptr;
        if (ownShell) {
            sh->resetInput(); // ^C і стан читання — скинути (набране наперед уже в ahead)
            if (!ok) { // exit
                alive_ = false;
                return;
            }
        }
        applySize(); // вікно могли змінити під час команди
        redrawReq = false; // повідомлення (wall) прийшло під час команди — запрошення й так нове
        promptNow();
        for (char c : ahead) // може запустити наступну команду — решта піде вже їй
            key(uint8_t(c));
    }
    if (fg)
        return;
    finishJobs();
    if (redrawReq.exchange(false))
        redraw();
}

// Фонові задачі, що завершились: "[1]+ Done  cmd" (як bash — поміж запрошеннями)
void Terminal::finishJobs() {
    std::vector<std::shared_ptr<Job>> done;
    {
        std::lock_guard<std::mutex> g(table->m);
        for (auto it = table->jobs.begin(); it != table->jobs.end();) {
            if ((*it)->done) {
                done.push_back(*it);
                it = table->jobs.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (done.empty())
        return;
    out.print("\n");
    for (auto& j : done) {
        if (j->status)
            out.printf("[%d]   Exit %d  %s\n", j->id, j->status, j->line.c_str());
        else
            out.printf("[%d]   Done  %s\n", j->id, j->line.c_str());
    }
    redraw();
}

void Terminal::registerSession() {
    loginTime = time(nullptr) > 1700000000 ? time(nullptr) : 0;
    std::lock_guard<std::mutex> l(regMutex);
    registry.push_back({{users::nameOf(sh->uid), name, nilka::os::millis(), loginTime}, tout, &redrawReq, this});
}

std::vector<Terminal::Session> Terminal::sessions() {
    std::lock_guard<std::mutex> l(regMutex);
    std::vector<Session> r;
    for (const Registered& s : registry)
        r.push_back(s.info);
    return r;
}

int Terminal::wall(const std::string& from, const std::string& text) {
    char when[16] = "";
    const time_t now = time(nullptr);
    if (now > 1700000000) {
        struct tm t;
        #ifdef NILKA_SIM
        localtime_s(&t, &now);
        #else
        localtime_r(&now, &t);
        #endif
        strftime(when, sizeof(when), " (%H:%M)", &t);
    }
    std::string msg = "\n\nBroadcast message from " + from + when + ":\n\n" + text;
    if (msg.back() != '\n')
        msg += '\n';
    msg += '\n';
    std::lock_guard<std::mutex> l(regMutex);
    int n = 0;
    for (Registered& s : registry) {
        if (auto o = s.out.lock()) {
            o->print(msg);
            *s.redraw = true; // запрошення й набраний рядок — заново
            n++;
        }
    }
    return n;
}

void Terminal::loadHistory() {
    const std::string f = sh->historyFile();
    if (f.empty())
        return;
    FILE* fp = nilka::fs::open(f, "r");
    if (!fp)
        return;
    std::deque<std::string> last;
    size_t total = 0;
    char buf[MAX_LINE + 4];
    while (fgets(buf, sizeof(buf), fp)) {
        size_t n = strlen(buf);
        while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
            buf[--n] = 0;
        if (!n)
            continue;
        total++;
        if (n <= HISTORY_LINE && (last.empty() || last.back() != buf)) {
            last.emplace_back(buf);
            if (last.size() > HISTORY)
                last.pop_front();
        }
    }
    fclose(fp);
    history = std::move(last);
    if (total <= HISTFILE_MAX)
        return;
    // Обрізати: лишити останні HISTFILE_KEEP рядків (потоково, без копії файлу в пам'яті)
    FILE* in = nilka::fs::open(f, "r");
    const std::string tmp = f + ".tmp";
    FILE* out = in ? nilka::fs::open(tmp, "w") : nullptr;
    if (out) {
        size_t i = 0;
        while (fgets(buf, sizeof(buf), in)) {
            const size_t n = strlen(buf);
            if (n == 0 || buf[0] == '\n' || buf[0] == '\r')
                continue;
            if (i++ >= total - HISTFILE_KEEP)
                fputs(buf, out);
        }
        fclose(out);
    }
    if (in)
        fclose(in);
    if (out && nilka::fs::remove(f))
        nilka::fs::rename(tmp, f);
}

void Terminal::appendHistory(const std::string& l) {
    // REPL Lua — не команди оболонки; рядок із пробілу на початку — не зберігати (як HISTCONTROL=ignorespace)
    if (sh->mode || l[0] == ' ')
        return;
    const std::string f = sh->historyFile();
    if (f.empty())
        return;
    if (FILE* fp = nilka::fs::open(f, "a")) {
        fputs(l.c_str(), fp);
        fputc('\n', fp);
        fclose(fp);
    }
}

void Terminal::searchFind(int from) {
    searchHit = -1;
    for (int i = std::min(from, int(history.size()) - 1); i >= 0; i--)
        if (history[size_t(i)].find(searchQuery) != std::string::npos) {
            searchHit = i;
            return;
        }
}

void Terminal::searchShow() {
    const std::string m = searchHit >= 0 ? history[size_t(searchHit)] : std::string();
    out.printf("\r\x1b[K(%sreverse-i-search)'%s': %s", searchHit < 0 && !searchQuery.empty() ? "failed " : "",
               searchQuery.c_str(), m.c_str());
}

void Terminal::searchEnd(bool accept) {
    searching = false;
    if (accept && searchHit >= 0)
        line = history[size_t(searchHit)];
    cur = line.size();
    histPos = -1;
    out.print("\r\x1b[K");
    redraw();
}

void Terminal::searchKey(uint8_t c) {
    if (c == 0x12) { // ^R ще раз — старіший збіг
        if (searchHit > 0)
            searchFind(searchHit - 1);
        else if (searchHit < 0)
            searchFind(int(history.size()) - 1);
        searchShow();
        return;
    }
    if (c == 0x03 || c == 0x07) { // ^C ^G — скасувати (рядок як був)
        searchEnd(false);
        return;
    }
    if (c == '\r' || c == '\n') {
        searchEnd(true);
        if (c == '\r')
            lastCr = true;
        submit();
        return;
    }
    if (c == 0x7f || c == 0x08) {
        while (!searchQuery.empty() && (uint8_t(searchQuery.back()) & 0xC0) == 0x80)
            searchQuery.pop_back();
        if (!searchQuery.empty())
            searchQuery.pop_back();
    } else {
        searchQuery += char(c);
        if ((c & 0xC0) == 0x80 || c >= 0xC0) { // частина UTF-8 — показати, коли символ складеться
            if (c >= 0xC0)
                return;
        }
    }
    searchFind(int(history.size()) - 1);
    searchShow();
}

namespace {

// Усі команди історії: з файла ($HISTFILE), інакше з пам'яті
std::vector<std::string> allHistory(const Shell& sh, const std::deque<std::string>& mem) {
    std::vector<std::string> r;
    const std::string f = sh.historyFile();
    if (!f.empty())
        if (FILE* fp = nilka::fs::open(f, "r")) {
            char buf[1100];
            while (fgets(buf, sizeof buf, fp)) {
                size_t n = strlen(buf);
                while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
                    buf[--n] = 0;
                if (n)
                    r.emplace_back(buf);
            }
            fclose(fp);
        }
    if (r.empty())
        r.assign(mem.begin(), mem.end());
    return r;
}

std::string lastWord(const std::string& s) {
    const Args a = split(s);
    return a.empty() ? std::string() : quoteArg(a.back());
}

} // namespace

bool Terminal::expandHistory(const std::string& in, std::string& res, std::string& err) const {
    res.clear();
    std::vector<std::string> all;
    bool loaded = false;
    auto get = [&]() -> const std::vector<std::string>& {
        if (!loaded) {
            all = allHistory(*sh, history);
            loaded = true;
        }
        return all;
    };
    char quote = 0;
    for (size_t i = 0; i < in.size(); i++) {
        const char c = in[i];
        if (c == '\\' && i + 1 < in.size()) {
            res += c;
            res += in[++i];
            continue;
        }
        if (c == '\'' && quote != '"')
            quote = quote ? 0 : c;
        else if (c == '"' && quote != '\'')
            quote = quote ? 0 : c;
        if (c != '!' || quote == '\'' || (i && in[i - 1] == '$') || i + 1 >= in.size() || strchr(" \t=(\"", in[i + 1])) {
            res += c;
            continue;
        }
        const auto& h = get();
        const char d = in[i + 1];
        size_t e = i + 2;
        std::string ev;
        bool found = false;
        if (d == '!' || d == '$') {
            if (!h.empty()) {
                ev = d == '!' ? h.back() : lastWord(h.back());
                found = true;
            }
        } else if (isdigit(uint8_t(d)) || (d == '-' && i + 2 < in.size() && isdigit(uint8_t(in[i + 2])))) {
            e = i + 2;
            while (e < in.size() && isdigit(uint8_t(in[e])))
                e++;
            const long n = atol(in.substr(i + 1, e - i - 1).c_str());
            const long k = n > 0 ? n - 1 : long(h.size()) + n;
            if (k >= 0 && size_t(k) < h.size()) {
                ev = h[size_t(k)];
                found = true;
            }
        } else {
            e = i + 1;
            while (e < in.size() && !strchr(" \t;|&<>\"'", in[e]))
                e++;
            const std::string pre = in.substr(i + 1, e - i - 1);
            for (auto it = h.rbegin(); it != h.rend(); ++it)
                if (it->compare(0, pre.size(), pre) == 0) {
                    ev = *it;
                    found = true;
                    break;
                }
        }
        if (!found) {
            err = in.substr(i, e - i);
            return false;
        }
        res += ev;
        i = e - 1;
    }
    return true;
}

void Terminal::historyStep(int dir) {
    if (history.empty())
        return;
    int p = histPos < 0 ? int(history.size()) : histPos;
    p += dir;
    if (p < 0)
        p = 0;
    std::string next;
    if (p >= int(history.size())) {
        histPos = -1;
    } else {
        histPos = p;
        next = history[p];
    }
    replaceLine(next);
}

} // namespace shell
