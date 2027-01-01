#include "Staging.h"

#include "Folders.h"
#include "Unfinished.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStorageInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace core {

namespace {

const QStringList& videoExts()
{
    static const QStringList e = {QStringLiteral("mkv"), QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("avi"),
                                  QStringLiteral("mov"), QStringLiteral("wmv"), QStringLiteral("ts"), QStringLiteral("m2ts"),
                                  QStringLiteral("webm"), QStringLiteral("mpg"), QStringLiteral("mpeg")};
    return e;
}

const QStringList& subtitleExts()
{
    static const QStringList e = {QStringLiteral("srt"), QStringLiteral("ass"), QStringLiteral("ssa"), QStringLiteral("sub"),
                                  QStringLiteral("idx"), QStringLiteral("vtt")};
    return e;
}

bool isExtra(const QFileInfo& fi)
{
    // Samples and trailers that come with releases (small files with these words, or in such a folder).
    static const QRegularExpression word(QStringLiteral("(?<![A-Za-z])(sample|trailer|featurette|behind the scenes)(?![A-Za-z])"),
                                         QRegularExpression::CaseInsensitiveOption);
    const bool named = word.match(fi.completeBaseName()).hasMatch() || word.match(fi.dir().dirName()).hasMatch();
    return named && fi.size() < 400LL * 1024 * 1024;
}

bool sameVolume(const QString& a, const QString& b)
{
    const QStorageInfo sa(QFileInfo(a).absolutePath()), sb(QFileInfo(b).absolutePath());
    return sa.isValid() && sb.isValid() && sa.rootPath() == sb.rootPath();
}

bool hardLink(const QString& source, const QString& target)
{
#ifdef Q_OS_WIN
    return CreateHardLinkW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(target).utf16()),
                           reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(source).utf16()), nullptr);
#else
    return ::link(QFile::encodeName(source).constData(), QFile::encodeName(target).constData()) == 0;
#endif
}

// A copy in pieces, so progress shows and Stop works; written to "<target>.part" and renamed at the end.
bool copyFile(const QString& source, const QString& target, qint64 doneBefore, qint64 total,
              const std::function<bool(qint64, qint64, const QString&)>& progress, QString* error)
{
    QFile in(source), out(target + QStringLiteral(".part"));
    if (!in.open(QIODevice::ReadOnly)) { *error = in.errorString(); return false; }
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) { *error = out.errorString(); return false; }
    QByteArray buf;
    qint64 done = 0;
    for (;;) {
        buf = in.read(8 * 1024 * 1024);
        if (buf.isEmpty()) break;
        if (out.write(buf) != buf.size()) {
            *error = out.errorString();
            out.close();
            out.remove();
            return false;
        }
        done += buf.size();
        if (progress && !progress(doneBefore + done, total, QFileInfo(source).fileName())) {
            *error = QStringLiteral("Stopped.");
            out.close();
            out.remove();
            return false;
        }
    }
    out.close();
    if (!out.rename(target)) {
        *error = out.errorString();
        out.remove();
        return false;
    }
    return true;
}

}  // namespace

QList<StagedName> listStaging(const QString& folder, const QString& without, const std::atomic_bool* stop)
{
    QList<StagedName> out;
    const QDir root(folder);
    const QString skip = without.isEmpty() ? QString() : QDir::cleanPath(without) + QLatin1Char('/');
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (stop && *stop) return {};
        const QFileInfo fi(it.next());
        const QString whole = half::finishedName(fi.fileName());
        if (!videoExts().contains(whole.isEmpty() ? fi.suffix().toLower() : QFileInfo(whole).suffix().toLower()) || isExtra(fi)) continue;
        const QString path = fi.absoluteFilePath();
        if (!skip.isEmpty() && path.startsWith(skip, Qt::CaseInsensitive)) continue;
        if (!whole.isEmpty() && QFileInfo::exists(fi.absolutePath() + QLatin1Char('/') + whole)) continue;
        const QString rel = root.relativeFilePath(path);
        out << StagedName{path, whole.isEmpty() ? rel : rel.left(rel.size() - fi.fileName().size()) + whole, fi.size(), fi.lastModified(), !whole.isEmpty()};
    }
    return out;
}

QList<StagedFile> scanStaging(const QString& folder, const std::atomic_bool* stop)
{
    QList<StagedFile> out;
    QHash<QString, QStringList> subsByDir;   // dir -> subtitle files in it
    QList<QFileInfo> videos;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (stop && *stop) return {};
        const QFileInfo fi(it.next());
        // "Film.mkv.part" is a film that is still being downloaded: listed, so that it is known, but as unfinished.
        const QString whole = half::finishedName(fi.fileName());
        const QString ext = whole.isEmpty() ? fi.suffix().toLower() : QFileInfo(whole).suffix().toLower();
        if (videoExts().contains(ext)) {
            if (!isExtra(fi) && (whole.isEmpty() || !QFileInfo::exists(fi.absolutePath() + QLatin1Char('/') + whole))) videos << fi;
        } else if (subtitleExts().contains(ext)) {
            subsByDir[fi.absolutePath()] << fi.absoluteFilePath();
        }
    }
    const QDir root(folder);
    QHash<QString, int> videosIn;             // folder -> how many
    for (const QFileInfo& v : std::as_const(videos)) ++videosIn[v.absolutePath()];
    for (const QFileInfo& v : std::as_const(videos)) {
        StagedFile f;
        f.path = v.absoluteFilePath();
        f.relative = QDir::toNativeSeparators(root.relativeFilePath(f.path));
        f.bytes = v.size();
        // The folder that names it: the top folder inside the staging folder (the torrent's), else its own.
        const QString rel = root.relativeFilePath(f.path);
        const QString top = rel.contains(QLatin1Char('/')) ? rel.section(QLatin1Char('/'), 0, 0) : QString();
        const QString whole = half::finishedName(v.fileName());
        f.half = half::saysSo(f.path) || half::hasGaps(f.path);
        f.release = parseRelease(whole.isEmpty() ? v.fileName() : whole, top.isEmpty() ? QString() : top);
        // Subtitles: beside it with the same start of the name, or in a "Subs" folder next to it (for a single video
        // in that folder, every subtitle there is its; for several, the ones whose name holds its name).
        const QString base = v.completeBaseName();
        const int videosHere = videosIn.value(v.absolutePath());
        for (const QString& s : subsByDir.value(v.absolutePath()))
            if (QFileInfo(s).completeBaseName().startsWith(base, Qt::CaseInsensitive) || videosHere == 1) f.subtitles << s;
        for (const QString& subsDir : {QStringLiteral("Subs"), QStringLiteral("Subtitles"), QStringLiteral("subs")}) {
            const QString d = QDir(v.absolutePath()).filePath(subsDir);
            for (const QString& s : subsByDir.value(d)) {
                if (videosHere == 1) f.subtitles << s;
                else if (s.contains(base, Qt::CaseInsensitive)) f.subtitles << s;
            }
            // Season packs often have Subs/<episode name>/*.srt
            for (auto si = subsByDir.cbegin(); si != subsByDir.cend(); ++si)
                if (si.key().startsWith(d + QLatin1Char('/')) && QFileInfo(si.key()).fileName().compare(base, Qt::CaseInsensitive) == 0)
                    f.subtitles << si.value();
        }
        f.subtitles.removeDuplicates();
        out << f;
    }
    std::sort(out.begin(), out.end(), [](const StagedFile& a, const StagedFile& b) {
        return a.relative.compare(b.relative, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QJsonObject MediaMatch::toJson() const
{
    QJsonObject o{{QStringLiteral("kind"), kind == Release::Movie ? QStringLiteral("movie") : kind == Release::Episode ? QStringLiteral("series") : QString()},
                  {QStringLiteral("imdb"), imdbId},
                  {QStringLiteral("title"), title},
                  {QStringLiteral("year"), year}};
    if (season >= 0 && episode >= 0) {
        o[QStringLiteral("season")] = season;
        o[QStringLiteral("episode")] = episode;
    }
    return o;
}

Release MediaMatch::numbered(Release r) const
{
    if (season < 0 || episode < 0 || (r.season == season && r.episode == episode)) return r;
    r.season = season;
    r.episode = episode;
    r.lastEpisode = -1;
    return r;
}

MediaMatch MediaMatch::fromJson(const QJsonObject& o)
{
    MediaMatch m;
    const QString k = o.value(QLatin1String("kind")).toString();
    m.kind = k == QLatin1String("movie") ? Release::Movie : k == QLatin1String("series") ? Release::Episode : Release::Unknown;
    m.imdbId = o.value(QLatin1String("imdb")).toString();
    m.title = o.value(QLatin1String("title")).toString();
    m.year = o.value(QLatin1String("year")).toInt();
    m.season = o.value(QLatin1String("season")).toInt(-1);
    m.episode = o.value(QLatin1String("episode")).toInt(-1);
    return m;
}

QString jellyfinSafe(const QString& title)
{
    QString s = title;
    static const QRegularExpression digitColon(QStringLiteral("(?<=\\d):(?=\\d)"));
    s.replace(digitColon, QStringLiteral("-"));                 // 3:10 -> 3-10
    static const QRegularExpression colonSpace(QStringLiteral("\\s*:\\s+"));
    s.replace(colonSpace, QStringLiteral(" - "));               // Mission: Impossible -> Mission - Impossible
    s.replace(QLatin1Char(':'), QLatin1Char('-'));
    s.replace(QLatin1Char('/'), QLatin1Char('-'));
    s.replace(QLatin1Char('\\'), QLatin1Char('-'));
    s.replace(QLatin1Char('"'), QLatin1Char('\''));
    static const QRegularExpression bad(QStringLiteral("[<>|?*\\x00-\\x1F]"));
    s.remove(bad);
    return s.simplified();
}

// ... and one that ends a file's or a folder's name: Windows drops dots there.
static QString endSafe(QString s)
{
    while (s.endsWith(QLatin1Char('.')) || s.endsWith(QLatin1Char(' '))) s.chop(1);
    return s;
}

QString jellyfinPath(const MediaMatch& m, const Release& fromName, const QString& ext, bool withImdbId)
{
    if (!m.isValid()) return {};
    const Release r = m.numbered(fromName);
    // "Steamboat Bill, Jr. (1928)" keeps its dot; without a year it would stand at the end of the folder's name.
    const QString name = m.year > 0 ? jellyfinSafe(m.title) : endSafe(jellyfinSafe(m.title));
    if (endSafe(name).isEmpty()) return {};
    const QString yearPart = m.year > 0 ? QStringLiteral(" (%1)").arg(m.year) : QString();
    const QString idPart = withImdbId && !m.imdbId.isEmpty() ? QStringLiteral(" [imdbid-%1]").arg(m.imdbId) : QString();
    if (m.kind == Release::Movie)
        return QStringLiteral("Movies/%1%2%3/%1%2.%4").arg(name, yearPart, idPart, ext);
    if (r.season < 0 || r.episode < 0) return {};
    QString ep = QStringLiteral("S%1E%2").arg(r.season, 2, 10, QLatin1Char('0')).arg(r.episode, 2, 10, QLatin1Char('0'));
    if (r.lastEpisode > r.episode) ep += QStringLiteral("-E%1").arg(r.lastEpisode, 2, 10, QLatin1Char('0'));
    const QString season = r.season == 0 ? QStringLiteral("Specials") : QStringLiteral("Season %1").arg(r.season, 2, 10, QLatin1Char('0'));
    return QStringLiteral("TV/%1%2%3/%4/%1 %5.%6").arg(name, yearPart, idPart, season, ep, ext);
}

QString subtitleName(const QString& videoBase, const QString& subtitlePath, int n)
{
    const QFileInfo fi(subtitlePath);
    static const QList<QPair<QString, QString>> langs = {
        {QStringLiteral("en"), QStringLiteral("en|eng|english")}, {QStringLiteral("es"), QStringLiteral("es|spa|spanish|espanol|español")},
        {QStringLiteral("fr"), QStringLiteral("fr|fre|fra|french")}, {QStringLiteral("de"), QStringLiteral("de|ger|deu|german")},
        {QStringLiteral("it"), QStringLiteral("it|ita|italian")},     {QStringLiteral("pt"), QStringLiteral("pt|por|portuguese")},
        {QStringLiteral("nl"), QStringLiteral("nl|dut|nld|dutch")},   {QStringLiteral("ja"), QStringLiteral("ja|jpn|japanese")},
        {QStringLiteral("ko"), QStringLiteral("ko|kor|korean")},      {QStringLiteral("zh"), QStringLiteral("zh|chi|zho|chinese")},
        {QStringLiteral("ru"), QStringLiteral("ru|rus|russian")},     {QStringLiteral("ar"), QStringLiteral("ar|ara|arabic")},
        {QStringLiteral("da"), QStringLiteral("da|dan|danish")},      {QStringLiteral("sv"), QStringLiteral("sv|swe|swedish")},
        {QStringLiteral("no"), QStringLiteral("no|nor|norwegian")},   {QStringLiteral("fi"), QStringLiteral("fi|fin|finnish")},
        {QStringLiteral("pl"), QStringLiteral("pl|pol|polish")}};
    const QString lower = fi.completeBaseName().toLower();
    const QStringList words = lower.split(QRegularExpression(QStringLiteral("[^a-zñ]+")), Qt::SkipEmptyParts);
    QString lang;
    for (int i = int(words.size()) - 1; i >= 0 && lang.isEmpty(); --i)   // the language is usually near the end
        for (const auto& [code, names] : langs)
            if (names.split(QLatin1Char('|')).contains(words.at(i))) { lang = code; break; }
    QString name = videoBase;
    if (!lang.isEmpty()) name += QLatin1Char('.') + lang;
    if (words.contains(QStringLiteral("forced"))) name += QStringLiteral(".forced");
    else if (words.contains(QStringLiteral("sdh")) || words.contains(QStringLiteral("hi"))) name += QStringLiteral(".sdh");
    if (n > 1) name += QStringLiteral(".%1").arg(n);
    return name + QLatin1Char('.') + fi.suffix().toLower();
}

bool sameFile(const QString& a, const QString& b)
{
#ifdef Q_OS_WIN
    const auto id = [](const QString& path, BY_HANDLE_FILE_INFORMATION* info) {
        const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        const bool ok = GetFileInformationByHandle(h, info);
        CloseHandle(h);
        return ok;
    };
    BY_HANDLE_FILE_INFORMATION x, y;
    return id(a, &x) && id(b, &y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber && x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
#else
    struct stat x, y;
    return ::stat(QFile::encodeName(a).constData(), &x) == 0 && ::stat(QFile::encodeName(b).constData(), &y) == 0 && x.st_dev == y.st_dev && x.st_ino == y.st_ino;
#endif
}

bool isElsewhere(const QString& made, const QString& source)
{
    int names = 0;                                             // how many names the file has on its drive
#ifdef Q_OS_WIN
    const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(made).utf16()), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info;
        if (GetFileInformationByHandle(h, &info)) names = int(info.nNumberOfLinks);
        CloseHandle(h);
    }
#else
    struct stat st;
    if (::stat(QFile::encodeName(made).constData(), &st) == 0) names = int(st.st_nlink);
#endif
    if (names > 1) return true;
    const QFileInfo s(source);
    return !source.isEmpty() && s.isFile() && s.size() == QFileInfo(made).size() && !sameFile(made, source);
}

void removeEmptyFolders(QString folder, const QString& root)
{
    const QString stay = root.isEmpty() ? QString() : QDir::cleanPath(root);
    for (folder = QDir::cleanPath(folder); !folder.isEmpty() && folder.compare(stay, Qt::CaseInsensitive) != 0;) {
        if (!stay.isEmpty() && !folder.startsWith(stay + QLatin1Char('/'), Qt::CaseInsensitive)) return;
        const QFileInfo here(folder);
        if (here.isSymLink() || here.isJunction()) return;     // (removing it would take the link away, not an empty folder)
        const QString up = here.absolutePath();
        if (up == folder || !QDir().rmdir(folder)) return;   // (only an empty one goes)
        folder = up;
    }
}

ReadyResult makeReady(const QList<ReadyItem>& items, const std::function<bool(qint64, qint64, const QString&)>& progress)
{
    ReadyResult r;
    qint64 total = 0, done = 0;
    for (const ReadyItem& i : items) total += i.bytes;
    const auto fail = [&r](const ReadyItem& i, const QString& why) {
        ++r.failed;
        r.why.insert(i.source, why);
        r.errors << QStringLiteral("%1: %2").arg(QFileInfo(i.source).fileName(), why);
    };
    for (const ReadyItem& i : items) {
        if (!QFileInfo(i.source).isFile()) {                   // (what was made from it earlier is the only one left: it stays)
            fail(i, QStringLiteral("the download isn't there any more."));
            done += i.bytes;
            continue;
        }
        const QFileInfo t(i.target);
        const qint64 size = QFileInfo(i.source).size();
        const bool other = !i.before.isEmpty() && QDir::cleanPath(i.before) != QDir::cleanPath(i.target) && QFileInfo::exists(i.before);
        if (t.exists() && t.size() == size) {
            if (other && !sameFile(i.before, i.target)) {      // made twice: the one with the old name goes
                if (isElsewhere(i.before, i.source) && removeFile(i.before).isEmpty()) removeEmptyFolders(QFileInfo(i.before).absolutePath());
            } else if (other) {                                // (one file by its case or by a link: only the old name goes)
                if (i.before.compare(i.target, Qt::CaseInsensitive) != 0) {
                    removeFile(i.before);
                    removeEmptyFolders(QFileInfo(i.before).absolutePath());
                } else if (QFile::rename(i.before, i.target)) r.moved << qMakePair(i.before, i.target);
            }
            ++r.already;
            done += i.bytes;
            continue;
        }
        if (t.exists()) {
            if (QDir::cleanPath(i.before) != QDir::cleanPath(i.target)) {
                fail(i, QStringLiteral("a file of that name and another size is there already. It was left alone."));
                done += i.bytes;
                continue;
            }
            QFile::remove(i.target);                           // an unfinished or older one of its own: made anew
        }
        // The folders it needs, each recorded once so Undo can take away the empty ones.
        QStringList made;
        for (QString p = t.absolutePath(); !p.isEmpty() && !QFileInfo::exists(p);) {
            made.prepend(p);
            const QString up = QFileInfo(p).absolutePath();
            if (up == p) break;
            p = up;
        }
        if (!QDir().mkpath(t.absolutePath())) {
            const QString problem = folderProblem(t.absolutePath());
            fail(i, problem.isEmpty() ? QStringLiteral("the folder %1 can't be made.").arg(QDir::toNativeSeparators(t.absolutePath())) : problem);
            continue;
        }
        r.folders << made;
        if (other) {
            if (QFileInfo(i.before).size() == size && QFile::rename(i.before, i.target)) {
                ++r.renamed;
                r.moved << qMakePair(i.before, i.target);
                removeEmptyFolders(QFileInfo(i.before).absolutePath());
                done += i.bytes;
                if (progress && !progress(done, total, QFileInfo(i.source).fileName())) {
                    r.stopped = true;
                    break;
                }
                continue;
            }
            // One of another size isn't what was made from this download: it stays beside the new one.
            if (isElsewhere(i.before, i.source) && removeFile(i.before).isEmpty()) removeEmptyFolders(QFileInfo(i.before).absolutePath());
        }
        if (sameVolume(i.source, i.target) && hardLink(i.source, i.target)) {
            ++r.linked;
            r.created << i.target;
            done += i.bytes;
            if (progress && !progress(done, total, QFileInfo(i.source).fileName())) {
                r.stopped = true;
                break;
            }
            continue;
        }
        QString err;
        if (copyFile(i.source, i.target, done, total, progress, &err)) {
            ++r.copied;
            r.created << i.target;
        } else if (err == QLatin1String("Stopped.")) {
            r.stopped = true;
            break;
        } else {
            fail(i, err.endsWith(QLatin1Char('.')) ? err : err + QLatin1Char('.'));
        }
        done += i.bytes;
    }
    return r;
}

int undoReady(const QStringList& created, const QStringList& folders, const QHash<QString, QString>& sources, QStringList* errors)
{
    int removed = 0;
    for (const QString& f : created) {
        if (!QFileInfo::exists(f)) continue;
        if (!isElsewhere(f, sources.value(f))) {
            if (errors) *errors << QStringLiteral("%1 stays in the source folder: its download isn't there any more, or is another file now.").arg(QFileInfo(f).fileName());
            continue;
        }
        const QString why = removeFile(f);
        if (why.isEmpty()) ++removed;
        else if (errors) *errors << QStringLiteral("%1 is still in the source folder: %2.").arg(QFileInfo(f).fileName(), why);
    }
    // Deepest folders first; only empty ones go.
    QStringList dirs = folders;
    std::sort(dirs.begin(), dirs.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });
    for (const QString& d : dirs) QDir().rmdir(d);
    return removed;
}

int undoMoves(const QList<QPair<QString, QString>>& moved, QStringList* errors)
{
    int back = 0;
    for (qsizetype n = moved.size() - 1; n >= 0; --n) {
        const auto& [from, to] = moved.at(n);
        if (!QFileInfo::exists(to)) continue;
        if (!QFileInfo::exists(from) && QDir().mkpath(QFileInfo(from).absolutePath()) && QFile::rename(to, from)) {
            ++back;
            removeEmptyFolders(QFileInfo(to).absolutePath());
        } else if (errors) {
            *errors << QStringLiteral("%1 couldn't get its name before back.").arg(QDir::toNativeSeparators(to));
        }
    }
    return back;
}

}  // namespace core
