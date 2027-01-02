// zip / unzip — архіви .zip (deflate через lodepng, див. system/pkg/zip.h). Імена в архіві — шляхи, як їх задано
// (абсолютні — без '/' на початку: zip -r b.zip /home -> home/...), тож `unzip -d / b.zip` повертає все на місце.
// Права — як у будь-якої команди: читається лише доступне користувачу, пишеться туди, куди йому можна.
#include "cmdutil.h"

#include "system/pkg/zip.h"

namespace shell {

namespace fs = nilka::fs;

namespace {

bool stopped(Shell& sh) {
    return sh.interrupted && sh.interrupted();
}

// "./a//b/" -> "a/b"; "/home/x" -> "home/x"
std::string archiveName(const std::string& typed) {
    std::string out;
    size_t i = 0;
    while (i < typed.size()) {
        size_t e = typed.find('/', i);
        if (e == std::string::npos)
            e = typed.size();
        const std::string part = typed.substr(i, e - i);
        if (!part.empty() && part != ".")
            out += (out.empty() ? "" : "/") + part;
        i = e + 1;
    }
    return out;
}

struct ZipJob {
    Shell& sh;
    zip::Writer& w;
    bool recurse, quiet, store;
    std::string self; // сам архів — не додавати в себе
    size_t errors = 0;

    void add(const std::string& path, const std::string& name) {
        if (stopped(sh))
            return;
        if (path == self || path == self + ".tmp" || fs::isVirtual(path))
            return;
        fs::Entry e;
        if (!fs::stat(path, e)) {
            sh.err().printf("zip: %s: no such file or directory\n", path.c_str());
            errors++;
            return;
        }
        std::string err;
        if (!e.dir) {
            if (!quiet)
                sh.o().printf("  adding: %s\n", name.c_str());
            if (!w.addFile(name, path, !store, &err)) {
                sh.err().printf("zip: %s\n", err.c_str());
                errors++;
            }
            return;
        }
        if (!name.empty()) {
            if (!quiet)
                sh.o().printf("  adding: %s/\n", name.c_str());
            w.addDir(name, &err);
        }
        if (!recurse)
            return;
        std::vector<fs::Entry> items;
        if (!fs::list(path, items)) {
            sh.err().printf("zip: %s: can't read directory\n", path.c_str());
            errors++;
            return;
        }
        for (const fs::Entry& c : items)
            add(path == "/" ? "/" + c.name : path + "/" + c.name, name.empty() ? c.name : name + "/" + c.name);
    }
};

void cmdZip(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    const bool fromStdin = o.has('@'); // імена — рядками зі stdin (як в Info-ZIP)
    if (o.rest.size() < (fromStdin ? 1u : 2u) || (fromStdin && !sh.in)) {
        usage(sh, a);
        return;
    }
    std::string archive = sh.resolve(o.rest[0]);
    if (fs::basename(archive).find('.') == std::string::npos)
        archive += ".zip";
    // Пишемо поруч під тимчасовим іменем: невдача не зіпсує наявний архів
    const std::string tmp = archive + ".tmp";
    zip::Writer w;
    std::string err;
    if (!w.open(tmp, &err)) {
        sh.fail("zip: %s\n", err.c_str());
        return;
    }
    ZipJob job{sh, w, o.has('r'), o.has('q'), o.has('0'), archive};
    for (size_t i = 1; i < o.rest.size() && !stopped(sh); i++)
        job.add(sh.resolve(o.rest[i]), archiveName(o.rest[i]));
    for (size_t at = 0; fromStdin && at < sh.in->size() && !stopped(sh);) {
        size_t e = sh.in->find('\n', at);
        if (e == std::string::npos)
            e = sh.in->size();
        std::string name = sh.in->substr(at, e - at);
        at = e + 1;
        if (!name.empty() && name.back() == '\r')
            name.pop_back();
        if (!name.empty())
            job.add(sh.resolve(name), archiveName(name));
    }
    if (stopped(sh)) {
        w.abort();
        sh.fail("zip: interrupted\n");
        return;
    }
    if (!w.count()) {
        w.abort();
        sh.fail("zip: nothing to do\n");
        return;
    }
    if (!w.close(&err)) {
        sh.fail("zip: %s\n", err.c_str());
        return;
    }
    fs::remove(archive);
    if (!fs::rename(tmp, archive)) {
        fs::remove(tmp);
        sh.fail("zip: can't write %s\n", archive.c_str());
        return;
    }
    if (job.errors)
        sh.status = 1;
}

bool wanted(const std::string& name, const Args& only) {
    if (only.empty())
        return true;
    for (const std::string& w : only) {
        const std::string n = archiveName(w);
        if (name == n || name == n + "/" || name.compare(0, n.size() + 1, n + "/") == 0)
            return true;
    }
    return false;
}

void cmdUnzip(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "d");
    if (o.rest.empty()) {
        usage(sh, a);
        return;
    }
    const std::string archive = sh.resolve(o.rest[0]);
    const Args only(o.rest.begin() + 1, o.rest.end());
    zip::Reader r;
    std::string err;
    const bool listing = o.has('l');
    uint64_t total = 0;
    size_t n = 0;
    const auto header = [&] {
        if (!n)
            sh.o().printf("    Size  Packed  Name\n");
    };
    const auto keep = [&](const zip::Entry& e) {
        if (stopped(sh) || !wanted(e.name, only))
            return false;
        if (listing) { // одразу на екран: список великого архіву в пам'ять не вміститься
            header();
            sh.o().printf("%8u %7u  %s\n", unsigned(e.size), unsigned(e.csize), e.name.c_str());
            total += e.size;
            n++;
        }
        return !listing;
    };
    if (!r.open(archive, &err, keep)) {
        sh.fail("unzip: %s\n", err.c_str());
        return;
    }
    if (listing) {
        header();
        sh.o().printf("%8llu          %u files\n", (unsigned long long)total, unsigned(n));
        return;
    }
    if (o.has('t')) {
        size_t bad = 0;
        for (const zip::Entry& e : r.entries()) {
            if (stopped(sh)) {
                sh.fail("unzip: interrupted\n");
                return;
            }
            n++;
            if (!r.test(e, &err)) {
                sh.err().printf("unzip: %s\n", err.c_str());
                bad++;
            } else if (!o.has('q') && !e.dir()) {
                sh.o().printf("    testing: %s  OK\n", e.name.c_str());
            }
        }
        if (bad)
            sh.fail("unzip: %u of %u files are damaged\n", unsigned(bad), unsigned(n));
        return;
    }
    const std::string dir = o.value('d').empty() ? sh.cwd : sh.resolve(o.value('d'));
    size_t errors = 0;
    fs::WriteBatch batch; // дрібні файли на SD — пачками
    for (const zip::Entry& e : r.entries()) {
        if (stopped(sh)) {
            sh.fail("unzip: interrupted\n");
            return;
        }
        if (!zip::safeName(e.name)) { // ../, абсолютні, '\\' — не розпаковуємо поза папкою
            sh.err().printf("unzip: %s: unsafe name, skipped\n", e.name.c_str());
            errors++;
            continue;
        }
        std::string name = e.name;
        if (name.back() == '/')
            name.pop_back();
        const std::string dst = dir == "/" ? "/" + name : dir + "/" + name;
        fs::Entry st;
        if (!e.dir() && fs::stat(dst, st) && !o.has('o')) {
            if (!o.has('q'))
                sh.o().printf("  exists: %s (use -o to overwrite)\n", dst.c_str());
            continue;
        }
        if (!o.has('q') && !e.dir())
            sh.o().printf("  inflating: %s\n", dst.c_str());
        if (!r.extract(e, dst, &err)) {
            sh.err().printf("unzip: %s\n", err.c_str());
            errors++;
        }
    }
    if (!batch.finish())
        sh.fail("unzip: write error\n");
    if (errors)
        sh.status = 1;
}

} // namespace

extern const Command ZIP_COMMANDS[] = {
    {"zip", "zip [-r] [-q] [-0] [-@] ARCHIVE PATH...  (-r — folders recursively, -0 — no compression, -@ — names from stdin)", cmdZip},
    {"unzip", "unzip [-l] [-t] [-o] [-q] [-d DIR] ARCHIVE [NAME...]  (-l — list, -t — test, -o — overwrite)", cmdUnzip},
};
extern const size_t ZIP_COMMANDS_COUNT = sizeof(ZIP_COMMANDS) / sizeof(ZIP_COMMANDS[0]);

} // namespace shell
