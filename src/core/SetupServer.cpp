#include "SetupServer.h"

#include "FileKinds.h"
#include "Format.h"
#include "SealedBox.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace core::backup {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

QByteArray sumOf(const QByteArray& b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex(); }

QString nameIn(const QString& path)                          // "/home/sam/docker/media/compose.yml" -> "media/compose.yml"
{
    const QString folder = path.section(QLatin1Char('/'), -2, -2);
    return folder.isEmpty() ? path.section(QLatin1Char('/'), -1) : folder + QLatin1Char('/') + path.section(QLatin1Char('/'), -1);
}

bool isPlainPath(const QString& p) { return p.startsWith(QLatin1Char('/')) && !p.contains(QLatin1Char('\n')) && !p.contains(QLatin1Char('\t')) && !p.contains(QChar(0)); }

// "/a/b/../c/./d" -> "/a/c/d"
QString cleaned(const QString& path)
{
    QStringList out;
    for (const QString& p : path.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        if (p == QLatin1String(".")) continue;
        if (p == QLatin1String("..")) {
            if (!out.isEmpty()) out.removeLast();
            continue;
        }
        out << p;
    }
    return QLatin1Char('/') + out.join(QLatin1Char('/'));
}

// The files a compose file names under env_file: their passwords are what its containers run with.
QStringList envFiles(const QString& text, const QString& folder)
{
    static const QRegularExpression head(QStringLiteral(R"re(^([ \t]*)(?:-[ \t]+)?env_file:[ \t]*(.*?)[ \t\r]*$)re"));
    static const QRegularExpression item(QStringLiteral(R"re(^([ \t]*)-[ \t]+(?:path:[ \t]*)?(.*?)[ \t\r]*$)re")), more(QStringLiteral(R"re(^[ \t]*(?:required|format):)re"));
    QStringList found;
    const auto add = [&](QString s) {
        s = s.section(q(" #"), 0, 0).trimmed();
        if (s.size() >= 2 && (s.startsWith(QLatin1Char('"')) || s.startsWith(QLatin1Char('\'')))) s = s.mid(1, s.size() - 2);
        if (s.isEmpty() || s.contains(QLatin1Char('$')) || s.startsWith(QLatin1Char('#'))) return;
        found << cleaned(s.startsWith(QLatin1Char('/')) ? s : joinRemote(folder, s));
    };
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto h = head.match(lines.at(i));
        if (!h.hasMatch()) continue;
        QString v = h.captured(2);
        if (v.startsWith(QLatin1Char('['))) {
            for (const QString& one : v.remove(QLatin1Char('[')).section(QLatin1Char(']'), 0, 0).split(QLatin1Char(','))) add(one);
            continue;
        }
        if (!v.isEmpty() && !v.startsWith(QLatin1Char('#'))) {
            add(v);
            continue;
        }
        for (; i + 1 < lines.size(); ++i) {
            if (more.match(lines.at(i + 1)).hasMatch()) continue;
            const auto m = item.match(lines.at(i + 1));
            if (!m.hasMatch() || m.capturedLength(1) < h.capturedLength(1)) break;
            add(m.captured(2));
        }
    }
    found.removeDuplicates();
    return found;
}

// One line for each file that is there: how it can be read, size, time, rights, owner, group, the file behind a link, path.
// sudo is asked only when a file can't be read without it, and only where it needs no password.
const char* kStat =
    "C=; root() { [ -n \"$C\" ] || { if sudo -n true 2>/dev/null; then C=y; else C=n; fi; }; [ $C = y ]; }; "
    "F='%s\t%Y\t%a\t%U\t%G\t%u\t%g'; "
    "one() { f=$1; "
    "if [ -f \"$f\" ] && [ -r \"$f\" ]; then printf 'r\\t%s\\t%s\\t%s\\n' \"$(stat -L -c \"$F\" -- \"$f\")\" \"$(readlink -f -- \"$f\")\" \"$f\"; return; fi; "
    "if [ -e \"$f\" ] && [ ! -f \"$f\" ]; then printf 'd\\t\\t\\t\\t\\t\\t\\t\\t\\t%s\\n' \"$f\"; return; fi; "
    "if [ ! -e \"$f\" ]; then "
    // Not there, or in a folder this user can't look into?
    "p=${f%/*}; while [ -n \"$p\" ] && [ ! -d \"$p\" ]; do p=${p%/*}; done; "
    "if [ -z \"$p\" ] || [ -x \"$p\" ]; then printf 'g\\t\\t\\t\\t\\t\\t\\t\\t\\t%s\\n' \"$f\"; return; fi; fi; "
    "if root; then if sudo -n test -f \"$f\"; then printf 's\\t%s\\t%s\\t%s\\n' \"$(sudo -n stat -L -c \"$F\" -- \"$f\")\" \"$(sudo -n readlink -f -- \"$f\")\" \"$f\"; "
    "else printf 'g\\t\\t\\t\\t\\t\\t\\t\\t\\t%s\\n' \"$f\"; fi; "
    "else printf 'x\\t\\t\\t\\t\\t\\t\\t\\t\\t%s\\n' \"$f\"; fi; }; ";

QString composeOf(const docker::Cli& c)
{
    const QString sudo = c.sudo ? q("sudo -n ") : QString();
    return sudo + (c.oldCompose ? q("docker-compose") : q("docker compose"));
}

QString lostText() { return q("The connection to the server broke."); }

bool stopped(const Reach& r, QString* why)
{
    if (r.cancel && r.cancel()) {
        *why = q("Stopped.");
        return true;
    }
    if (r.lost && r.lost()) {
        *why = lostText();
        return true;
    }
    return false;
}

}  // namespace

Reach through(SshSession& s, const QString& home, const QString& user, const std::function<bool()>& cancel)
{
    Reach r;
    r.home = home;
    r.user = user;
    r.cancel = cancel;
    r.lost = [&s] { return s.lost() || !s.isConnected(); };
    r.look = [&s, cancel](const QString& c, QByteArray* out, int* code, QString* why) { return s.look(c, out, nullptr, code, why, cancel); };
    r.change = [&s](const QString& c, QByteArray* out, int* code, QString* why) { return s.exec(c, out, nullptr, code, why); };   // (never stopped halfway)
    r.read = [&s](const QString& path, qint64 most, QByteArray* data, QString* why) { return s.readStart(path, most, data, why); };
    r.stream = [&s](const QString& path, const std::function<bool(const char*, qint64)>& take, QString* why) { return s.read(path, 0, take, why); };
    r.writeNew = [&s](const QString& path, const QByteArray& data, QString* why) { return s.writeNew(path, data, why); };
    return r;
}

// ---- What is there ----

QList<const Spot*> Survey::of(const QString& part) const
{
    QList<const Spot*> l;
    for (const Spot& s : spots)
        if (s.part == part) l << &s;
    return l;
}

Survey survey(const Reach& r, const Wanted& w)
{
    Survey s;
    const auto look = [&](const QString& command, QByteArray* out) {
        int code = 0;
        return r.look(command, out, &code, &s.why) && !stopped(r, &s.why);
    };
    QByteArray out;
    if (!look(docker::lookCommand(w.stacks), &out)) return s;
    s.docker = docker::parseLook(out, r.user);

    struct Place {
        QString path, part, name, stack;
    };
    QList<Place> places;
    QSet<QString> seen;
    const auto add = [&](const QString& path, const QString& part, const QString& name, const QString& stack = {}) {
        if (!isPlainPath(path) || seen.contains(path)) return;
        seen.insert(path);
        places << Place{path, part, name, stack};
    };
    for (const docker::Stack& stack : std::as_const(s.docker.stacks)) {
        QStringList folders;
        for (const QString& f : stack.files) {
            const QString path = cleaned(f.startsWith(QLatin1Char('/')) ? f : joinRemote(stack.folder, f));
            add(path, kDocker, nameIn(path), stack.name);
            folders << parentRemote(path);
            QByteArray text;
            QString ignored;
            if (r.read(path, 1024 * 1024, &text, &ignored))
                for (const QString& env : envFiles(QString::fromUtf8(text), stack.folder.isEmpty() ? parentRemote(path) : stack.folder)) add(env, kDocker, nameIn(env), stack.name);
            if (stopped(r, &s.why)) return s;
        }
        if (!stack.folder.isEmpty()) folders.prepend(stack.folder);
        folders.removeDuplicates();
        for (const QString& f : std::as_const(folders)) add(joinRemote(f, q(".env")), kDocker, nameIn(joinRemote(f, q(".env"))), stack.name);
    }

    // Nginx Proxy Manager's and Jellyfin's folders, by their containers.
    const auto folderOf = [&](const docker::Container& c, const QString& in) {
        for (const docker::Mount& m : c.mounts)
            if (m.to == in) {
                const docker::Volume* v = m.volume ? s.docker.volume(m.from) : nullptr;
                return v ? v->folder : m.volume ? QString() : m.from;
            }
        return QString();
    };
    QString npmData, npmKeys;
    for (const docker::Container& c : std::as_const(s.docker.containers)) {
        const QString what = c.image + QLatin1Char(' ') + c.name;
        if (!s.hasNpm && what.contains(q("nginx-proxy-manager"), Qt::CaseInsensitive)) {
            s.hasNpm = true;
            npmData = folderOf(c, q("/data"));
            npmKeys = folderOf(c, q("/etc/letsencrypt"));
        }
        if (c.image.contains(q("jellyfin"), Qt::CaseInsensitive)) {
            s.jellyfins << c.name;
            s.hasJellyfin = true;
        }
    }

    // The usual files, and what an earlier backup or the user names.
    for (const char* f : {"/etc/fstab", "/etc/samba/smb.conf", "/etc/ssh/sshd_config"}) add(q(f), kMore, q(f).section(QLatin1Char('/'), -1));
    const QSet<QString> usual = seen;
    QSet<QString> named;
    for (const QString& f : w.extra) {
        named.insert(f);
        add(f, kMore, f.section(QLatin1Char('/'), -1));
    }
    for (const File& f : w.known)
        if (f.path.startsWith(QLatin1Char('/')) && f.part != kLocked) {
            named.insert(f.path);
            add(f.path, f.part, f.name, f.stack);
        }

    QString command = q(kStat);
    command += q("[ -d /var/lib/jellyfin ] && echo j; n=$(crontab -l 2>/dev/null | wc -c); [ \"$n\" -gt 0 ] && printf 'c\\t%s\\n' \"$n\"; ");
    // Units somebody made here: real files, not the links of installed programs, and not those snap makes.
    command += q("for f in /etc/systemd/system/*.service /etc/systemd/system/*.timer /etc/systemd/system/*.mount /etc/systemd/system/*.socket /etc/systemd/system/*.path "
                 "/etc/ssh/sshd_config.d/*.conf \"$HOME\"/.config/systemd/user/*.service \"$HOME\"/.config/systemd/user/*.timer; do "
                 "case ${f##*/} in snap*|'*'*) continue;; esac; [ -e \"$f\" ] && [ ! -L \"$f\" ] && one \"$f\"; done; ");
    const auto confs = [&](const QString& folder, const QString& tests, const QString& letter) {
        if (!isPlainPath(folder)) return;
        const QString at = shellQuote(folder);
        command += q("if [ -r %1 ] && [ -x %1 ]; then find %1 %2 2>/dev/null; elif root; then sudo -n find %1 %2 2>/dev/null; fi | while IFS= read -r f; do printf '%3\\t'; one \"$f\"; done; ").arg(at, tests, letter);
    };
    if (!npmData.isEmpty()) {
        confs(npmData + q("/nginx"), q("-maxdepth 2 -type f -name '*.conf' -size -200k"), q("n"));
        if (w.parts.contains(kLocked)) {
            confs(npmData, q("-maxdepth 1 -type f \\( -name keys.json -o -name database.sqlite \\) -size -20000k"), q("k"));
            confs(npmData + q("/custom_ssl"), q("-maxdepth 2 -type f -name '*.pem' -size -200k"), q("k"));
        }
    }
    if (!npmKeys.isEmpty() && w.parts.contains(kLocked)) confs(npmKeys, q("-maxdepth 3 \\( -type f -o -type l \\) -name '*.pem' -size -200k"), q("k"));
    // (One command is at most about 100 KB long.)
    QByteArray all;
    for (qsizetype i = 0; i < places.size() || i == 0;) {
        QString files;
        for (; i < places.size() && files.size() < 60000; ++i) files += q("one %1; ").arg(shellQuote(places.at(i).path));
        if (!look(q("sh -c %1").arg(shellQuote(command + files + q("true"))), &out)) return s;
        all += out;
        command = q(kStat);
        if (places.isEmpty()) break;
    }

    QHash<QString, Place> by;
    for (const Place& p : std::as_const(places)) by.insert(p.path, p);
    QHash<QString, Spot> spots;
    QStringList order;
    for (const QByteArray& raw : all.split('\n')) {
        QStringList f = QString::fromUtf8(raw).split(QLatin1Char('\t'));
        QString part = kMore;
        if (f.at(0) == QLatin1String("j")) s.hasJellyfin = true;
        if (f.at(0) == QLatin1String("c") && f.size() == 2) {
            Spot c;
            c.path = q("Crontab of %1").arg(r.user.isEmpty() ? q("this user") : r.user);
            c.name = q("crontab");
            c.part = kMore;
            c.way = Spot::Crontab;
            c.there = f.at(1).trimmed().toLongLong();
            spots.insert(c.path, c);
            order << c.path;
            continue;
        }
        const bool npm = f.at(0) == QLatin1String("n"), key = f.at(0) == QLatin1String("k");
        if (npm || key) {
            part = npm ? kNpm : kLocked;
            f.removeFirst();
        }
        if (f.size() < 10) continue;
        const QString state = f.at(0), path = f.mid(9).join(QLatin1Char('\t'));
        if (state == QLatin1String("g") || state == QLatin1String("d")) {
            if (named.contains(path)) s.gone << path;
            continue;
        }
        if (spots.contains(path)) continue;
        Spot one;
        one.path = path;
        const auto it = by.constFind(path);
        one.part = it == by.cend() ? part : it->part;
        one.name = it == by.cend() ? (part == kMore ? path.section(QLatin1Char('/'), -1) : nameIn(path)) : it->name;
        if (it != by.cend()) one.stack = it->stack;
        one.way = state == QLatin1String("r") ? Spot::Itself : state == QLatin1String("s") ? Spot::AsRoot : Spot::Not;
        if (one.way != Spot::Not) {
            one.there = f.at(1).toLongLong();
            one.changed = QDateTime::fromSecsSinceEpoch(f.at(2).toLongLong());
            bool ok = false;
            one.mode = f.at(3).toInt(&ok, 8);
            if (!ok) one.mode = -1;
            // (An owner without a name, as the ones some containers write with: by the number.)
            one.owner = f.at(4) == QLatin1String("UNKNOWN") ? f.at(6) : f.at(4);
            one.group = f.at(5) == QLatin1String("UNKNOWN") ? f.at(7) : f.at(5);
            if (f.at(8) != path) one.real = f.at(8);
        }
        spots.insert(path, one);
        order << path;
    }
    // Docker's in the order of their stacks, then the rest as it came. Two of one name get their folder's in front.
    QHash<QString, int> names;
    for (const Spot& one : std::as_const(spots)) ++names[one.name];
    const auto take = [&](const QString& path) {
        if (!spots.contains(path)) return;
        Spot one = spots.take(path);
        if (one.part == kMore && names.value(one.name) > 1 && one.path.startsWith(QLatin1Char('/'))) one.name = nameIn(one.path);
        s.spots << one;
    };
    for (const Place& p : std::as_const(places)) take(p.path);
    for (const QString& p : std::as_const(order)) take(p);
    s.ok = true;
    return s;
}

QString whyNot(const QString& name, qint64 size)
{
    if (files::isMedia(name)) return q("Films and music aren't part of this backup.");
    if (size > kMostOfOne) return q("It has %1. Files of up to %2 MB go into this backup.").arg(fmt::size(size)).arg(kMostOfOne / 1024 / 1024);
    return {};
}

// ---- Reading ----

std::optional<Text> textOf(const QByteArray& bytes)
{
    if (bytes.contains('\0')) return std::nullopt;
    Text t;
    t.bom = bytes.startsWith("\xEF\xBB\xBF");
    const QByteArray b = t.bom ? bytes.mid(3) : bytes;
    t.text = QString::fromUtf8(b);
    if (t.text.toUtf8() != b) {
        t.latin = true;
        t.text = QString::fromLatin1(b);
    }
    return t;
}

QByteArray Text::bytes(const QString& other) const { return (bom ? QByteArray("\xEF\xBB\xBF") : QByteArray()) + (latin ? other.toLatin1() : other.toUtf8()); }

const Copy* Snapshot::at(const QString& path) const
{
    const auto it = std::find_if(files.cbegin(), files.cend(), [&](const Copy& c) { return c.file.path == path; });
    return it == files.cend() ? nullptr : &*it;
}

bool readFiles(const Reach& r, const Survey& s, const Wanted& w, Snapshot* out, QString* why, const Progress& progress)
{
    out->docker = s.docker;
    out->manifest.parts = w.parts;
    out->manifest.extra = w.extra;
    QList<const Spot*> todo;
    const auto known = [&](const Spot& one) { return std::any_of(w.known.cbegin(), w.known.cend(), [&](const File& f) { return f.path == one.path; }); };
    for (const Spot& one : s.spots)
        if (w.parts.contains(one.part) || known(one)) todo << &one;
    if (w.parts.contains(kDocker) && !s.docker.problem.isEmpty() && s.of(kDocker).isEmpty())
        out->manifest.missed << Missed{{}, kDocker, partName(kDocker), s.docker.problem};
    for (const QString& f : w.extra)
        if (s.gone.contains(f) && w.parts.contains(kMore)) out->manifest.missed << Missed{f, kMore, f.section(QLatin1Char('/'), -1), q("It isn't there any more.")};

    qint64 all = 0;
    int done = 0;
    for (const Spot* one : std::as_const(todo)) {
        if (progress) progress(q("%1 of %2").arg(fmt::count(done), fmt::countOf(todo.size(), q("file"), q("files"))), double(done) / double(todo.size()));
        ++done;
        const auto miss = [&](const QString& text) { out->manifest.missed << Missed{one->path, one->part, one->name, text}; };
        if (one->way == Spot::Not) {
            miss(q("Only root can read it. Sign in as a user who may use sudo without a password, or let this user read it."));
            continue;
        }
        if (const QString no = whyNot(one->name, one->there); !no.isEmpty()) {
            miss(no);
            continue;
        }
        QByteArray bytes;
        QString said;
        int code = 0;
        bool ok = false;
        const qint64 most = one->part == kLocked ? 2 * kMostOfOne : kMostOfOne;
        if (one->way == Spot::Crontab) ok = r.look(q("crontab -l"), &bytes, &code, &said) && code == 0;
        else if (one->way == Spot::AsRoot) ok = r.look(q("sudo -n cat -- %1 | head -c %2").arg(shellQuote(one->path)).arg(most + 1), &bytes, &code, &said) && (code == 0 && (!bytes.isEmpty() || one->there == 0));
        else ok = r.read(one->path, most + 1, &bytes, &said);
        if (stopped(r, why)) return false;
        if (!ok) {
            miss(q("It couldn't be read: it was moved or changed just then."));
            continue;
        }
        if (bytes.size() > most) {
            miss(whyNot(one->name, bytes.size()));
            continue;
        }
        if (all += bytes.size(); all > kMostOfAll) {
            miss(q("All files together may have %1, and this one is over that.").arg(fmt::size(kMostOfAll)));
            all -= bytes.size();
            continue;
        }
        Copy c;
        c.file = *one;
        c.sumThere = sumOf(bytes);
        if (one->part == kLocked) {
            c.whole = bytes;
            out->keys << c;
            continue;
        }
        const auto text = textOf(bytes);
        if (!text && one->part != kMore) {
            miss(q("It isn't a text file."));
            continue;
        }
        c.bytes = bytes;
        if (text) {
            // An env file of any name ("db.txt" under env_file) is read as one.
            const secrettext::Kind kind = secrettext::kindOf(one->path);
            const secrettext::Without left = secrettext::leaveOut(kind, text->text);
            if (!left.left.isEmpty()) {
                c.whole = bytes;
                c.bytes = text->bytes(left.text);
                c.file.left = left.left;
            }
        }
        c.file.size = c.bytes.size();
        c.file.sum = sumOf(c.bytes);
        out->manifest.files << c.file;
        out->files << c;
    }
    return true;
}

QByteArray packKeys(const Snapshot& s)
{
    QJsonArray files;
    for (const QList<Copy>* l : {&s.files, &s.keys})
        for (const Copy& c : *l)
            if (!c.whole.isEmpty())
                files << QJsonObject{{q("path"), c.file.path}, {q("name"), c.file.name}, {q("mode"), c.file.mode}, {q("owner"), c.file.owner}, {q("group"), c.file.group},
                                     {q("data"), QString::fromLatin1(c.whole.toBase64())}};
    return files.isEmpty() ? QByteArray() : QJsonDocument(QJsonObject{{q("files"), files}}).toJson(QJsonDocument::Compact);
}

QHash<QString, QByteArray> unpackKeys(const QByteArray& packed)
{
    QHash<QString, QByteArray> h;
    for (const QJsonValue& v : QJsonDocument::fromJson(packed).object().value(q("files")).toArray()) {
        const QJsonObject o = v.toObject();
        h.insert(o.value(q("path")).toString(), QByteArray::fromBase64(o.value(q("data")).toString().toLatin1()));
    }
    return h;
}

QString saveKeys(const QByteArray& packed, const QString& folder, const QString& name, QString* why)
{
    const QHash<QString, QByteArray> files = unpackKeys(packed);
    if (files.isEmpty()) {
        *why = q("There is nothing in it.");
        return {};
    }
    if (!QFileInfo(folder).isDir()) {
        *why = q("The folder %1 isn't there.").arg(QDir::toNativeSeparators(folder));
        return {};
    }
    // Always a new folder: nothing that is there is written over.
    QString in = QDir(folder).filePath(name);
    for (int n = 2; !QDir().mkdir(in); ++n) {
        if (!QFileInfo::exists(in) || n > 99) {
            *why = q("Nothing can be written into %1.").arg(QDir::toNativeSeparators(folder));
            return {};
        }
        in = QDir(folder).filePath(q("%1 %2").arg(name).arg(n));
    }
    QSet<QString> taken;
    QStringList paths = files.keys();
    paths.sort();
    for (const QString& path : std::as_const(paths)) {
        const QString full = in + QLatin1Char('/') + placeFor(path, {}, &taken);
        QFile f(full);
        if (!QDir().mkpath(QFileInfo(full).path()) || !f.open(QIODevice::WriteOnly | QIODevice::NewOnly) || f.write(files.value(path)) != files.value(path).size() || !f.flush()) {
            *why = q("%1 couldn't be written. What was written before it is in %2.").arg(QFileInfo(full).fileName(), QDir::toNativeSeparators(in));
            return {};
        }
    }
    return in;
}

namespace {
// From one of its containers (c), or from the server itself. began: something was taken already, so no other place is tried.
bool copyJellyfinFrom(const docker::Container* c, const Reach& r, const Survey& s, const QString& path, const std::function<bool(const char*, qint64)>& take, bool* began, QString* why)
{
    QString there = path;
    if (c) {
        // Its folder in the container, as a folder of the server: the longest one that fits.
        const docker::Mount* best = nullptr;
        for (const docker::Mount& m : c->mounts)
            if (path.startsWith(m.to + QLatin1Char('/')) && (!best || m.to.size() > best->to.size())) best = &m;
        const docker::Volume* v = best && best->volume ? s.docker.volume(best->from) : nullptr;
        const QString folder = v ? v->folder : best && !best->volume ? best->from : QString();
        there = folder.isEmpty() ? QString() : folder + path.mid(best->to.size());
    }
    qint64 got = 0;
    const auto taking = [&](const char* data, qint64 n) {
        got += n;
        *began = *began || n > 0;
        return !(r.cancel && r.cancel()) && take(data, n);
    };
    QString said;
    if (isPlainPath(there) && r.stream(there, taking, &said)) return !stopped(r, why);
    if (stopped(r, why)) return false;
    if (got > 0) {
        *why = q("Jellyfin's backup couldn't be read to its end.");
        return false;
    }
    // Only Jellyfin itself may read it, or root: through its container, or with sudo, a few megabytes at a time.
    const QString from = c ? (s.docker.cli.sudo ? q("sudo -n docker") : q("docker")) + q(" exec %1 dd").arg(shellQuote(c->id.isEmpty() ? c->name : c->id)) : q("sudo -n dd");
    constexpr int kPiece = 8;
    for (int n = 0;; n += kPiece) {
        QByteArray out;
        int code = 0;
        if (!r.look(q("%1 if=%2 bs=1048576 skip=%3 count=%4 2>/dev/null").arg(from, shellQuote(path)).arg(n).arg(kPiece), &out, &code, &said) || stopped(r, why) || (code != 0 && out.isEmpty())) {
            if (!stopped(r, why)) *why = q("Jellyfin's backup is in %1 on the server, but this user can't read it.").arg(path);
            return false;
        }
        if (!out.isEmpty() && !taking(out.constData(), out.size())) return false;
        if (out.size() < qint64(kPiece) * 1048576) break;
    }
    if (got == 0) *why = q("Jellyfin's backup isn't in %1 on this server.").arg(path);
    return got > 0;
}
}

bool copyFromJellyfin(const Reach& r, const Survey& s, const QString& path, const std::function<bool(const char*, qint64)>& take, QString* why)
{
    // (There may be two, and other programs have its name in theirs. The name of its backup has the time in it: only the right
    // one has that file.)
    bool began = false;
    why->clear();
    for (const QString& name : s.jellyfins) {
        const docker::Container* c = s.docker.container(name);
        if (!c) continue;
        if (copyJellyfinFrom(c, r, s, path, take, &began, why)) return true;
        if (began || stopped(r, why)) return false;
    }
    QString last;
    if (copyJellyfinFrom(nullptr, r, s, path, take, &began, &last)) return true;
    if (began || why->isEmpty() || stopped(r, &last)) *why = last;
    return false;
}

Made make(const Reach& r, const Job& j, const Progress& progress)
{
    Made m;
    const auto no = [&](const QString& why) {
        m.why = why;
        m.stopped = r.cancel && r.cancel();
        return m;
    };
    const auto say = [&](const char* text) { if (progress) progress(q(text), -1); };
    Writer w;
    Survey s = j.survey;
    if (!s.ok) {
        say("Looking for the files");
        s = survey(r, j.wanted);
        if (!s.ok) return no(s.why.isEmpty() ? q("The server didn't answer.") : s.why);
    }
    Snapshot now;
    QString why;
    if (!readFiles(r, s, j.wanted, &now, &why, progress)) return no(why);
    Manifest about = j.about;
    about.parts = j.wanted.parts;
    about.extra = j.wanted.extra;
    about.missed = now.manifest.missed + j.missed;
    QByteArray locked;
    if (j.wanted.parts.contains(kLocked)) {
        const QByteArray keys = packKeys(now);
        if (j.password.isEmpty()) about.missed << Missed{{}, kLocked, partName(kLocked), q("The backup password wasn't there. Set it again, and tick the box that keeps it.")};
        else if (!keys.isEmpty() && (locked = sealed::seal(keys, j.password, &why)).isEmpty()) return no(why);
    }
    qint64 needed = locked.size() + 1024 * 1024;
    for (const Copy& c : std::as_const(now.files)) needed += c.bytes.size();
    for (const auto& [f, bytes] : j.more) needed += bytes.size();
    if (const QString full = whyNoRoom(j.folder, needed); !full.isEmpty()) return no(full);
    if (now.files.isEmpty() && j.more.isEmpty() && j.jellyfin.isEmpty()) return no(about.missed.isEmpty() ? q("There is nothing to back up: none of these files are on the server.") : about.missed.first().why);

    if (!w.begin(j.folder, about, &why)) return no(why);
    const qsizetype all = now.files.size() + j.more.size();
    qsizetype n = 0;
    const auto add = [&](const File& f, const QByteArray& bytes) {
        if (r.cancel && r.cancel()) {
            why = q("Stopped.");
            return false;
        }
        ++n;
        if (progress) progress(q("Writing %1 of %2 files").arg(n).arg(all), double(n) / double(all));
        return w.add(f, bytes, &why);
    };
    for (const Copy& c : std::as_const(now.files))
        if (!add(c.file, c.bytes)) return no(why);
    for (const auto& [f, bytes] : j.more)
        if (!add(f, bytes)) return no(why);
    if (!locked.isEmpty()) {
        File f;
        f.path = q("Passwords and Keys/locked.packrat");
        f.name = partName(kLocked);
        f.part = kLocked;
        if (!w.add(f, locked, &why)) return no(why);
    }
    if (!j.jellyfin.isEmpty()) {
        File f;
        f.name = j.jellyfin.section(QRegularExpression(q("[/\\\\]")), -1);
        f.path = q("Jellyfin/") + f.name;
        f.part = kJellyfin;
        qint64 got = 0;
        bool here = true;                                         // (it's this PC's disk if not)
        const auto give = [&](const Writer::Take& take, QString* no) {
            return copyFromJellyfin(r, s, j.jellyfin, [&](const char* data, qint64 n) {
                got += n;
                if (progress) progress(q("Jellyfin's backup, %1").arg(fmt::size(got)), -1);
                return here = take(data, n);
            }, no);
        };
        // One that can't be read is said, and the rest is kept: a broken line or a full disk ends it all.
        if (!w.add(f, give, &why)) {
            if (!here || (r.lost && r.lost()) || (r.cancel && r.cancel())) return no(why);
            w.miss(Missed{{}, kJellyfin, partName(kJellyfin), why});
        }
    }
    say("Checking the backup");
    if (r.cancel && r.cancel()) return no(q("Stopped."));
    m.folder = w.finish(&why);
    if (m.folder.isEmpty()) return no(why);
    m.manifest = w.manifest();
    m.ok = true;
    return m;
}

// ---- Putting back ----

QList<Row> rows(const Manifest& then, const Snapshot& now)
{
    QList<Row> l;
    for (const Pair& p : compare(then, now.manifest).files) {
        if (p.state == State::Same || p.file().part == kNpm) continue;
        Row r;
        r.pair = p;
        if (p.state == State::New) {
            r.whyNot = q("It isn't in this backup. Nothing is deleted on the server, so it stays.");
        } else if (p.state == State::Unknown) {
            r.whyNot = p.why;
        } else if (!p.then.canGoBack()) {
            r.whyNot = q("It isn't a file of its own on the server. Show in Folder has what the backup keeps of it.");
        } else {
            r.possible = true;
            if (const Copy* c = now.at(p.then.path)) {
                r.seen = c->sumThere;
                r.hasPasswords = !c->whole.isEmpty();
                if (const auto text = textOf(c->whole.isEmpty() ? c->bytes : c->whole)) r.values = secrettext::Values(secrettext::kindOf(p.then.path), text->text);
            }
            for (int i = 0; i < int(p.then.left.size()); ++i)
                if (!r.values.of(p.then.left.at(i))) r.toType << i;
        }
        l << r;
    }
    std::stable_sort(l.begin(), l.end(), [](const Row& a, const Row& b) { return a.possible && !b.possible; });
    return l;
}

std::optional<QByteArray> contents(const Row& r, const QByteArray& inBackup, const QHash<int, QString>& typed, const QByteArray& whole, QString* why)
{
    const File& f = r.pair.then;
    if (f.left.isEmpty()) return inBackup;
    const auto text = textOf(inBackup);
    if (!text || secrettext::marks(text->text) != f.left.size()) {
        *why = q("%1 in the backup doesn't fit its list any more.").arg(f.name);
        return std::nullopt;
    }
    // From the locked part it comes back as it was, to the last letter. (It must be that very file.)
    if (!whole.isEmpty()) {
        const auto before = textOf(whole);
        if (before && before->bytes(secrettext::leaveOut(secrettext::kindOf(f.path), before->text).text) == inBackup) return whole;
    }
    QStringList written;
    for (int i = 0; i < int(f.left.size()); ++i) {
        const secrettext::Left& l = f.left.at(i);
        if (const auto v = r.values.of(l); v && !typed.contains(i)) {
            written << *v;
            continue;
        }
        QString no;
        const auto v = secrettext::write(typed.value(i), l, secrettext::kindOf(f.path), f.part == kDocker, &no);
        if (!v) {
            *why = q("%1 in %2: %3").arg(l.key, f.name, no);
            return std::nullopt;
        }
        written << *v;
    }
    const auto all = secrettext::putBack(text->text, written);
    if (!all) return std::nullopt;
    if (text->latin && QString::fromLatin1(all->toLatin1()) != *all) {
        *why = q("%1 isn't a UTF-8 file, so this password can't be written into it.").arg(f.name);
        return std::nullopt;
    }
    return text->bytes(*all);
}

Put putOf(const Row& r, const QByteArray& bytes)
{
    Put p;
    p.file = r.pair.then;
    p.bytes = bytes;
    p.seen = r.seen;
    p.file.real.clear();
    if (!r.seen.isEmpty()) {
        const File& now = r.pair.now;
        p.file.real = now.real;
        p.file.mode = now.mode;
        p.file.owner = now.owner;
        p.file.group = now.group;
        p.keepOld = r.hasPasswords;
    }
    return p;
}

QString putCommand(const Put& p, const QString& stage, const QString& id, const QString& old)
{
    const QString target = p.file.real.isEmpty() ? p.file.path : p.file.real;
    const QString folder = parentRemote(target), fresh = joinRemote(folder, q(".packrat-%1.part").arg(id));
    QString s = q("f=%1; d=%2; t=%3; n=%4; ").arg(shellQuote(target), shellQuote(folder), shellQuote(stage), shellQuote(fresh));
    s += q("w=%1; seen=%2; k=%3; m=%4; o=%5; g=%6; ")
             .arg(QString::fromLatin1(sumOf(p.bytes)), shellQuote(QString::fromLatin1(p.seen)), shellQuote(old), p.file.mode < 0 ? q("644") : QString::number(p.file.mode, 8),
                  shellQuote(p.file.owner), shellQuote(p.file.group));
    s += q("r=; made=; "
           "run() { if [ -n \"$r\" ]; then sudo -n \"$@\"; else \"$@\"; fi; }; "
           "sum() { run cat -- \"$1\" 2>/dev/null | sha256sum | cut -c1-64; }; "
           "there() { run test -e \"$1\" || run test -L \"$1\"; }; "
           // The half files made here, and nothing else.
           "out() { rm -f -- \"$t\"; [ -z \"$made\" ] || run rm -f -- \"$n\"; echo \"@@$1\"; exit 0; }; "
           "[ -d \"$d\" ] || mkdir -p -- \"$d\" 2>/dev/null || out folder; "
           "me=$(id -un); [ -n \"$o\" ] || o=$me; [ -n \"$g\" ] || g=$(id -gn); "
           "if [ \"$me\" != root ]; then { [ -w \"$d\" ] && { [ \"$o\" = \"$me\" ] || [ \"$o\" = \"$(id -u)\" ]; }; } || r=1; fi; "
           "[ -z \"$r\" ] || sudo -n true 2>/dev/null || out rights; "
           "umask 077; [ \"$(sha256sum < \"$t\" | cut -c1-64)\" = \"$w\" ] || out half; "
           "there \"$n\" && out half; made=1; run cp -- \"$t\" \"$n\" 2>/dev/null || out room; rm -f -- \"$t\"; "
           "[ \"$(sum \"$n\")\" = \"$w\" ] || out room; "
           "case $(run stat -c '%U:%G %u:%g' -- \"$n\") in \"$o:$g \"*|*\" $o:$g\") ;; *) run chown -- \"$o:$g\" \"$n\" 2>/dev/null || sudo -n chown -- \"$o:$g\" \"$n\" 2>/dev/null || out owner;; esac; "
           "run chmod \"$m\" \"$n\" || out owner; run sync -- \"$n\" 2>/dev/null; "
           "if [ -z \"$seen\" ]; then there \"$f\" && out changed; "
           // ln never writes over a file that came to be there meanwhile.
           "if run ln -- \"$n\" \"$f\" 2>/dev/null; then run rm -f -- \"$n\"; else there \"$f\" && out changed; run mv -n -- \"$n\" \"$f\" 2>/dev/null; there \"$n\" && out changed; fi; "
           "else [ \"$(sum \"$f\")\" = \"$seen\" ] || out changed; "
           "if [ -n \"$k\" ]; then there \"$k\" && out keep; run ln -- \"$f\" \"$k\" 2>/dev/null || run cp -p -- \"$f\" \"$k\" 2>/dev/null || out keep; fi; "
           "run mv -f -- \"$n\" \"$f\" 2>/dev/null || out room; fi; made=; "
           "[ \"$(sum \"$f\")\" = \"$w\" ] || out after; echo @@done");
    return q("sh -c %1").arg(shellQuote(s));
}

Outcome putBack(const Reach& r, const Put& p, const QString& id, const QDateTime& now)
{
    Outcome o;
    const QString name = p.file.name, stage = joinRemote(r.home, q(".packrat-%1.part").arg(id)), target = p.file.real.isEmpty() ? p.file.path : p.file.real;
    if (!isPlainPath(target) || !isPlainPath(stage)) {
        o.why = q("%1 has a name that can't be written from here.").arg(name);
        return o;
    }
    const QString old = p.keepOld && !p.seen.isEmpty() ? q("%1.before-restore-%2").arg(target, now.toString(q("yyyyMMdd-HHmmss"))) : QString();
    QString why;
    if (!r.writeNew(stage, p.bytes, &why)) {
        o.kind = r.lost && r.lost() ? Outcome::Lost : Outcome::Failed;
        o.why = o.kind == Outcome::Lost ? q("The connection broke before %1 was written: it is as it was.").arg(name) : q("%1 couldn't be sent to the server: %2").arg(name, why);
        // What came to be of it: a half file under a name only this one has.
        QByteArray out;
        int code = 0;
        QString ignored;
        if (o.kind != Outcome::Lost) r.change(q("rm -f -- %1").arg(shellQuote(stage)), &out, &code, &ignored);
        return o;
    }
    QByteArray out;
    int code = 0;
    const bool ran = r.change(putCommand(p, stage, id, old), &out, &code, &why);
    const QString said = QString::fromUtf8(out).section(q("@@"), -1).section(QLatin1Char('\n'), 0, 0).trimmed();
    if (said == QLatin1String("done")) {
        o.kind = Outcome::Written;
        o.old = old;
        return o;
    }
    if (!ran || !out.contains("@@")) {
        o.kind = r.lost && r.lost() ? Outcome::Lost : Outcome::Failed;
        o.why = o.kind == Outcome::Lost ? q("The connection broke while %1 was written. It is either as it was or as in the backup, never half of both.").arg(name)
                                        : q("%1 couldn't be written: %2").arg(name, why.isEmpty() ? q("the server gave no answer.") : why);
        return o;
    }
    if (said == QLatin1String("changed")) {
        o.kind = Outcome::Changed;
        o.why = p.seen.isEmpty() ? q("%1 is on the server again by now, so it was left as it is.").arg(name) : q("%1 was changed on the server in the meantime, so it was left as it is.").arg(name);
    } else if (said == QLatin1String("folder")) {
        o.why = q("The folder %1 isn't there any more, and this user can't make it.").arg(parentRemote(target));
    } else if (said == QLatin1String("rights")) {
        o.why = q("Only root may write %1. Sign in as a user who may use sudo without a password.").arg(name);
    } else if (said == QLatin1String("owner")) {
        o.why = q("%1 couldn't be given back to %2, so it was left as it is.").arg(name, p.file.owner);
    } else if (said == QLatin1String("keep")) {
        o.why = q("The older %1 couldn't be kept beside the new one, so it was left as it is.").arg(name);
    } else if (said == QLatin1String("after")) {
        o.why = q("%1 was written, but something else changed it at once. Look at it before you go on.").arg(name);
    } else {
        o.why = q("%1 couldn't be written whole: the server's disk may be full. It is as it was.").arg(name);
    }
    return o;
}

QList<docker::Stack> stacksOf(const QStringList& paths, const Manifest& then, const docker::Host& now)
{
    QList<docker::Stack> l;
    QStringList names;
    for (const QString& path : paths)
        if (const File* f = then.at(path); f && f->part == kDocker && !f->stack.isEmpty() && !names.contains(f->stack)) names << f->stack;
    for (const QString& name : std::as_const(names)) {
        if (const docker::Stack* s = now.stack(name); s && s->hasFile()) {
            l << *s;
            continue;
        }
        docker::Stack s;
        s.name = name;
        for (const File& f : then.files)
            if (f.stack == name && f.part == kDocker && secrettext::kindOf(f.path) == secrettext::Kind::Yaml) s.files << f.path;
        if (s.files.isEmpty()) continue;
        s.folder = parentRemote(s.files.first());
        l << s;
    }
    return l;
}

Restored restore(const Reach& r, const Restore& w, const Progress& progress)
{
    Restored d;
    const auto say = [&](const QString& text, double share = -1) { if (progress) progress(text, share); };
    say(q("Backing up how it is now"));
    d.before = make(r, w.before, [&](const QString& what, double) { say(q("Backing up how it is now, %1").arg(what)); });
    if (!d.before.ok) {
        d.problems << q("Nothing was changed: the backup of how it is now couldn't be made. %1").arg(d.before.why);
        return d;
    }
    for (const Put& p : w.files)
        if (!p.seen.isEmpty() && !d.before.manifest.at(p.file.path)) {
            d.problems << q("Nothing was changed: %1 as it is now couldn't be backed up first.").arg(p.file.name);
            return d;
        }
    int n = 0;
    for (const Put& p : w.files) {
        ++n;
        if (r.cancel && r.cancel()) {
            d.problems << q("It was stopped before %1 was written.").arg(p.file.name);
            break;
        }
        say(q("Writing %1").arg(p.file.name), double(n) / double(w.files.size() + 1));
        const Outcome o = putBack(r, p, q("%1-%2").arg(w.id).arg(n), w.now);
        if (o.kind == Outcome::Written) {
            d.written << p.file.path;
            if (!o.old.isEmpty()) d.kept << o.old;
            continue;
        }
        d.problems << o.why;
        if (o.kind == Outcome::Lost) {
            d.lost = true;
            if (n < int(w.files.size())) d.problems << q("The files after it weren't touched.");
            return d;
        }
    }
    // Docker looks at the files before anything is started with them.
    const Survey& s = w.before.survey;
    for (const docker::Stack& stack : w.stacks) {
        const bool written = std::any_of(w.files.cbegin(), w.files.cend(), [&](const Put& p) { return p.file.stack == stack.name && d.written.contains(p.file.path); });
        const bool all = std::all_of(w.files.cbegin(), w.files.cend(), [&](const Put& p) { return p.file.stack != stack.name || d.written.contains(p.file.path); });
        if (!written) continue;
        say(q("Checking %1").arg(stack.name));
        QByteArray out;
        int code = 0;
        QString why;
        if (!r.look(composeCheck(s.docker.cli, stack), &out, &code, &why)) {
            d.problems << q("The files of %1 couldn't be checked, so its containers were left as they are.").arg(stack.name);
            d.lost = r.lost && r.lost();
            if (d.lost) return d;
            continue;
        }
        if (code != 0) {
            d.problems << q("Docker Compose finds a mistake in the files of %1. Its containers were left as they are.").arg(stack.name);
            d.details += q("%1:\n%2\n").arg(stack.name, QString::fromUtf8(out).trimmed());
            continue;
        }
        if (!w.start) continue;
        if (!all) {
            d.problems << q("Not all files of %1 were written, so its containers were left as they are.").arg(stack.name);
            continue;
        }
        say(q("Starting %1").arg(stack.name));
        const docker::Stack* there = s.docker.stack(stack.name);
        out.clear();
        const bool ran = r.change(docker::stackCommand(s.docker.cli, stack, docker::StackDo::Start, {}, there ? s.docker.followersOf(*there) : docker::Followers{}), &out, &code, &why);
        if (ran && code == 0) {
            d.started << stack.name;
            continue;
        }
        d.problems << q("The containers of %1 couldn't be started. The Docker page shows them.").arg(stack.name);
        d.details += q("%1:\n%2\n").arg(stack.name, ran ? QString::fromUtf8(out).trimmed() : why);
        d.lost = r.lost && r.lost();
        if (d.lost) return d;
    }
    return d;
}

QString composeCheck(const docker::Cli& c, const docker::Stack& s)
{
    QString files;
    for (const QString& f : s.files) files += q(" -f ") + shellQuote(f);
    const QString folder = s.folder.isEmpty() ? parentRemote(s.file()) : s.folder;
    if (s.hasFile() && folder != parentRemote(s.file())) files += q(" --project-directory ") + shellQuote(folder);      // (as Docker.cpp's stackCommand)
    return q("sh -c %1").arg(shellQuote(q("PATH=$PATH:/usr/local/bin:/snap/bin; cd %1 2>/dev/null || cd /; %2 -p %3%4 config -q 2>&1").arg(shellQuote(folder), composeOf(c), shellQuote(s.name), files)));
}

}  // namespace core::backup
