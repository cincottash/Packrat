#include "AutoLibrary.h"

#include "JellyfinClient.h"
#include "core/Jellyfin.h"
#include "core/LibraryCheck.h"
#include "core/ReleaseName.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QThreadPool>

#include <algorithm>
#include <utility>

namespace ad = core::autodl;

namespace {

inline QString q(const char* s) { return QString::fromLatin1(s); }

// "bonanza 1959" for a show of 1959 is "bonanza": Jellyfin has the year in some names.
QString plainOf(const QString& name, int year)
{
    QString n = core::normalizeTitle(name);
    if (const QString y = QLatin1Char(' ') + QString::number(year); year > 0 && n.endsWith(y) && n.size() > y.size()) n.chop(y.size());
    return n;
}

QString searchWord(const QString& plain)                     // the longest word finds it whatever the signs between them are
{
    QString best;
    for (const QString& w : plain.split(QLatin1Char(' ')))
        if (w.size() > best.size()) best = w;
    return best;
}

}  // namespace

AutoLibrary::AutoLibrary(QObject* parent) : QObject(parent) {}

void AutoLibrary::setJellyfin(JellyfinClient* c)
{
    m_jelly = c;
    if (!c) return;
    connect(c, &JellyfinClient::stateChanged, this, &AutoLibrary::stateChanged);
}

void AutoLibrary::show(const ad::Library& l)
{
    m_shown = true;
    m_now = l;
    emit changed();
}

QString AutoLibrary::waits(const QString& plain) const
{
    if (m_shown || !m_jelly || !m_jelly->isSignedIn()) return {};
    const QDateTime at = m_known.value(plain).at;
    if (m_jelly->state() == JellyfinClient::Ready && at.isValid() && at.secsTo(QDateTime::currentDateTime()) < kOld) return {};
    if (m_jelly->state() == JellyfinClient::Asking || (m_jelly->state() == JellyfinClient::Ready && isAsking())) return QStringLiteral("Jellyfin is being asked what it has.");
    return QStringLiteral("Waits for Jellyfin: without it, Packrat can't tell what is in the library already.");
}

void AutoLibrary::stateChanged()
{
    if (m_shown) return;
    if (!m_jelly->isSignedIn()) {                            // another server may be next
        ++m_round;
        m_running = 0;
        m_queue.clear();
        m_known.clear();
        m_failed.clear();
    } else if (m_jelly->state() == JellyfinClient::Ready) {
        m_failed.clear();
        QStringList again(m_wanted.cbegin(), m_wanted.cend());
        want(again);
    }
    put();
    emit changed();
}

void AutoLibrary::want(const QStringList& titles)
{
    if (m_shown) return;
    if (m_jelly) m_jelly->wake();
    const QDateTime now = QDateTime::currentDateTime();
    for (const QString& t : titles) {
        const QString plain = core::normalizeTitle(t);
        if (plain.isEmpty()) continue;
        m_wanted.insert(plain);
        if (!m_jelly || m_jelly->state() != JellyfinClient::Ready || m_queue.contains(plain)) continue;
        const QDateTime at = m_known.value(plain).at, bad = m_failed.value(plain);
        if ((at.isValid() && at.secsTo(now) < kOld) || (bad.isValid() && bad.secsTo(now) < 60)) continue;
        m_queue << plain;
    }
    if (!m_jelly || !m_jelly->isSignedIn()) readCheck();
    next();
}

void AutoLibrary::next()
{
    while (m_running < 2 && !m_queue.isEmpty()) ask(m_queue.takeFirst());
}

void AutoLibrary::ask(const QString& plain)
{
    ++m_running;
    m_jelly->get(q("/Items"),
                 {{q("userId"), m_jelly->userId()}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Series,Movie")}, {q("searchTerm"), searchWord(plain)}, {q("limit"), q("300")}, {q("enableImages"), q("false")}},
                 [self = QPointer<AutoLibrary>(this), plain, round = m_round](const JellyfinClient::Answer& a) {
                     if (!self || round != self->m_round) return;
                     if (!a.ok()) return self->failed(plain);
                     auto k = std::make_shared<Known>();
                     QStringList series;
                     for (const core::jelly::Item& i : core::jelly::parseItems(a.json()).items) {
                         if (plainOf(i.name, i.year) != plain) continue;
                         if (i.type == q("Series")) {
                             series << i.id;
                             if (k->show.name.isEmpty()) k->show.name = i.name;
                         } else {
                             k->films.insert(QStringLiteral("%1|%2").arg(plain).arg(i.year), i.name);
                         }
                     }
                     self->episodes(plain, k, series);
                 });
}

void AutoLibrary::episodes(const QString& plain, const std::shared_ptr<Known>& k, QStringList series)
{
    if (series.isEmpty()) return known(plain, *k);
    const QString id = series.takeFirst();
    m_jelly->get(QStringLiteral("/Shows/%1/Episodes").arg(id), {{q("userId"), m_jelly->userId()}, {q("enableImages"), q("false")}},
                 [self = QPointer<AutoLibrary>(this), plain, k, series, round = m_round](const JellyfinClient::Answer& a) {
                     if (!self || round != self->m_round) return;
                     if (!a.ok()) return self->failed(plain);
                     const QDateTime now = QDateTime::currentDateTime();
                     QHash<int, QSet<int>> told;             // Jellyfin's own list of what isn't there, if it keeps one
                     for (const QJsonValue& v : a.json().object().value(q("Items")).toArray()) {
                         const QJsonObject o = v.toObject();
                         const int s = o.value(q("ParentIndexNumber")).toInt(-1), e = o.value(q("IndexNumber")).toInt(-1), last = o.value(q("IndexNumberEnd")).toInt(e);
                         if (s < 0 || e < 0) continue;
                         const bool gap = o.value(q("LocationType")).toString() == q("Virtual");
                         const QDateTime aired = QDateTime::fromString(o.value(q("PremiereDate")).toString(), Qt::ISODate);
                         for (int n = e; n <= qBound(e, last, e + 50); ++n) {
                             if (!gap) k->show.have[s].insert(n);
                             else if (aired.isValid() && aired < now) told[s].insert(n);
                         }
                     }
                     for (auto it = k->show.have.cbegin(); it != k->show.have.cend(); ++it) {
                         if (it.key() == 0 || it.key() >= 1900 || it->isEmpty()) continue;
                         const int least = *std::min_element(it->cbegin(), it->cend()), most = *std::max_element(it->cbegin(), it->cend());
                         for (int n = least > 30 ? least : 1; n < most && most < 5000; ++n) told[it.key()].insert(n);
                     }
                     for (auto it = told.cbegin(); it != told.cend(); ++it)
                         for (const int n : *it)
                             if (!k->show.have.value(it.key()).contains(n)) k->show.missing[it.key()].insert(n);
                     for (auto it = k->show.have.cbegin(); it != k->show.have.cend(); ++it)      // (of two shows of one name)
                         if (k->show.missing.contains(it.key())) k->show.missing[it.key()] -= *it;
                     self->episodes(plain, k, series);
                 },
                 30000);
}

void AutoLibrary::known(const QString& plain, const Known& k)
{
    m_running = qMax(0, m_running - 1);
    Known n = k;
    n.at = QDateTime::currentDateTime();
    m_known.insert(plain, n);
    m_failed.remove(plain);
    put();
    next();
    emit changed();
}

void AutoLibrary::failed(const QString& plain)
{
    m_running = qMax(0, m_running - 1);
    m_failed.insert(plain, QDateTime::currentDateTime());
    next();
    emit changed();
}

void AutoLibrary::put()
{
    if (m_shown) return;
    if (!m_jelly || !m_jelly->isSignedIn()) {
        m_now = m_check;
        return;
    }
    ad::Library l;
    l.server = m_jelly->info().name;
    if (l.server.isEmpty()) l.server = QStringLiteral("Jellyfin");
    for (auto it = m_known.cbegin(); it != m_known.cend(); ++it) {
        l.from = ad::Library::Server;
        l.asked.insert(it.key());
        if (!it->show.name.isEmpty()) l.shows.insert(it.key(), it->show);
        l.films.insert(it->films);
    }
    m_now = l;
}

ad::Library AutoLibrary::fromCheck(const QByteArray& file)
{
    ad::Library best;
    QDateTime at;
    static const QRegularExpression number(q("(\\d+)(?: to (\\d+))?"));
    for (const QJsonValue& v : QJsonDocument::fromJson(file).object().value(q("servers")).toArray()) {
        const core::check::Report r = core::check::Report::fromJson(v.toObject().value(q("last")).toObject());
        if (!r.at.isValid() || (at.isValid() && r.at < at)) continue;
        at = r.at;
        best = ad::Library();
        best.from = ad::Library::Check;
        best.server = r.server.isEmpty() ? v.toObject().value(q("server")).toString() : r.server;
        for (const core::check::Finding& f : r.findings) {
            if (f.kind != core::check::Kind::Episodes) continue;
            const int season = f.what.section(QLatin1Char(' '), -1).toInt();
            if (season <= 0) continue;
            ad::Show& s = best.shows[plainOf(f.name, f.year)];
            s.name = f.name;
            for (auto it = number.globalMatch(f.missing); it.hasNext();) {
                const auto m = it.next();
                const int from = m.captured(1).toInt(), to = qMax(from, m.captured(2).toInt());
                for (int e = from; e <= qMin(to, from + 500); ++e) s.missing[season].insert(e);
            }
        }
    }
    return best;
}

void AutoLibrary::readCheck()
{
    if (m_checkRead || m_reading || m_checkFile.isEmpty()) return;
    m_reading = true;
    QThreadPool::globalInstance()->start([self = QPointer<AutoLibrary>(this), path = m_checkFile] {
        QFile f(path);
        const ad::Library l = f.open(QIODevice::ReadOnly) ? fromCheck(f.readAll()) : ad::Library();
        QMetaObject::invokeMethod(qApp, [self, l] {
            if (!self) return;
            self->m_reading = false;
            self->m_checkRead = true;
            self->m_check = l;
            self->put();
            emit self->changed();
        });
    });
}
