#include "Thumbs.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>

#include <algorithm>

namespace {

constexpr qint64 kLargestFile = 25 * 1024 * 1024;   // a bigger picture isn't fetched for a small one
constexpr int kAtOnce = 3;                          // pictures read from this PC's disk side by side
constexpr int kSizes[] = {96, 420, 700, Thumbs::kLargest};   // the heights they are kept in, in memory

// Decoded no larger than needed: a JPEG's decoder skips most of the work for a small copy of a big picture.
QImage decode(QIODevice* from, int height)
{
    QImageReader r(from);
    r.setAutoTransform(true);
    r.setDecideFormatFromContent(true);
    const QSize s = r.size();
    if (s.isValid() && s.height() > 0) {
        if (qint64(s.width()) * s.height() > 200LL * 1000 * 1000) return {};
        // Very wide pictures: by their width, so none of them gets huge.
        const double f = qMin(1.0, qMin(height / double(s.height()), height * 2.0 / s.width()));
        if (f < 1.0) r.setScaledSize(QSize(qMax(1, qRound(s.width() * f)), qMax(1, qRound(s.height() * f))));
    }
    QImage img = r.read();
    if (!img.isNull() && img.height() > height) img = img.scaledToHeight(height, Qt::SmoothTransformation);
    return img;
}

QImage smaller(const QImage& img, int height)
{
    return img.height() > height ? img.scaledToHeight(height, Qt::SmoothTransformation) : img;
}

QString key(const QString& path, int size) { return QString::number(size) + QLatin1Char('|') + path; }

}  // namespace

Thumbs::Thumbs(const QString& cacheFolder, QObject* parent) : QObject(parent), m_cache(cacheFolder)
{
    m_ready.setMaxCost(160 * 1024);   // KB of pictures in memory
}

Thumbs::~Thumbs() { stop(); }

int Thumbs::sizeFor(int height)
{
    for (int s : kSizes)
        if (height <= s) return s;
    return kLargest;
}

void Thumbs::setLimits(int memoryMB, int keptMB)
{
    m_ready.setMaxCost(memoryMB * 1024);
    m_kept = qint64(keptMB) * 1024 * 1024;
}

bool Thumbs::ready(const QString& path) const
{
    return m_given.contains(path) || std::ranges::any_of(kSizes, [&](int s) { return m_ready.contains(key(path, s)); });
}

void Thumbs::forget(const QString& path)
{
    for (int s : kSizes) {
        m_ready.remove(key(path, s));
        m_failed.remove(key(path, s));
    }
}

SshConnection* Thumbs::line() const
{
    if (m_second && m_second->isOpen()) return m_second;
    return m_first && m_first->isOpen() ? m_first : nullptr;
}

void Thumbs::start(SshConnection* first)
{
    stop();
    m_first = first;
    m_server = first->profile().name + QLatin1Char('|') + first->profile().user + QLatin1Char('|') + first->fingerprint();
    m_second = new SshConnection(this);
    QPointer<Thumbs> self(this);
    m_second->openLike(*first, [self](const SshConnection::Opened&) {
        if (self) self->next();   // (over the first line if this one didn't open)
    });
    if (!m_cache.isEmpty()) QThreadPool::globalInstance()->start([folder = m_cache, most = m_kept] { trimCache(folder, most, most / 3 * 2); });
}

void Thumbs::stop()
{
    ++m_round;   // what's still on its way is for nobody
    if (m_second) {
        m_second->cut();
        m_second->deleteLater();
        m_second = nullptr;
    }
    m_first = nullptr;
    m_posters.clear();
    m_wanted.clear();
    m_asked.clear();
    m_failed.clear();
    m_ready.clear();
    m_running = m_reading = m_looking = 0;
}

void Thumbs::give(const QString& path, const QImage& img)
{
    m_given.insert(path, img);
    forget(path);
    emit arrived(path);
}

void Thumbs::look(const QString& folder, const QList<core::RemoteEntry>& entries)
{
    m_wanted.clear();   // the folder before isn't on the screen any more
    if (m_posters.size() > 40000) m_posters.clear();
    const QHash<QString, core::files::Poster> own = core::files::postersIn(folder, entries);
    for (auto it = own.cbegin(); it != own.cend(); ++it) {
        // A picture that was changed on the server: the one in memory is an old one.
        if (const auto was = m_posters.constFind(it.key()); was != m_posters.cend() && (was->modified != it->modified || was->size != it->size || was->path != it->path))
            forget(it.key());
        m_posters.insert(it.key(), it.value());
    }
    // What has no picture any more: its .jpg was moved away, renamed or deleted. (Folders: once the server said what is in them.)
    QStringList dirs;
    for (const core::RemoteEntry& e : entries) {
        const QString path = core::joinRemote(folder, e.name);
        if (own.contains(path)) continue;
        if (e.isDir) dirs << path;
        else lose(path);
    }
    const bool folders = std::any_of(entries.cbegin(), entries.cend(), [](const core::RemoteEntry& e) { return e.isDir; });
    SshConnection* c = line();
    if (!folders || !c) return;
    const int round = m_round;
    QPointer<Thumbs> self(this);
    ++m_looking;
    // null: the server didn't answer, so what is known stays.
    c->run<QString>([folder](core::SshSession& s) {
        QByteArray out;
        int code = 0;
        QString err;
        if (!s.look(core::files::findPostersCommand(folder), &out, nullptr, &code, &err)) return QString();
        return QString::fromUtf8(out) + QLatin1Char('\n');
    }, [self, folder, dirs, round](const QString& out) {
        if (!self || round != self->m_round) return;
        --self->m_looking;
        if (out.isNull()) return;
        const QHash<QString, core::files::Poster> found = core::files::parsePosters(folder, out);
        for (auto it = found.cbegin(); it != found.cend(); ++it) {
            const auto was = self->m_posters.constFind(it.key());
            if (was != self->m_posters.cend() && was->modified == it->modified && was->size == it->size && was->path == it->path) continue;
            self->forget(it.key());
            self->m_posters.insert(it.key(), it.value());
            emit self->arrived(it.key());
        }
        for (const QString& d : dirs)
            if (!found.contains(d)) self->lose(d);
    });
}

void Thumbs::lose(const QString& path)
{
    if (m_given.contains(path) || m_posters.remove(path) == 0) return;
    forget(path);
    m_wanted.removeIf([&path](const Want& w) { return w.path == path; });
    emit arrived(path);
}

QPixmap Thumbs::picture(const QString& path, int height)
{
    const int size = sizeFor(height);
    const QString k = key(path, size);
    if (const QPixmap* pm = m_ready.object(k)) return *pm;
    if (const auto g = m_given.constFind(path); g != m_given.cend()) {
        const QPixmap pm = QPixmap::fromImage(smaller(*g, size));
        m_ready.insert(k, new QPixmap(pm), qMax(1, pm.width() * pm.height() / 256));
        return pm;
    }
    if (m_failed.contains(k) || !m_posters.contains(path)) return {};
    if (!m_asked.contains(k)) {
        for (int i = int(m_wanted.size()) - 1; i >= 0; --i)
            if (m_wanted.at(i).path == path && m_wanted.at(i).size == size) m_wanted.removeAt(i);
        m_wanted << Want{path, size};
        if (m_wanted.size() > 300) m_wanted.removeFirst();
        QMetaObject::invokeMethod(this, &Thumbs::next, Qt::QueuedConnection);
    }
    // Another size of it is better than none while this one is on its way.
    for (int s : {700, 420, kLargest, 96})
        if (const QPixmap* pm = m_ready.object(key(path, s))) return *pm;
    return {};
}

QString Thumbs::cacheFile(const core::files::Poster& p) const
{
    if (m_cache.isEmpty()) return {};
    const QByteArray id = (m_server + QLatin1Char('|') + p.path + QLatin1Char('|') + QString::number(p.size) + QLatin1Char('|') + QString::number(p.modified)).toUtf8();
    return QDir(m_cache).filePath(QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".img"));
}

void Thumbs::next()
{
    const int round = m_round;
    QPointer<Thumbs> self(this);
    for (int i = int(m_wanted.size()) - 1; i >= 0 && m_running < kAtOnce; --i) {
        const Want w = m_wanted.at(i);
        const core::files::Poster p = m_posters.value(w.path);
        const QString file = cacheFile(p);
        if (!file.isEmpty() && QFileInfo::exists(file)) {   // kept from before
            m_wanted.removeAt(i);
            m_asked << key(w.path, w.size);
            ++m_running;
            QThreadPool::globalInstance()->start([self, w, p, file, round] {
                QImage img;
                QFile f(file);
                if (f.open(QIODevice::ReadOnly)) {
                    QByteArray bytes = f.readAll();
                    QBuffer b(&bytes);
                    b.open(QIODevice::ReadOnly);
                    img = decode(&b, w.size);
                }
                QMetaObject::invokeMethod(qApp, [self, w, p, img, round] {
                    if (self && round == self->m_round) self->done(w.path, w.size, p, img, false);
                }, Qt::QueuedConnection);
            });
            continue;
        }
        SshConnection* c = line();
        if (m_reading > 0 || !c || (m_second && !m_second->isOpen() && m_second->busy())) continue;   // one at a time over the network
        if (p.size > kLargestFile) {
            m_wanted.removeAt(i);
            m_failed << key(w.path, w.size);
            continue;
        }
        m_wanted.removeAt(i);
        m_asked << key(w.path, w.size);
        ++m_running;
        ++m_reading;
        c->run<QImage>([p, w, file](core::SshSession& s) {
            QByteArray bytes;
            QString err;
            if (!s.readStart(p.path, kLargestFile, &bytes, &err)) return QImage();
            QBuffer b(&bytes);
            b.open(QIODevice::ReadOnly);
            const QImage large = decode(&b, kLargest);
            if (large.isNull()) return large;
            if (!file.isEmpty() && QDir().mkpath(QFileInfo(file).path())) {
                QSaveFile f(file);
                if (f.open(QIODevice::WriteOnly) && large.save(&f, large.hasAlphaChannel() ? "PNG" : "JPG", large.hasAlphaChannel() ? -1 : 86)) f.commit();
            }
            return smaller(large, w.size);
        }, [self, w, p, round](const QImage& img) {
            if (self && round == self->m_round) self->done(w.path, w.size, p, img, true);
        });
    }
}

void Thumbs::done(const QString& path, int size, const core::files::Poster& of, const QImage& img, bool fromServer)
{
    --m_running;
    if (fromServer) {
        --m_reading;
        ++m_fetched;
    }
    const QString k = key(path, size);
    m_asked.remove(k);
    const core::files::Poster now = m_posters.value(path);
    if (now.path != of.path || now.size != of.size || now.modified != of.modified) {
        emit arrived(path);   // it has another picture meanwhile, or none: whoever shows it asks again
    } else if (img.isNull()) {
        m_failed << k;
    } else {
        const QPixmap pm = QPixmap::fromImage(img);
        m_ready.insert(k, new QPixmap(pm), qMax(1, pm.width() * pm.height() / 256));   // 4 bytes a pixel, in KB
        emit arrived(path);
    }
    next();
}

void Thumbs::trimCache(const QString& folder, qint64 above, qint64 to)
{
    QList<QFileInfo> files;
    qint64 total = 0;
    QDirIterator it(folder, {QStringLiteral("*.img")}, QDir::Files);
    while (it.hasNext()) {
        const QFileInfo f(it.next());
        files << f;
        total += f.size();
    }
    if (total <= above) return;
    std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) { return a.lastModified() < b.lastModified(); });
    for (const QFileInfo& f : std::as_const(files)) {
        if (total <= to) break;
        if (QFile::remove(f.filePath())) total -= f.size();
    }
}
