#include "TorrentBin.h"

#include "Format.h"
#include "Library.h"
#include "SyncDisk.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace core::torrents {

namespace {

QString keyOf(const QString& path)
{
#ifdef Q_OS_WIN
    return path.toCaseFolded();
#else
    return path;
#endif
}

// To the bin, and really gone from here. `binned`: what this run put there already (Windows deletes for good what is more
// than the bin takes).
bool binOne(const QString& path, qint64 size, qint64& binned)
{
    const qint64 room = sync::binRoom()(path);
    if (room >= 0 && binned + size > room) return false;
    if (!remover()(path, false) || QFileInfo::exists(path)) return false;
    binned += size;
    return true;
}

// Every file in it is one of `own`, and no link leads out of it.
bool onlyOwn(const QString& root, const QSet<QString>& own)
{
    const QFileInfo top(root);
    if (!top.isDir() || top.isSymLink() || top.isJunction()) return false;
    QDirIterator it(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo f = it.nextFileInfo();
        if (f.isSymLink() || f.isJunction()) return false;
        if (!f.isDir() && !own.contains(keyOf(QDir::cleanPath(f.filePath())))) return false;
    }
    return true;
}

}  // namespace

Binned toBin(const QString& folder, const QStringList& files)
{
    Binned b;
    if (folder.isEmpty() || !QDir::isAbsolutePath(folder)) return b;
    const QString base = QDir::cleanPath(folder), inside = base.endsWith(QLatin1Char('/')) ? base : base + QLatin1Char('/');
    QStringList there;
    QSet<QString> own;
    QString root;                                            // the torrent's own folder, when all its files are in one
    bool oneRoot = true;
    qint64 all = 0;
    for (const QString& f : files) {
        const QString path = QDir::cleanPath(inside + QDir::fromNativeSeparators(f));
        if (f.isEmpty() || QDir::isAbsolutePath(f) || !path.startsWith(inside) || own.contains(keyOf(path))) continue;   // never outside its folder
        const QString rest = path.mid(inside.size());
        const QString first = rest.contains(QLatin1Char('/')) ? rest.section(QLatin1Char('/'), 0, 0) : QString();
        if (own.isEmpty()) root = first;
        if (first.isEmpty() || keyOf(first) != keyOf(root)) oneRoot = false;
        own << keyOf(path);
        const QFileInfo fi(path);
        if (!fi.isFile() && !fi.isSymLink()) continue;
        there << path;
        all += fi.size();
    }
    if (there.isEmpty()) return b;
    qint64 binned = 0;
    if (oneRoot && onlyOwn(inside + root, own) && binOne(inside + root, all, binned)) {
        b.went = int(there.size());
        return b;
    }
    for (const QString& path : std::as_const(there)) {
        if (binOne(path, QFileInfo(path).size(), binned)) ++b.went;
        else if (QFileInfo::exists(path)) b.stayed << path;
    }
    // Its folders, the deepest first: rmdir takes only an empty one.
    QStringList dirs;
    for (const QString& path : std::as_const(there))
        for (QString d = QFileInfo(path).path(); d.startsWith(inside) && d.size() > inside.size() && !dirs.contains(d); d = QFileInfo(d).path()) dirs << d;
    std::sort(dirs.begin(), dirs.end(), [](const QString& a, const QString& c) { return a.size() > c.size(); });
    for (const QString& d : std::as_const(dirs)) QDir().rmdir(d);
    return b;
}

QString stayedText(const Binned& b, const QString& bin)
{
    if (b.stayed.isEmpty()) return {};
    const QFileInfo f(b.stayed.first());
    const qsizetype more = b.stayed.size() - 1;
    const QString what = more ? QStringLiteral("%1 and %2").arg(fmt::breakable(f.fileName()), fmt::countOf(more, QStringLiteral("other file"), QStringLiteral("other files"))) : fmt::breakable(f.fileName());
    return QStringLiteral("%1 couldn't go to %2 and %3 in %4. Another program may have %5 open, or that drive has no room for %5 there.")
        .arg(what, bin, more ? QStringLiteral("stay") : QStringLiteral("stays"), fmt::breakable(QDir::toNativeSeparators(f.path())), more ? QStringLiteral("them") : QStringLiteral("it"));
}

}  // namespace core::torrents
