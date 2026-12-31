#include "HalfFiles.h"

#include "AppData.h"
#include "core/Format.h"
#include "core/Services.h"
#include "core/Unfinished.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <cmath>

namespace {
constexpr int kLiveSecs = 60;        // an engine asked less long ago than this is being watched
const QString kQbt = QStringLiteral(".!qB");   // qBittorrent puts it behind a half file's name, and doesn't tell so
constexpr int kSettleSecs = 120;     // a removed torrent's file is closed a little later: still the same half file
}

HalfFiles& HalfFiles::all()
{
    static HalfFiles one;
    return one;
}

// Without the ending of a half file: qBittorrent tells the name without its ".!qB".
QString HalfFiles::keyOf(const QString& path)
{
    QString p = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (const QString whole = core::half::finishedName(p); !whole.isEmpty()) p = whole;
#ifdef Q_OS_WIN
    p = p.toLower();
#endif
    return p;
}

void HalfFiles::read()
{
    const QString file = QDir(appdata::folder()).filePath(QStringLiteral("unfinished.json"));
    if (file == m_file) return;
    m_file = file;
    m_all.clear();
    m_seen.clear();
    m_idsAt = {};
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return;
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).object().value(QLatin1String("files")).toArray()) {
        const QJsonObject o = v.toObject();
        Half h;
        h.path = o.value(QLatin1String("path")).toString();
        h.engine = o.value(QLatin1String("engine")).toString();
        h.hash = o.value(QLatin1String("hash")).toString();
        h.torrent = o.value(QLatin1String("torrent")).toString();
        h.progress = o.value(QLatin1String("progress")).toDouble();
        h.since = QDateTime::fromString(o.value(QLatin1String("removed")).toString(), Qt::ISODate);
        h.cutOff = h.since.isValid();
        if (!h.path.isEmpty()) m_all.insert(keyOf(h.path), h);
    }
}

QStringList HalfFiles::paths()
{
    read();
    QStringList l;
    for (const Half& h : std::as_const(m_all)) l << h.path;
    return l;
}

void HalfFiles::save() const
{
    QJsonArray a;
    for (const Half& h : m_all) {
        QJsonObject o{{QStringLiteral("path"), h.path}, {QStringLiteral("engine"), h.engine}, {QStringLiteral("hash"), h.hash},
                      {QStringLiteral("torrent"), h.torrent}, {QStringLiteral("progress"), h.progress}};
        if (h.cutOff) o.insert(QStringLiteral("removed"), h.since.toString(Qt::ISODate));
        a.append(o);
    }
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("files"), a}}).toJson(QJsonDocument::Indented));
    f.commit();
}

void HalfFiles::look(const QString& engine, const QList<core::QbtTorrent>& list)
{
    read();
    const QDateTime now = QDateTime::currentDateTime();
    const bool watched = m_seen.contains(engine) && m_seen.value(engine).secsTo(now) < kLiveSecs;
    m_seen.insert(engine, now);
    QHash<QString, Half> next;
    QSet<QString> hashes, whole;                            // what this engine has; the files and folders that are complete
    for (const core::QbtTorrent& t : list) {
        hashes.insert(t.hash);
        const bool checking = t.state.startsWith(QLatin1String("checking"));
        if (t.knowsFiles ? t.unfinished.isEmpty() && t.isDone() : t.isDone() && !checking) {
            whole.insert(keyOf(t.contentPath));
            continue;
        }
        QStringList files = t.unfinished;
        if (!t.knowsFiles && !t.contentPath.isEmpty() && QDir::cleanPath(t.contentPath) != QDir::cleanPath(t.savePath)) files << t.contentPath;
        for (const QString& f : std::as_const(files)) next.insert(keyOf(f), {f, engine, t.hash, t.name, t.state, t.progress, false, {}});
    }
    const auto isWhole = [&whole](QString key) {
        for (;;) {
            if (whole.contains(key)) return true;
            const qsizetype up = key.lastIndexOf(QLatin1Char('/'));
            if (up <= 0) return false;
            key.truncate(up);
        }
    };
    for (auto it = m_all.cbegin(); it != m_all.cend(); ++it) {
        Half h = it.value();
        if (next.contains(it.key()) || isWhole(it.key())) continue;
        if (h.cutOff) {
            const QFileInfo f(QFileInfo::exists(h.path) ? h.path : h.path + kQbt);
            if (!f.exists() || (f.isFile() && f.lastModified() > h.since.addSecs(kSettleSecs))) continue;   // gone, or written anew
        } else if (h.engine == engine) {
            if (hashes.contains(h.hash)) continue;          // this file of it is complete
            // Its torrent is gone. Seen a moment ago with a part missing, the file stays half; after a longer time it may have
            // been finished first, and only the file itself can tell (core::half::hasGaps, where it is read).
            if (!watched || (!QFileInfo::exists(h.path) && !QFileInfo::exists(h.path + kQbt)) || (h.progress >= 0.97 && !core::half::hasGaps(h.path, 0))) continue;
            h.cutOff = true;
            h.since = now;
        }
        next.insert(it.key(), h);
    }
    bool other = next.size() != m_all.size();
    for (auto it = next.cbegin(); !other && it != next.cend(); ++it) {
        const auto was = m_all.constFind(it.key());
        other = was == m_all.cend() || was->cutOff != it->cutOff;
    }
    m_all = next;
    if (!other) return;
    m_idsAt = {};
    save();
    emit changed();
}

void HalfFiles::away(const QString& engine)
{
    read();
    if (m_seen.remove(engine) && !m_all.isEmpty()) save();   // (with how far they are now)
}

const HalfFiles::Half* HalfFiles::find(const QString& path) const
{
    QString key = keyOf(path);
    for (;;) {
        if (const auto it = m_all.constFind(key); it != m_all.cend()) return &it.value();
        const qsizetype up = key.lastIndexOf(QLatin1Char('/'));
        if (up <= 0) return nullptr;
        key.truncate(up);
    }
}

std::optional<HalfFiles::Half> HalfFiles::of(const QString& path)
{
    read();
    if (m_all.isEmpty()) return {};
    const Half* h = find(path);
    return h ? std::optional<Half>(*h) : std::nullopt;
}

std::optional<HalfFiles::Half> HalfFiles::ofLink(const QString& path)
{
    if (const auto h = of(path)) return h;
    if (m_all.isEmpty()) return {};
    if (!m_idsAt.isValid() || m_idsAt.secsTo(QDateTime::currentDateTime()) > 5) {   // (an engine makes its files little by little)
        m_ids.clear();
        const auto add = [this](const QString& file, const QString& key) {
            if (const QString id = core::half::fileId(file); !id.isEmpty()) m_ids.insert(id, key);
        };
        for (auto it = m_all.cbegin(); it != m_all.cend(); ++it) {
            if (QFileInfo(it->path).isDir()) {
                QDirIterator in(it->path, QDir::Files, QDirIterator::Subdirectories);
                while (in.hasNext()) add(in.next(), it.key());
            } else {
                add(it->path, it.key());
                add(it->path + kQbt, it.key());
            }
        }
        m_idsAt = QDateTime::currentDateTime();
    }
    if (m_ids.isEmpty()) return {};
    const auto at = m_ids.constFind(core::half::fileId(path));
    if (at == m_ids.cend()) return {};
    const auto it = m_all.constFind(*at);
    return it == m_all.cend() ? std::nullopt : std::optional<Half>(*it);
}

QString HalfFiles::why(const Half& h) const
{
    const QString far = core::fmt::percent(qBound(0.0, std::floor(h.progress * 100), 99.0));
    if (h.cutOff) return QStringLiteral("Its torrent was removed at %1, so a part of the file is missing. Adding the torrent again finishes it.").arg(far);
    if (!m_seen.contains(h.engine)) return QStringLiteral("Its torrent was at %1 when Torrents last looked, and Torrents isn't connected now. Connect there to go on.").arg(far);
    if (h.state.startsWith(QLatin1String("checking"))) return QStringLiteral("Its torrent is being checked. It can be used once that is done and nothing is missing.");
    if (h.state.startsWith(QLatin1String("paused")) || h.state.startsWith(QLatin1String("stopped")))
        return QStringLiteral("Its torrent is paused at %1. Resume it on the Torrents page to finish it.").arg(far);
    return QStringLiteral("Its torrent is at %1. It can be used once it is finished.").arg(far);
}
