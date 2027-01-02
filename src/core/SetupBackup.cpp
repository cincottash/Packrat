#include "SetupBackup.h"

#include "Format.h"
#include "Library.h"
#include "SyncDisk.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QThread>

#include <algorithm>
#include <vector>

#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

namespace core::backup {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

constexpr int kVersion = 1;
const QLatin1String kKind("packrat-set-up-backup"), kHalf(".part");
qint64 g_fullAfter = -1;                                     // tests: the disk is full after so many bytes

const char* styleKey(secrettext::Style s)
{
    switch (s) {
    case secrettext::Style::Plain: return "plain";
    case secrettext::Style::Double: return "double";
    case secrettext::Style::Single: return "single";
    case secrettext::Style::Block: return "block";
    case secrettext::Style::Item: return "item";
    case secrettext::Style::Inline: return "inline";
    }
    return "plain";
}
secrettext::Style styleOf(const QString& key)
{
    for (const auto s : {secrettext::Style::Double, secrettext::Style::Single, secrettext::Style::Block, secrettext::Style::Item, secrettext::Style::Inline})
        if (key == QLatin1String(styleKey(s))) return s;
    return secrettext::Style::Plain;
}

QString isoOf(const QDateTime& t) { return t.isValid() ? t.toUTC().toString(Qt::ISODate) : QString(); }
QDateTime timeOf(const QJsonValue& v)
{
    const QDateTime t = QDateTime::fromString(v.toString(), Qt::ISODate);
    return t.isValid() ? t.toLocalTime() : QDateTime();
}

QJsonArray arrayOf(const QStringList& l)
{
    QJsonArray a;
    for (const QString& s : l) a << s;
    return a;
}
QStringList listOf(const QJsonValue& v)
{
    QStringList l;
    for (const QJsonValue& one : v.toArray()) l << one.toString();
    return l;
}

// A path inside of the backup's folder, and nowhere else.
bool staysInside(const QString& file)
{
    if (file.isEmpty() || file.contains(QLatin1Char('\\')) || file.contains(QLatin1Char(':')) || file.contains(QChar(0)) || file == kManifest) return false;
    const QStringList parts = file.split(QLatin1Char('/'));
    return std::none_of(parts.cbegin(), parts.cend(), [](const QString& p) { return p.isEmpty() || p == QLatin1String(".") || p == QLatin1String(".."); });
}

bool isHash(const QByteArray& s)
{
    return s.size() == 64 && std::all_of(s.cbegin(), s.cend(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// All of it on the disk itself, or false.
bool settle(QFile& f)
{
    if (!f.flush()) return false;
#ifdef Q_OS_WIN
    return _commit(f.handle()) == 0;
#else
    return fsync(f.handle()) == 0;
#endif
}

std::optional<Manifest> manifestIn(const QString& folder)
{
    QFile f(folder + QLatin1Char('/') + kManifest);
    if (f.size() > 64 * 1024 * 1024 || !f.open(QIODevice::ReadOnly)) return std::nullopt;
    return Manifest::fromJson(f.readAll());
}

const QRegularExpression& nameOfOurs()
{
    static const QRegularExpression re(QStringLiteral(R"(^\d{4}-\d\d-\d\d \d\d-\d\d-\d\d(?: \d+)?$)"));
    return re;
}

const QLocale& words()                                       // in English, as everything else
{
    static const QLocale en(QLocale::English, QLocale::UnitedStates);
    return en;
}

}  // namespace

QStringList allParts() { return {kDocker, kNpm, kJellyfin, kMore, kPackrat, kLocked}; }

QString partName(const QString& part)
{
    if (part == kDocker) return q("Docker Compose Files");
    if (part == kNpm) return q("Nginx Proxy Manager");
    if (part == kJellyfin) return q("Jellyfin");
    if (part == kMore) return q("More Files on the Server");
    if (part == kPackrat) return q("Packrat's Settings");
    if (part == kLocked) return q("Passwords and Keys");
    return part;
}

bool isOfServer(const QString& part) { return part == kDocker || part == kMore; }

const File* Manifest::at(const QString& path) const
{
    const auto it = std::find_if(files.cbegin(), files.cend(), [&](const File& f) { return f.path == path; });
    return it == files.cend() ? nullptr : &*it;
}

qint64 Manifest::size() const
{
    qint64 n = 0;
    for (const File& f : files) n += f.size;
    return n;
}

bool Manifest::lacksPart() const
{
    return std::any_of(missed.cbegin(), missed.cend(), [](const Missed& m) { return m.path.isEmpty(); });
}

QByteArray Manifest::toJson() const
{
    QJsonArray fs, ms;
    for (const File& f : files) {
        QJsonObject o{{q("path"), f.path}, {q("file"), f.file}, {q("part"), f.part}, {q("name"), f.name}, {q("size"), f.size}, {q("sha256"), QString::fromLatin1(f.sum)}};
        if (f.mode >= 0) o[q("mode")] = q("0%1").arg(f.mode, 3, 8, QLatin1Char('0'));
        if (!f.owner.isEmpty()) o[q("owner")] = f.owner;
        if (!f.group.isEmpty()) o[q("group")] = f.group;
        if (f.changed.isValid()) o[q("changed")] = isoOf(f.changed);
        if (!f.real.isEmpty()) o[q("real")] = f.real;
        if (!f.stack.isEmpty()) o[q("stack")] = f.stack;
        if (!f.left.isEmpty()) {
            QJsonArray l;
            for (const secrettext::Left& one : f.left) l << QJsonObject{{q("name"), one.key}, {q("n"), one.n}, {q("written"), q(styleKey(one.style))}};
            o[q("left_out")] = l;
        }
        fs << o;
    }
    for (const Missed& m : missed) ms << QJsonObject{{q("path"), m.path}, {q("part"), m.part}, {q("name"), m.name}, {q("why"), m.why}};
    QJsonObject o{{q("kind"), kKind}, {q("version"), kVersion}, {q("server"), server}, {q("made"), isoOf(made)}, {q("how"), how}, {q("parts"), arrayOf(parts)}, {q("files"), fs}};
    if (!extra.isEmpty()) o[q("added")] = arrayOf(extra);
    if (!ms.isEmpty()) o[q("missed")] = ms;
    if (!finished) o[q("unfinished")] = true;
    return QJsonDocument(o).toJson();
}

std::optional<Manifest> Manifest::fromJson(const QByteArray& json)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (o.value(q("kind")).toString() != kKind || o.value(q("version")).toInt() < 1 || o.value(q("version")).toInt() > kVersion) return std::nullopt;
    Manifest m;
    m.server = o.value(q("server")).toString();
    m.made = timeOf(o.value(q("made")));
    m.how = o.value(q("how")).toString();
    m.parts = listOf(o.value(q("parts")));
    m.extra = listOf(o.value(q("added")));
    m.finished = !o.value(q("unfinished")).toBool();
    if (!m.made.isValid()) return std::nullopt;
    QSet<QString> places;
    for (const QJsonValue& v : o.value(q("files")).toArray()) {
        const QJsonObject e = v.toObject();
        File f;
        f.path = e.value(q("path")).toString();
        f.file = e.value(q("file")).toString();
        f.part = e.value(q("part")).toString();
        f.name = e.value(q("name")).toString();
        f.size = e.value(q("size")).toInteger(-1);
        f.sum = e.value(q("sha256")).toString().toLatin1();
        if (const QString mode = e.value(q("mode")).toString(); !mode.isEmpty()) {
            bool ok = false;
            f.mode = mode.toInt(&ok, 8);
            if (!ok || f.mode < 0 || f.mode > 07777) return std::nullopt;
        }
        f.owner = e.value(q("owner")).toString();
        f.group = e.value(q("group")).toString();
        f.changed = timeOf(e.value(q("changed")));
        f.real = e.value(q("real")).toString();
        f.stack = e.value(q("stack")).toString();
        for (const QJsonValue& l : e.value(q("left_out")).toArray()) {
            const QJsonObject one = l.toObject();
            f.left << secrettext::Left{one.value(q("name")).toString(), one.value(q("n")).toInt(), styleOf(one.value(q("written")).toString())};
        }
        if (f.path.isEmpty() || f.size < 0 || !isHash(f.sum) || !staysInside(f.file) || places.contains(f.file.toLower())) return std::nullopt;
        places.insert(f.file.toLower());
        if (f.name.isEmpty()) f.name = f.path.section(QLatin1Char('/'), -1);
        m.files << f;
    }
    for (const QJsonValue& v : o.value(q("missed")).toArray()) {
        const QJsonObject e = v.toObject();
        m.missed << Missed{e.value(q("path")).toString(), e.value(q("part")).toString(), e.value(q("name")).toString(), e.value(q("why")).toString()};
    }
    return m;
}

QString placeFor(const QString& path, const QString& folder, QSet<QString>* taken)
{
    static const QSet<QString> devices{q("con"), q("prn"), q("aux"), q("nul"), q("com1"), q("com2"), q("com3"), q("com4"), q("com5"), q("com6"), q("com7"), q("com8"), q("com9"),
                                       q("lpt1"), q("lpt2"), q("lpt3"), q("lpt4"), q("lpt5"), q("lpt6"), q("lpt7"), q("lpt8"), q("lpt9")};
    const auto coded = [](QChar c) { return q("%") + QString::number(c.unicode(), 16).toUpper().rightJustified(2, QLatin1Char('0')); };
    QStringList out{folder};
    for (const QString& part : path.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        QString s;
        for (qsizetype i = 0; i < part.size(); ++i) {
            const QChar c = part.at(i);
            const bool end = i == part.size() - 1 && (c == QLatin1Char('.') || c == QLatin1Char(' '));
            s += c < QLatin1Char(' ') || end || QStringLiteral("<>:\"|?*\\%").contains(c) ? coded(c) : QString(c);
        }
        if (devices.contains(part.section(QLatin1Char('.'), 0, 0).toLower())) s = coded(part.at(0)) + s.mid(1);
        if (s.size() > 120) s = s.left(80) + QLatin1Char('~') + QString::fromLatin1(QCryptographicHash::hash(part.toUtf8(), QCryptographicHash::Sha256).toHex().left(16)) + s.right(20);
        out << s;
    }
    // Two names that are one for Windows ("Compose.yml" and "compose.yml").
    const QString first = out.join(QLatin1Char('/'));
    QString place = first;
    for (int n = 2; taken->contains(place.toLower()); ++n) place = first + q("~%1").arg(n);
    taken->insert(place.toLower());
    return place;
}

// ---- Writing one ----

QString whyNoRoom(const QString& folder, qint64 needed)
{
    const QStorageInfo drive(folder);
    const qint64 room = g_fullAfter >= 0 ? g_fullAfter : drive.isValid() ? drive.bytesAvailable() : -1;
    if (room < 0 || room >= needed) return {};
    return q("There isn't enough room in %1: it needs %2, and %3 are free.").arg(QDir::toNativeSeparators(folder), fmt::size(needed), fmt::size(room));
}

void setFullAfter(qint64 bytes) { g_fullAfter = bytes; }

static bool put(QFile& f, const char* data, qint64 size, QString* why)
{
    const bool full = g_fullAfter >= 0 && size > g_fullAfter;
    if (!full && g_fullAfter >= 0) g_fullAfter -= size;
    if (!full && f.write(data, size) == size) return true;
    const QStorageInfo drive(QFileInfo(f.fileName()).absolutePath());
    const bool noRoom = full || f.error() == QFileDevice::ResourceError || (drive.isValid() && drive.bytesAvailable() < size + 65536);
    *why = noRoom ? q("The disk with the backup folder is full.") : q("The backup couldn't be written: %1.").arg(f.errorString());
    return false;
}

Writer::~Writer()
{
    if (m_part.isEmpty()) return;
    // Only what was written here a moment ago, file by file: whatever else came to be in there stays, and its folders too.
    for (const QString& f : std::as_const(m_written)) QFile::remove(f);
    for (auto it = m_made.crbegin(); it != m_made.crend(); ++it) QDir().rmdir(*it);
}

bool Writer::begin(const QString& folder, const Manifest& about, QString* why)
{
    m_about = about;
    m_about.finished = false;
    m_folder = QDir::cleanPath(folder);
    if (folder.isEmpty() || !QFileInfo(m_folder).isAbsolute()) {
        *why = q("There is no folder for the backups yet.");
        return false;
    }
    // The chosen folder itself isn't made anew: when it's gone, its drive usually isn't connected.
    if (!QFileInfo(m_folder).isDir()) {
        *why = q("The folder %1 isn't there. If it's on another drive, connect that first.").arg(QDir::toNativeSeparators(m_folder));
        return false;
    }
    const QString day = m_about.made.toLocalTime().toString(q("yyyy-MM-dd HH-mm-ss"));
    m_name = day;
    for (int n = 2; QFileInfo::exists(m_folder + QLatin1Char('/') + m_name) || QFileInfo::exists(m_folder + QLatin1Char('/') + m_name + kHalf); ++n) m_name = q("%1 %2").arg(day).arg(n);
    const QString part = m_folder + QLatin1Char('/') + m_name + kHalf;
    if (!QDir().mkdir(part)) {
        *why = q("Nothing can be written into %1.").arg(QDir::toNativeSeparators(m_folder));
        return false;
    }
    m_part = part;
    m_made << part;
    // What the folder is stands in it from the start: one that is left half by a crash can be told from somebody's files.
    QFile f(m_part + QLatin1Char('/') + kManifest);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        *why = q("Nothing can be written into %1.").arg(QDir::toNativeSeparators(m_folder));
        return false;
    }
    m_written << f.fileName();
    const QByteArray json = m_about.toJson();
    return put(f, json.constData(), json.size(), why);
}

bool Writer::open(File* f, QString* full, QString* why)
{
    const QString folder = f->part == kDocker || f->part == kMore || f->path.startsWith(QLatin1Char('/')) ? q("Server") : QString();
    f->file = placeFor(f->path, folder, &m_taken);
    if (f->file.startsWith(QLatin1Char('/'))) f->file.remove(0, 1);
    *full = m_part + QLatin1Char('/') + f->file;
    QStringList missing;
    for (QString dir = QFileInfo(*full).path(); !QFileInfo(dir).isDir() && dir.size() > m_part.size(); dir = QFileInfo(dir).path()) missing.prepend(dir);
    for (const QString& dir : std::as_const(missing)) {
        if (!QDir().mkdir(dir)) {
            *why = q("A folder couldn't be made in %1.").arg(QDir::toNativeSeparators(m_folder));
            return false;
        }
        m_made << dir;
    }
    return true;
}

bool Writer::add(File f, const QByteArray& bytes, QString* why)
{
    return add(std::move(f), [&bytes](const Take& take, QString*) { return take(bytes.constData(), bytes.size()); }, why);
}

bool Writer::add(File f, const std::function<bool(const Take&, QString*)>& give, QString* why)
{
    QString full;
    if (m_part.isEmpty() || !open(&f, &full, why)) return false;
    QFile out(full);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        *why = q("%1 couldn't be written: %2.").arg(f.name, out.errorString());
        return false;
    }
    m_written << full;
    QCryptographicHash sum(QCryptographicHash::Sha256);
    f.size = 0;
    QString bad;
    const bool ok = give([&](const char* data, qint64 size) {
        if (!put(out, data, size, &bad)) return false;
        sum.addData(QByteArrayView(data, size));
        f.size += size;
        return true;
    }, why);
    if (!bad.isEmpty()) *why = bad;
    if (!ok || !bad.isEmpty()) {
        out.close();
        if (QFile::remove(full)) m_written.removeLast();          // the half of it, made just now: the backup can go on without it
        return false;
    }
    if (!settle(out)) {
        *why = q("The disk with the backup folder is full, or it doesn't answer.");
        return false;
    }
    f.sum = sum.result().toHex();
    m_about.files << f;
    return true;
}

QString Writer::finish(QString* why)
{
    if (m_part.isEmpty()) return {};
    m_about.finished = true;
    const QByteArray json = m_about.toJson();
    QFile f(m_part + QLatin1Char('/') + kManifest);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *why = q("The backup couldn't be written: %1.").arg(f.errorString());
        return {};
    }
    if (!put(f, json.constData(), json.size(), why)) return {};
    if (!settle(f)) {
        *why = q("The disk with the backup folder is full, or it doesn't answer.");
        return {};
    }
    f.close();
    // Read back as anybody will later.
    Backup b;
    b.folder = m_part;
    const auto m = manifestIn(m_part);
    if (!m || m->files.size() != m_about.files.size()) {
        *why = q("The backup isn't on the disk as it was written.");
        return {};
    }
    b.manifest = *m;
    if (const Check c = check(b); !c.good()) {
        *why = q("The backup isn't on the disk as it was written: %1").arg(c.text());
        return {};
    }
    const QString whole = m_folder + QLatin1Char('/') + m_name;
    // (A virus scanner may have one of the new files open for a moment.)
    for (int n = 0; n < 20; ++n) {
        if (QDir().rename(m_part, whole)) {
            m_part.clear();
            return whole;
        }
        QThread::msleep(100);
    }
    *why = q("The finished backup couldn't get its name. Another program may have one of its files open.");
    return {};
}

// ---- Those that are there ----

QList<Backup> list(const QString& folder)
{
    QList<Backup> l;
    if (folder.isEmpty()) return l;
    const QString root = QDir::cleanPath(folder);
    for (const QFileInfo& i : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (!nameOfOurs().match(i.fileName()).hasMatch() || i.isJunction()) continue;
        const auto m = manifestIn(i.filePath());
        if (!m || !m->finished) continue;
        Backup b;
        b.folder = root + QLatin1Char('/') + i.fileName();
        b.manifest = *m;
        for (const File& f : m->files) {
            const QFileInfo is(b.folder + QLatin1Char('/') + f.file);
            if (!is.isFile() || is.size() != f.size) b.good = false;
        }
        l << b;
    }
    std::stable_sort(l.begin(), l.end(), [](const Backup& a, const Backup& b) { return a.manifest.made > b.manifest.made; });
    return l;
}

QStringList halfOnes(const QString& folder)
{
    QStringList l;
    if (folder.isEmpty()) return l;
    const QString root = QDir::cleanPath(folder);
    for (const QFileInfo& i : QDir(root).entryInfoList({q("*.part")}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (!nameOfOurs().match(i.fileName().chopped(kHalf.size())).hasMatch() || i.isJunction()) continue;
        if (manifestIn(i.filePath())) l << root + QLatin1Char('/') + i.fileName();
    }
    return l;
}

QString Check::text() const
{
    if (good()) return fine == 1 ? q("Its file is as it was written.") : q("All %1 files are as they were written.").arg(fmt::count(fine));
    const auto say = [](const QStringList& l, const QString& one, const QString& many) {
        if (l.isEmpty()) return QString();
        return l.size() == 1 ? one.arg(l.first()) : l.size() == 2 ? many.arg(l.at(0) + q(" and ") + l.at(1)) : many.arg(q("%1 and %2 more").arg(l.first(), fmt::count(l.size() - 1)));
    };
    QStringList l{say(damaged, q("%1 is damaged."), q("%1 are damaged.")), say(missing, q("%1 is missing."), q("%1 are missing."))};
    l.removeAll(QString());
    return l.join(QLatin1Char(' '));
}

Check check(const Backup& b, const std::function<bool()>& cancel)
{
    Check c;
    for (const File& f : b.manifest.files) {
        if (cancel && cancel()) break;
        QFile in(b.folder + QLatin1Char('/') + f.file);
        if (!in.exists()) {
            c.missing << f.name;
            continue;
        }
        QCryptographicHash sum(QCryptographicHash::Sha256);
        if (in.size() != f.size || !in.open(QIODevice::ReadOnly) || !sum.addData(&in) || sum.result().toHex() != f.sum) c.damaged << f.name;
        else ++c.fine;
    }
    return c;
}

QByteArray read(const Backup& b, const File& f, QString* why)
{
    QFile in(b.folder + QLatin1Char('/') + f.file);
    if (!in.open(QIODevice::ReadOnly)) {
        if (why) *why = q("%1 isn't in the backup any more.").arg(f.name);
        return {};
    }
    const QByteArray bytes = in.readAll();
    if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != f.sum) {
        if (why) *why = q("%1 is damaged in the backup: it isn't as it was written.").arg(f.name);
        return {};
    }
    return bytes;
}

QList<Backup> tooOld(const QList<Backup>& all, const QString& server, int keep)
{
    QList<Backup> own, old;
    if (keep <= 0) return old;
    for (const Backup& b : all)
        if (b.ofItself() && b.manifest.server == server && b.manifest.finished) own << b;
    std::stable_sort(own.begin(), own.end(), [](const Backup& a, const Backup& b) { return a.manifest.made > b.manifest.made; });
    // Counted are the good ones: a damaged one takes no other's place, and only goes when it is older than all that stay.
    int good = 0;
    for (const Backup& b : std::as_const(own)) {
        if (good >= keep) old << b;
        else if (b.good && !b.manifest.lacksPart()) ++good;
    }
    return old;
}

qint64 sizeOnDisk(const QString& folder)
{
    qint64 n = 0;
    for (QDirIterator it(folder, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories); it.hasNext();) n += it.nextFileInfo().size();
    return n;
}

bool putAway(const QString& folder, qint64 before, QString* why)
{
    const auto stays = [why](const QString& text) {
        if (why) *why = text;
        return false;
    };
    const QFileInfo is(folder);
    const auto m = manifestIn(folder);
    if (!is.isDir() || is.isSymLink() || is.isJunction() || !m) return stays(q("This isn't a backup any more."));
    QSet<QString> own{QString(kManifest).toLower(), q("desktop.ini"), q("thumbs.db"), q(".ds_store")};
    for (const File& f : m->files) own.insert(f.file.toLower());
    // Half of one doesn't list its files yet, but they are only ever in these folders.
    const bool half = !m->finished && folder.endsWith(kHalf);
    qint64 size = 0;
    const QDir root(folder);
    for (QDirIterator it(folder, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories); it.hasNext();) {
        const QFileInfo i = it.nextFileInfo();
        if (i.isSymLink() || i.isJunction()) return stays(q("There is a link in its folder that isn't Packrat's."));
        if (!i.isFile()) continue;
        const QString file = root.relativeFilePath(i.filePath());
        static const QStringList places{q("server/"), q("nginx proxy manager/"), q("jellyfin/"), q("packrat/"), q("passwords and keys/")};
        const bool ours = own.contains(file.toLower()) || (half && std::any_of(places.cbegin(), places.cend(), [&](const QString& p) { return file.toLower().startsWith(p); }));
        if (!ours) return stays(q("There is a file in its folder that isn't Packrat's: %1.").arg(i.fileName()));
        size += i.size();
    }
    // One that can't take it isn't asked: Windows would delete it for good.
    const qint64 room = sync::binRoom()(folder);
    if (room == 0) return stays(q("This drive has no Recycle Bin."));
    if (room > 0 && before + size > room) return stays(q("It's too big for the Recycle Bin."));
    if (!remover()(folder, false) || QFileInfo::exists(folder)) return stays(q("It couldn't be moved to the Recycle Bin."));
    return true;
}

// ---- When ----

When whenOf(const QString& key, const Repeat& custom)
{
    static const QRegularExpression re(QStringLiteral(R"(^([0-7])@(\d\d:\d\d)$)"));
    When w;
    if (key == q("custom")) {
        w.often = custom;
        return w;
    }
    const auto m = re.match(key);
    const QTime t = QTime::fromString(m.captured(2), q("HH:mm"));
    if (!m.hasMatch() || !t.isValid()) return w;
    w.day = m.captured(1).toInt();
    w.at = t;
    return w;
}

QString keyOf(const When& w) { return w.isCustom() ? q("custom") : w.byHand() ? q("hand") : q("%1@%2").arg(w.day).arg(w.at.toString(q("HH:mm"))); }

QString textOf(const When& w)
{
    if (w.byHand()) return q("Manually");
    if (w.isCustom()) return w.often.label();
    return q("Every %1 at %2").arg(w.day == 0 ? q("Day") : words().dayName(w.day), QLocale::system().toString(w.at, QLocale::ShortFormat));
}

QDateTime nextAfter(const When& w, const QDateTime& t)
{
    if (w.byHand() || !t.isValid()) return {};
    const QDateTime from = t.toLocalTime();
    if (w.isCustom()) return w.often.next(from);
    for (int n = 0; n <= 8; ++n) {
        const QDate day = from.date().addDays(n);
        if (w.day != 0 && day.dayOfWeek() != w.day) continue;
        // (A time the clocks skip in spring is moved on by Qt, not left out.)
        if (const QDateTime at(day, w.at); at.isValid() && at > from) return at;
    }
    return {};
}

bool isDue(const When& w, const QDateTime& since, const QDateTime& last, const QDateTime& now)
{
    if (w.byHand() || !now.isValid()) return false;
    if (!since.isValid() && !last.isValid()) return false;
    // This computer's clock was wrong once: what lies far in the future doesn't count, or nothing would run for years.
    QDateTime from;
    for (const QDateTime& t : {since, last})
        if (t.isValid() && t <= now.addDays(1) && (!from.isValid() || t > from)) from = t;
    if (!from.isValid()) from = now.addDays(-8);
    const QDateTime next = nextAfter(w, from);
    return next.isValid() && next <= now;
}

// ---- One against another ----

QString Against::chosenText() const
{
    QStringList l;
    if (more) l << fmt::countOf(more, q("more file"), q("more files"));
    if (fewer) l << fmt::countOf(fewer, q("file fewer"), q("files fewer"));
    return l.join(q(", "));
}

QString Against::text() const
{
    QStringList l;
    if (changed) l << q("%1 changed").arg(fmt::count(changed));
    if (added) l << q("%1 new").arg(fmt::count(added));
    if (gone) l << q("%1 gone").arg(fmt::count(gone));
    if (unknown) l << q("%1 can't be read").arg(fmt::count(unknown));
    const QString chosen = chosenText();
    if (l.isEmpty()) return (same ? q("Nothing changed") : q("No files to compare")) + (chosen.isEmpty() ? QString() : q(", ") + chosen);
    if (!chosen.isEmpty()) l << chosen;
    if (same) l << q("%1 the same").arg(fmt::count(same));
    return l.join(q(", "));
}

QString Against::shortText() const
{
    const int kinds = (changed > 0) + (added > 0) + (gone > 0) + (unknown > 0);
    const QString chosen = chosenText();
    if (kinds == 0) return q("Nothing changed") + (chosen.isEmpty() ? QString() : q(", ") + chosen);
    if (kinds == 1 && chosen.isEmpty()) {
        const int n = changed + added + gone + unknown;
        return fmt::countOf(n, q("file"), q("files")) + (changed ? q(" changed") : added ? q(" new") : gone ? q(" gone") : q(" not readable"));
    }
    QStringList l;
    if (added) l << q("%1 new").arg(fmt::count(added));
    if (gone) l << q("%1 gone").arg(fmt::count(gone));
    if (changed) l << q("%1 changed").arg(fmt::count(changed));
    if (unknown) l << q("%1 not readable").arg(fmt::count(unknown));
    if (!chosen.isEmpty()) l << chosen;
    return l.join(q(", "));
}

Against compare(const Manifest& then, const Manifest& now)
{
    Against a;
    const auto counts = [](const File& f) { return f.part == kDocker || f.part == kNpm || f.part == kMore; };
    const auto missedIn = [](const Manifest& m, const File& f) -> const Missed* {
        const auto it = std::find_if(m.missed.cbegin(), m.missed.cend(), [&](const Missed& x) { return x.path == f.path || (x.path.isEmpty() && x.part == f.part); });
        return it == m.missed.cend() ? nullptr : &*it;
    };
    QHash<QString, const File*> have;
    for (const File& f : now.files) have.insert(f.path, &f);
    QSet<QString> before;
    QList<Pair> changed, added, gone, unknown, same;
    for (const File& f : then.files) {
        if (!counts(f)) continue;
        before.insert(f.path);
        Pair p;
        p.then = f;
        if (const File* n = have.value(f.path)) {
            p.now = *n;
            p.state = n->sum == f.sum && n->size == f.size ? State::Same : State::Changed;
            (p.state == State::Same ? same : changed) << p;
        } else if (const Missed* m = missedIn(now, f)) {
            p.state = State::Unknown;
            p.why = m->why;
            unknown << p;
        } else if (now.parts.contains(f.part) && (!then.extra.contains(f.path) || now.extra.contains(f.path))) {
            p.state = State::Gone;
            gone << p;
        } else if (now.parts.contains(f.part)) {
            ++a.fewer;                                       // it isn't asked for any more
        }
    }
    for (const File& f : now.files) {
        if (!counts(f) || before.contains(f.path) || !then.parts.contains(f.part) || missedIn(then, f)) continue;
        if (now.extra.contains(f.path) && !then.extra.contains(f.path)) {
            ++a.more;
            continue;
        }
        Pair p;
        p.now = f;
        p.state = State::New;
        added << p;
    }
    a.changed = int(changed.size());
    a.added = int(added.size());
    a.gone = int(gone.size());
    a.unknown = int(unknown.size());
    a.same = int(same.size());
    a.files = changed + added + gone + unknown + same;
    return a;
}

Lines differences(const QString& then, const QString& now, int around)
{
    Lines result;
    if (then == now) return result;
    const auto split = [](QString t) {
        t.replace(QLatin1String("\r\n"), QLatin1String("\n"));
        QStringList l = t.split(QLatin1Char('\n'));
        if (l.last().isEmpty()) l.removeLast();
        return l;
    };
    const QStringList a = split(then), b = split(now);
    if (a == b) {
        result.onlyEnds = true;
        return result;
    }
    qsizetype head = 0, tail = 0;
    while (head < a.size() && head < b.size() && a.at(head) == b.at(head)) ++head;
    while (tail < a.size() - head && tail < b.size() - head && a.at(a.size() - 1 - tail) == b.at(b.size() - 1 - tail)) ++tail;
    const int n = int(a.size() - head - tail), m = int(b.size() - head - tail);

    // Myers' way: the fewest lines out and in that make one of the other. keepA, keepB: the lines both have.
    std::vector<bool> keepA(size_t(n), false), keepB(size_t(m), false);
    constexpr int kMost = 1500;
    const int most = qMin(n + m, kMost);
    std::vector<std::vector<int>> trail;
    std::vector<int> v(size_t(2 * most + 3), 0);
    const auto at = [most](int k) { return size_t(k + most + 1); };
    int found = -1;
    for (int d = 0; d <= most && found < 0; ++d) {
        trail.emplace_back(v.begin() + ptrdiff_t(at(-d)) - 1, v.begin() + ptrdiff_t(at(d)) + 2);
        for (int k = -d; k <= d; k += 2) {
            int x = k == -d || (k != d && v[at(k - 1)] < v[at(k + 1)]) ? v[at(k + 1)] : v[at(k - 1)] + 1;
            while (x < n && x - k < m && x - k >= 0 && a.at(head + x) == b.at(head + x - k)) ++x;
            v[at(k)] = x;
            if (x >= n && x - k >= m) {
                found = d;
                break;
            }
        }
    }
    if (found < 0) result.tooMuch = true;                    // the whole middle is shown as replaced
    for (int d = found, x = n, y = m; d > 0; --d) {
        const std::vector<int>& was = trail[size_t(d)];
        const auto then_ = [&](int k) { return was[size_t(k + d + 1)]; };
        const int k = x - y, from = k == -d || (k != d && then_(k - 1) < then_(k + 1)) ? k + 1 : k - 1;
        const int px = then_(from), py = px - from;
        while (x > px && y > py) {
            --x;
            --y;
            keepA[size_t(x)] = keepB[size_t(y)] = true;
        }
        x = px;
        y = py;
        if (d == 1)
            while (x > 0 && y > 0) {
                --x;
                --y;
                keepA[size_t(x)] = keepB[size_t(y)] = true;
            }
    }

    QList<Line> all;
    qsizetype i = 0, j = 0;
    const auto keptA = [&](qsizetype x) { return x < head || x >= a.size() - tail || keepA[size_t(x - head)]; };
    const auto keptB = [&](qsizetype y) { return y < head || y >= b.size() - tail || keepB[size_t(y - head)]; };
    while (i < a.size() || j < b.size()) {
        const qsizetype i0 = i, j0 = j;
        while (i < a.size() && !keptA(i)) all << Line{Line::Then, int(i + 1), a.at(i)}, ++i;
        while (j < b.size() && !keptB(j)) all << Line{Line::Now, int(j + 1), b.at(j)}, ++j;
        result.different += int(std::max(i - i0, j - j0));          // a line that was changed is one, not two
        while (i < a.size() && j < b.size() && keptA(i) && keptB(j)) all << Line{Line::Same, int(j + 1), b.at(j)}, ++i, ++j;
    }
    // Only what's near a difference.
    std::vector<bool> near(size_t(all.size()), false);
    for (qsizetype x = 0; x < all.size(); ++x)
        if (all.at(x).kind != Line::Same)
            for (qsizetype y = qMax<qsizetype>(0, x - around); y <= qMin(all.size() - 1, x + around); ++y) near[size_t(y)] = true;
    for (qsizetype x = 0; x < all.size(); ++x) {
        if (near[size_t(x)]) result.lines << all.at(x);
        else if (!result.lines.isEmpty() && result.lines.last().kind != Line::Gap) result.lines << Line{Line::Gap, 0, {}};
    }
    if (!result.lines.isEmpty() && result.lines.last().kind == Line::Gap) result.lines.removeLast();
    return result;
}

QString dayText(const QDateTime& t, const QDateTime& now)
{
    const QDate d = t.toLocalTime().date(), today = (now.isValid() ? now : QDateTime::currentDateTime()).toLocalTime().date();
    // (several may be of today: those before a restore)
    if (d == today) return q("%1 at %2").arg(words().toString(d, q("MMMM d")), QLocale::system().toString(t.toLocalTime().time(), QLocale::ShortFormat));
    return words().toString(d, d.year() == today.year() || d.daysTo(today) < 60 ? q("MMMM d") : q("MMMM d, yyyy"));
}

QString momentText(const QDateTime& t, const QDateTime& now)
{
    const QString day = dayText(t, now), time = q(" at ") + QLocale::system().toString(t.toLocalTime().time(), QLocale::ShortFormat);
    return q("%1, %2").arg(words().toString(t.toLocalTime().date(), q("dddd")), day.endsWith(time) ? day : day + time);
}

QString howText(const QString& how)
{
    if (how == QLatin1String("itself")) return q("Automatically");
    if (how == QLatin1String("before")) return q("Before a Restore");
    return q("Manually");
}

}  // namespace core::backup
