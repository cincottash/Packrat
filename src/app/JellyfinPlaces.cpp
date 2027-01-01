#include "JellyfinPlaces.h"

#include "DashParts.h"
#include "Dashboard.h"
#include "MenuHelp.h"
#include "ReadOnly.h"
#include "TailscaleDialogs.h"
#include "core/Format.h"
#include "core/JellyDetails.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QUrl>
#include <QVBoxLayout>

using namespace core::jelly;
using jellyparts::add;
using jellyparts::text;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
constexpr int kAtMost = 150;                                      // songs or episodes given to a player at once

bool isSeries(const Item& i) { return i.type == QLatin1String("Series"); }
// What a title may be, in the list of Fix Match: its name and year in bold with who says so at the right, and in grey what it
// is about.
class MatchLook : public QStyledItemDelegate {
public:
    explicit MatchLook(const QList<Match>* all, QObject* parent) : QStyledItemDelegate(parent), m_all(all) {}
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override { return QSize(200, QFontMetrics(o.font).height() * 3 + 18); }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& at) const override
    {
        if (at.row() >= m_all->size()) return;
        const Match& m = m_all->at(at.row());
        const bool on = o.state & QStyle::State_Selected;
        const QPalette& pal = o.palette;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (on || (o.state & QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(on ? pal.color(QPalette::Highlight) : dash::thin(pal, 0.07));
            p->drawRoundedRect(o.rect.adjusted(2, 1, -2, -1), 5, 5);
        }
        const QColor ink = on ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::WindowText), pale = on ? ink : dash::tone(pal, QStringLiteral("muted"));
        const QRect r = o.rect.adjusted(12, 7, -12, -7);
        const QFontMetrics fm(o.font);
        p->setPen(pale);
        p->drawText(QRect(r.left(), r.top(), r.width(), fm.height()), Qt::AlignRight | Qt::AlignVCenter, m.from);
        QFont bold = o.font;
        bold.setWeight(QFont::DemiBold);
        const int room = r.width() - fm.horizontalAdvance(m.from) - 16;
        p->setFont(bold);
        p->setPen(ink);
        p->drawText(QRect(r.left(), r.top(), room, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(bold).elidedText(at.data().toString(), Qt::ElideRight, room));
        p->setFont(o.font);
        p->setPen(pale);
        // Two lines of it, the second cut off where it ends.
        const QString about = m.about.isEmpty() ? QStringLiteral("No description.") : m.about.simplified();
        const QRect two(r.left(), r.top() + fm.height() + 3, r.width(), fm.height() * 2);
        p->drawText(two, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, fm.elidedText(about, Qt::ElideRight, r.width() * 2 - 40));
        p->restore();
    }

private:
    const QList<Match>* m_all;
};

bool isMany(const Item& i) { return i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Playlist") || i.type == QLatin1String("BoxSet") || i.type == QLatin1String("Season") || i.type == QLatin1String("MusicArtist"); }

}  // namespace

JellyActions::JellyActions(JellyfinClient& c, Settings& s, QWidget* page) : QObject(page), m_c(c), m_s(s), m_page(page)
{
    run = [](const QString& program, const QStringList& arguments) { return QProcess::startDetached(program, arguments); };
    browse = [](const QUrl& url) { QDesktopServices::openUrl(url); };
}

// ---------------------------------------------------------------------------------------------------------------
// Playing

QString JellyActions::player(bool* mpv)
{
    if (mpv) *mpv = false;
    static const QString vlc = [] {
        QString found = QStandardPaths::findExecutable(q("vlc"));
#ifdef Q_OS_WIN
        QStringList likely;
        for (const QSettings::Format f : {QSettings::Registry64Format, QSettings::Registry32Format}) likely << QSettings(q("HKEY_LOCAL_MACHINE\\SOFTWARE\\VideoLAN\\VLC"), f).value(q("InstallDir")).toString() + q("/vlc.exe");
        for (const char* folder : {"ProgramFiles", "ProgramFiles(x86)", "ProgramW6432"}) likely << qEnvironmentVariable(folder) + q("/VideoLAN/VLC/vlc.exe");
        for (const QString& one : std::as_const(likely))
            if (found.isEmpty() && one.size() > 8 && QFileInfo(one).isFile()) found = one;
#endif
        return found;
    }();
    if (!vlc.isEmpty()) return vlc;
    static const QString other = QStandardPaths::findExecutable(q("mpv"));
    if (mpv) *mpv = !other.isEmpty();
    return other;
}

QString JellyActions::playerName()
{
    bool mpv = false;
    return player(&mpv).isEmpty() ? QString() : mpv ? q("mpv") : q("VLC");
}

QList<JellyActions::Target> JellyActions::targets() const
{
    const QString name = playerName();
    QList<Target> l{{q("here"), q(APP_NAME), whyNotHere ? whyNotHere() : QString()}, {q("vlc"), QStringLiteral("%1 on This Computer").arg(name.isEmpty() ? q("VLC") : name), name.isEmpty() ? q("VLC isn't installed on this computer. It's free: videolan.org.") : QString()}, {q("browser"), q("Browser"), {}}};
    for (const Session& s : m_c.sessions()) {
        if (!s.control || !s.playsVideo || s.deviceId == m_c.deviceId()) continue;
        l << Target{s.id, s.device.isEmpty() ? s.client : s.device, {}};
    }
    return l;
}

QString JellyActions::usual() const
{
    const QList<Target> all = targets();
    for (const Target& t : all)
        if (t.id == (m_s.playVideosIn.isEmpty() ? q("here") : m_s.playVideosIn) && t.whyNot.isEmpty()) return t.id;
    for (const Target& t : all)
        if (t.whyNot.isEmpty()) return t.id;
    return q("browser");
}

void JellyActions::play(const Item& i, const QString& where, bool fromStart)
{
    const QString to = where.isEmpty() ? usual() : where;
    if (to == QLatin1String("browser")) return openInBrowser(i.id);
    if (!isSeries(i) && !isMany(i)) return start({i}, to, fromStart ? 0 : i.at);

    // A show goes on where it was left, or begins; everything else is played from its start to its end.
    const QPointer<JellyActions> self(this);
    const auto play = [self, to, fromStart](const QList<Item>& l) {
        if (!self) return;
        if (l.isEmpty()) emit self->said(q("There is nothing in it to play."), true);
        else self->start(l, to, fromStart ? 0 : l.first().at);
    };
    const auto failed = [self](const JellyfinClient::Answer& a) {
        if (self && !a.ok()) emit self->said(a.error, true);
        return !a.ok();
    };
    if (isSeries(i)) {
        m_c.get(q("/Shows/NextUp"), {{q("userId"), m_c.userId()}, {q("seriesId"), i.id}, {q("limit"), q("1")}}, [this, self, play, failed, i](const JellyfinClient::Answer& a) {
            if (!self || failed(a)) return;
            const QList<Item> next = parseItems(a.json()).items;
            if (!next.isEmpty()) return play(next);
            m_c.get(QStringLiteral("/Shows/%1/Episodes").arg(i.id), {{q("userId"), m_c.userId()}, {q("limit"), q("1")}}, [play, failed](const JellyfinClient::Answer& b) {
                if (!failed(b)) play(parseItems(b.json()).items);
            });
        });
        return;
    }
    const JellyfinClient::Query all{{q("userId"), m_c.userId()}, {q("parentId"), i.id}, {q("recursive"), q("true")}, {q("filters"), q("IsNotFolder")}, {q("sortBy"), i.type == QLatin1String("BoxSet") ? q("PremiereDate,SortName") : q("ParentIndexNumber,IndexNumber,SortName")}, {q("limit"), QString::number(kAtMost)}};
    if (i.type == QLatin1String("Playlist"))
        m_c.get(QStringLiteral("/Playlists/%1/Items").arg(i.id), {{q("userId"), m_c.userId()}, {q("limit"), QString::number(kAtMost)}}, [play, failed](const JellyfinClient::Answer& a) { if (!failed(a)) play(parseItems(a.json()).items); });
    else if (i.type == QLatin1String("MusicArtist"))
        m_c.get(q("/Items"), {{q("userId"), m_c.userId()}, {q("artistIds"), i.id}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Audio")}, {q("sortBy"), q("Album,ParentIndexNumber,IndexNumber")}, {q("limit"), QString::number(kAtMost)}}, [play, failed](const JellyfinClient::Answer& a) { if (!failed(a)) play(parseItems(a.json()).items); });
    else
        m_c.get(q("/Items"), all, [play, failed](const JellyfinClient::Answer& a) { if (!failed(a)) play(parseItems(a.json()).items); });
}

void JellyActions::start(const QList<Item>& items, const QString& where, qint64 at)
{
    const QString title = items.size() == 1 ? fullName(items.first()) : QStringLiteral("%1 and %2 more").arg(fullName(items.first())).arg(items.size() - 1);
    if (where == QLatin1String("here")) return void(emit playHere(items, double(at) / kTicks));
    if (where == QLatin1String("vlc")) return inPlayer(items, at);
    QStringList ids;
    for (const Item& i : items) ids << plainId(i.id);
    QString name = q("the device");
    for (const Target& t : targets())
        if (t.id == where) name = t.name;
    m_c.playOn(where, ids.join(QLatin1Char(',')), at, [self = QPointer<JellyActions>(this), title, name](bool ok, const QString& why) {
        if (self) emit self->said(ok ? QStringLiteral("%1 plays on %2.").arg(title, name) : why, !ok);
    });
}

void JellyActions::inPlayer(const QList<Item>& items, qint64 at)
{
    m_c.streamAddress(items.first(), [self = QPointer<JellyActions>(this), items, at](const QString& url) {
        if (!self) return;
        bool mpv = false;
        const QString program = player(&mpv), name = mpv ? q("mpv") : q("VLC"), title = fullName(items.first());
        QStringList args;
        for (qsizetype k = 0; k < items.size(); ++k) {
            // The others go the way the first one went: with the sign-in's token or without it.
            args << (k == 0 ? url : self->m_c.streamLike(url, items.at(k)));
            if (mpv) continue;
            if (k == 0 && at > 0) args << QStringLiteral(":start-time=%1").arg(at / kTicks);
            args << QStringLiteral(":meta-title=%1").arg(fullName(items.at(k)));
        }
        if (mpv) {
            if (items.size() == 1) args.prepend(QStringLiteral("--force-media-title=%1").arg(title));
            if (at > 0) args.prepend(QStringLiteral("--start=%1").arg(at / kTicks));
        }
        const bool ok = self->run(program, args);
        emit self->said(ok ? QStringLiteral("%1 opens in %2%3.").arg(title, name, at > 0 ? QStringLiteral(" at %1").arg(clock(at)) : QString()) : QStringLiteral("%1 couldn't be started.").arg(name), !ok);
    });
}

QString JellyActions::readOnly() const
{
    const QString host = QUrl(m_c.address()).host();
    for (const core::SshProfile& p : m_s.servers)
        if (!host.isEmpty() && (p.host.compare(host, Qt::CaseInsensitive) == 0 || p.tailscaleHost.compare(host, Qt::CaseInsensitive) == 0))
            if (const QString why = ReadOnly::why(p.name); !why.isEmpty()) return why;
    return {};
}

QString JellyActions::whyNotEdit() const
{
    if (!m_c.isSignedIn()) return q("Sign in first.");
    if (!m_c.isAdmin()) return q("Only administrators can do that.");
    return readOnly();
}

void JellyActions::openInBrowser(const QString& id) { browse(QUrl(m_c.pageAddress(id))); }

void JellyActions::showInFiles(const Item& i)
{
    if (!i.path.isEmpty()) return void(emit fileWanted(i.path));
    // (the lists don't bring the paths)
    m_c.get(q("/Items/") + i.id, {{q("userId"), m_c.userId()}}, [self = QPointer<JellyActions>(this)](const JellyfinClient::Answer& a) {
        if (!self) return;
        const Item whole = parseItem(a.json().object());
        if (!a.ok()) emit self->said(a.error, true);
        else if (whole.path.isEmpty()) emit self->said(self->m_c.isAdmin() ? q("It has no file or folder of its own.") : q("Jellyfin tells the folder only to administrators."), true);
        else emit self->fileWanted(whole.path);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Marking

void JellyActions::setPlayed(const Item& i, bool on)
{
    m_c.setPlayed(i.id, on, [self = QPointer<JellyActions>(this), i, on](bool ok, const QString& why) {
        if (!self) return;
        if (!ok) return void(emit self->said(why, true));
        Item now = i;
        now.played = on;
        now.at = 0;
        if (on) now.unplayed = 0;
        else if (now.folder) now.unplayed = qMax(1, now.children);
        emit self->changed(now);
        const bool sound = i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Audio");
        emit self->said(QStringLiteral("%1 is marked as %2 now.").arg(i.name, sound ? on ? q("played") : q("not played") : on ? q("watched") : q("unwatched")), false);
    });
}

void JellyActions::setFavorite(const Item& i, bool on)
{
    m_c.setFavorite(i.id, on, [self = QPointer<JellyActions>(this), i, on](bool ok, const QString& why) {
        if (!self) return;
        if (!ok) return void(emit self->said(why, true));
        Item now = i;
        now.favorite = on;
        emit self->changed(now);
        emit self->said(on ? QStringLiteral("%1 is one of your favorites now.").arg(i.name) : QStringLiteral("%1 isn't a favorite any more.").arg(i.name), false);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Its menu

void JellyActions::addTargets(QMenu* m, const Item& i)
{
    const QString last = usual();
    for (const Target& t : targets()) {
        const bool here = t.id == QLatin1String("here");
        const QString name = here ? q("Play Here") : t.name;
        QAction* a = add(m, t.id == last ? QStringLiteral("%1 (Default)").arg(name) : name, t.whyNot, [this, i, id = t.id] { play(i, id); });
        a->setCheckable(true);
        a->setChecked(t.id == last);
        if (!here) continue;
        if (i.at > 0) add(m, q("Play Here From the Start"), t.whyNot, [this, i] { play(i, q("here"), true); });
        m->addSeparator();
    }
    m->addSeparator();
    m->addAction(q("Change the Default…"), m, [this] { emit defaultWanted(); });
}

void JellyActions::addElsewhere(QMenu* m, const Item& i)
{
    for (const Target& t : targets()) {
        if (t.id == QLatin1String("here")) continue;
        add(m, t.name, t.whyNot, [this, i, id = t.id] {
            play(i, id);
            emit leftHere(id != QLatin1String("browser"));
        });
    }
}

QMenu* JellyActions::menuFor(const Item& i)
{
    auto* m = new QMenu(m_page);
    const QPointer<JellyActions> self(this);
    m->addAction(q("&Open"), m, [this, i] { emit openWanted(i); });
    const bool plays = i.plays() || isSeries(i) || (isMany(i) && !i.empty);
    if (plays) {
        m->addAction(i.at > 0 ? QStringLiteral("&Continue at %1").arg(clock(i.at)) : isSeries(i) ? q("&Play the Next Episode") : q("&Play"), m, [this, i] { play(i); });
        if (i.at > 0) m->addAction(q("Play From the &Start"), m, [this, i] { play(i, {}, true); });
        QMenu* on = m->addMenu(q("Play O&n"));
        on->setToolTipsVisible(true);
        addTargets(on, i);
    }
    m->addSeparator();
    if (i.type != QLatin1String("Person")) {
        if (i.type != QLatin1String("MusicArtist") && i.type != QLatin1String("Playlist") && !i.empty) m->addAction(i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Audio") ? i.played ? q("Mark as &Not Played") : q("Mark as &Played") : i.played ? q("Mark as &Unwatched") : q("Mark as &Watched"), m, [this, i] { setPlayed(i, !i.played); });
        m->addAction(i.favorite ? q("Remove From &Favorites") : q("Add to &Favorites"), m, [this, i] { setFavorite(i, !i.favorite); });
        m->addSeparator();
        add(m, q("Show in F&iles"), m_c.isAdmin() || !i.path.isEmpty() ? QString() : q("Jellyfin tells the folder only to administrators."), [this, i] { showInFiles(i); }, q("Opens its folder on the Files page."));
    }
    addOthers(m, i);
    return m;
}

void JellyActions::addOthers(QMenu* m, const Item& i)
{
    const QString admin = m_c.isAdmin() ? QString() : q("Only administrators can do that.");
    if (canMatch(i)) add(m, q("Fix &Match…"), admin, [this, i] { fixMatch(i); }, q("Choose which title this is, when Jellyfin took it for another one."));
    if (details::offered(i.type)) add(m, q("Pictures and &Details…"), whyNotEdit(), [this, i] { emit detailsWanted(i); }, q("Another poster, title or text, and the collections it is in."));
    if (i.type != QLatin1String("Person")) {
        add(m, q("&Refresh…"), admin, [this, i] { refresh(i); }, q("Jellyfin looks for its facts and pictures again."));
        if (i.type == QLatin1String("BoxSet")) add(m, q("&Delete Collection…"), whyNotEdit(), [this, i] { deleteSet(i); }, q("Only the collection goes. Its films stay."));
        m->addSeparator();
    }
    m->addAction(q("Open in &Browser"), m, [this, i] { openInBrowser(i.id); });
}

// ---------------------------------------------------------------------------------------------------------------
// Refresh, Fix Match

void JellyActions::refresh(const Item& i)
{
    auto* d = new AskDialog(QStringLiteral("Refresh %1").arg(heading(i)), q("Refresh"), m_page->window());
    d->setBusyText(q("Asking Jellyfin…"));
    d->say(q("What should Jellyfin do?"));
    auto* missing = new QRadioButton(q("Look for What Is Missing"));
    auto* all = new QRadioButton(q("Replace All Facts and Pictures"));
    auto* files = new QRadioButton(q("Look for New and Changed Files"));
    missing->setChecked(true);
    for (QRadioButton* b : {missing, all, files}) d->body()->addWidget(b);
    if (!i.folder) files->hide();
    d->say(q("Your media files stay as they are."), true);
    d->setWork([this, i, all, files](JellyfinClient::Done done) {
        const bool replace = all->isChecked();
        const QString mode = files->isChecked() ? q("Default") : q("FullRefresh"), yes = replace ? q("true") : q("false");
        m_c.change("POST", QStringLiteral("/Items/%1/Refresh").arg(i.id), {{q("metadataRefreshMode"), mode}, {q("imageRefreshMode"), mode}, {q("replaceAllMetadata"), yes}, {q("replaceAllImages"), yes}}, {}, {},
                   [self = QPointer<JellyActions>(this), i, done](bool ok, const QString& why) {
                       done(ok, why);
                       if (!self || !ok) return;
                       emit self->said(QStringLiteral("Jellyfin is looking at %1 again.").arg(heading(i)), false);
                       QTimer::singleShot(6000, self, [self, id = i.id] { emit self->renewed(id); });
                   });
    });
    d->open();
}

// ---- a collection is deleted, and made again ----

struct JellyActions::KeptSet {
    struct One {
        QString kind;                                             // "Primary", "Backdrop/1"
        QByteArray bytes, type;
    };
    QJsonObject item;
    QStringList ids, types;                                       // of what was in it
    QList<One> pictures;
    QStringList missing;                                          // what couldn't be brought back
    QString name() const { return item.value(q("Name")).toString(); }
    QString films() const { return details::membersText(int(ids.size()), types); }
};

void JellyActions::deleteSet(const Item& i)
{
    if (i.type != QLatin1String("BoxSet") || !whyNotEdit().isEmpty()) return;
    const QPointer<JellyActions> self(this);
    m_c.askCollection(i.id, [self, i = i](bool may, const QString& why, const QJsonObject& now, const QJsonArray& members) mutable {
        if (!self) return;
        if (const QString name = now.value(q("Name")).toString(); !name.isEmpty()) i.name = name;
        if (!may) return void(emit self->said(QStringLiteral("%1 can't be deleted. %2").arg(i.name, why), true));
        QStringList types;
        for (const QJsonValue& v : members)
            if (const QString t = v.toObject().value(q("Type")).toString(); !types.contains(t)) types << t;
        auto* d = new AskDialog(q("Delete Collection"), q("Delete Collection"), self->m_page->window(), true);
        d->setObjectName(q("deleteSet"));
        d->setBusyText(q("Keeping its pictures for Undo, then deleting it…"));
        d->question(QStringLiteral("Delete the collection %1?").arg(i.name),
                    members.isEmpty() ? q("Nothing is in it. Undo makes it again.")
                                      : QStringLiteral("Only the collection goes. %1, with everything Jellyfin knows about %2. Undo makes it again with the same titles, texts and pictures.")
                                            .arg(members.size() == 1 ? QStringLiteral("Its %1 stays").arg(details::membersText(1, types).section(QLatin1Char(' '), 1)) : QStringLiteral("Its %1 stay").arg(details::membersText(int(members.size()), types)), members.size() == 1 ? q("it") : q("them")));
        d->setWork([self, i](JellyfinClient::Done done) {
            if (!self) return;
            auto k = std::make_shared<KeptSet>();
            const auto go = [self, i, k, done] {
                if (!self) return;
                self->m_c.deleteCollection(i.id, [self, i, k, done](bool ok, const QString& no, const QJsonObject& item, const QJsonArray& in) {
                    if (!self) return;
                    if (!ok) return done(false, no);
                    k->item = item;
                    for (const QJsonValue& v : in) {
                        k->ids << v.toObject().value(q("Id")).toString();
                        if (const QString t = v.toObject().value(q("Type")).toString(); !k->types.contains(t)) k->types << t;
                    }
                    done(true, {});
                    emit self->setGone(i.id);
                    emit self->setsChanged();
                    emit self->undoable(QStringLiteral("The collection %1 is deleted. %2").arg(i.name, k->ids.isEmpty() ? q("Nothing was in it.") : k->ids.size() == 1 ? q("What was in it stays.") : QStringLiteral("The %1 stay.").arg(k->films())),
                                        QStringLiteral("Deleting %1").arg(i.name), [self, k] { if (self) self->bringBackSet(k); });
                });
            };
            // Its own pictures first: they go with it, and without them Undo would bring back less than there was.
            self->m_c.get(q("/Items/") + i.id, {{q("userId"), self->m_c.userId()}}, [self, i, k, go, done](const JellyfinClient::Answer& a) {
                if (!self) return;
                if (!a.ok()) return done(false, a.error);
                k->item = a.json().object();
                QStringList kinds = k->item.value(q("ImageTags")).toObject().keys();
                const qsizetype backs = details::backdropsOf(k->item).size();
                for (qsizetype n = 0; n < backs; ++n) kinds << QStringLiteral("Backdrop/%1").arg(n);
                self->keepPictures(k, kinds, [go, done](bool ok, const QString& no) { ok ? go() : done(false, q("Its pictures couldn't be kept for Undo, so it stays. ") + no); });
            });
        });
        d->open();
    });
}

void JellyActions::keepPictures(std::shared_ptr<KeptSet> k, QStringList kinds, JellyfinClient::Done then)
{
    if (kinds.isEmpty()) return then(true, {});
    const QString kind = kinds.takeFirst(), id = k->item.value(q("Id")).toString();
    m_c.pictureFile({id, kind, details::tagOf(k->item, kind.section(QLatin1Char('/'), 0, 0))}, [self = QPointer<JellyActions>(this), k, kinds, kind, then](const JellyfinClient::Answer& a, const QByteArray& type) {
        if (!self) return;
        if (!a.ok()) return then(false, a.error);
        k->pictures << KeptSet::One{kind, a.body, type.isEmpty() ? QByteArray("image/jpeg") : type};
        self->keepPictures(k, kinds, then);
    });
}

void JellyActions::bringBackSet(std::shared_ptr<KeptSet> k)
{
    if (const QString why = whyNotEdit(); !why.isEmpty()) return void(emit said(why, true));
    k->missing.clear();
    m_c.send("POST", q("/Collections"), {{q("name"), k->name()}}, {}, [self = QPointer<JellyActions>(this), k](const JellyfinClient::Answer& a) {
        if (!self) return;
        const QString id = a.json().object().value(q("Id")).toString();
        if (!a.ok() || id.isEmpty()) {
            emit self->undoable(QStringLiteral("The collection %1 couldn't be made again. %2").arg(k->name(), a.ok() ? q("Jellyfin's answer couldn't be read.") : a.error), QStringLiteral("Deleting %1").arg(k->name()), [self, k] { if (self) self->bringBackSet(k); });
            return;
        }
        self->fillSet(k, id, k->ids);
    }, 60000);
}

// Forty at a time (they stand in the address of the call). One that Jellyfin doesn't have any more lets the whole call fail: then
// each is sent alone.
void JellyActions::fillSet(std::shared_ptr<KeptSet> k, const QString& id, QStringList ids)
{
    if (ids.isEmpty()) return dressSet(k, id);
    const QStringList now = ids.mid(0, 40);
    m_c.send("POST", QStringLiteral("/Collections/%1/Items").arg(id), {{q("ids"), now.join(QLatin1Char(','))}}, {}, [self = QPointer<JellyActions>(this), k, id, now, rest = ids.mid(40)](const JellyfinClient::Answer& a) {
        if (!self) return;
        if (a.ok()) return self->fillSet(k, id, rest);
        const auto lost = std::make_shared<int>(0), left = std::make_shared<int>(int(now.size()));
        for (const QString& one : now)
            self->m_c.send("POST", QStringLiteral("/Collections/%1/Items").arg(id), {{q("ids"), one}}, {}, [self, k, id, rest, lost, left](const JellyfinClient::Answer& b) {
                if (!b.ok()) ++*lost;
                if (--*left > 0 || !self) return;
                if (*lost > 0) k->missing << core::fmt::countOf(*lost, q("title"), q("titles"));
                self->fillSet(k, id, rest);
            }, 60000);
    }, 60000);
}

// Its texts, as they were.
void JellyActions::dressSet(std::shared_ptr<KeptSet> k, const QString& id)
{
    m_c.get(q("/Items/") + id, {{q("userId"), m_c.userId()}}, [self = QPointer<JellyActions>(this), k, id](const JellyfinClient::Answer& a) {
        if (!self) return;
        const QJsonObject fresh = a.json().object(), whole = details::likeBefore(fresh, k->item);
        if (!a.ok() || fresh.isEmpty()) {
            k->missing << q("its texts");
            return self->picturesBack(k, id, 0);
        }
        if (whole == fresh) return self->picturesBack(k, id, 0);
        self->m_c.send("POST", q("/Items/") + id, {}, QJsonDocument(whole).toJson(QJsonDocument::Compact), [self, k, id](const JellyfinClient::Answer& b) {
            if (!self) return;
            if (!b.ok()) k->missing << q("its texts");
            self->picturesBack(k, id, 0);
        }, 60000);
    });
}

void JellyActions::picturesBack(std::shared_ptr<KeptSet> k, const QString& id, int from)
{
    if (from >= k->pictures.size()) {
        emit said(k->missing.isEmpty() ? QStringLiteral("The collection %1 is back%2.").arg(k->name(), k->ids.isEmpty() ? QString() : QStringLiteral(", with %1").arg(k->films()))
                                       : QStringLiteral("The collection %1 is back, but without %2.").arg(k->name(), details::list(k->missing)), !k->missing.isEmpty());
        emit setsChanged();
        return;
    }
    const KeptSet::One& one = k->pictures.at(from);
    m_c.sendPicture(id, one.kind.section(QLatin1Char('/'), 0, 0), one.type, one.bytes, [self = QPointer<JellyActions>(this), k, id, from](bool ok, const QString&) {
        if (!self) return;
        if (!ok && !k->missing.contains(q("all of its pictures"))) k->missing << q("all of its pictures");
        self->picturesBack(k, id, from + 1);
    });
}

bool JellyActions::canMatch(const Item& i) { return i.type == QLatin1String("Movie") || i.type == QLatin1String("Series") || i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("MusicArtist") || i.type == QLatin1String("BoxSet"); }

void JellyActions::fixMatch(const Item& i)
{
    auto* d = new AskDialog(QStringLiteral("Fix the Match of %1").arg(heading(i)), q("Use This One"), m_page->window());
    d->setObjectName(q("fixMatch"));
    d->setBusyText(q("Jellyfin is fetching its facts and pictures. That can take half a minute…"));
    d->setMinimumWidth(620);
    if (!i.path.isEmpty()) d->say(i.path, true);
    auto* form = new QFormLayout;
    auto* name = new QLineEdit(i.name);
    auto* year = new QLineEdit(i.year > 0 ? QString::number(i.year) : QString());
    year->setValidator(new QRegularExpressionValidator(QRegularExpression(q("\\d{0,4}")), year));
    auto* id = new QLineEdit;
    id->setPlaceholderText(q("tt0017925, or its page's address"));
    id->setToolTip(q("Finds exactly this one, whatever the name is."));
    form->addRow(q("Name"), name);
    form->addRow(q("Year"), year);
    const bool video = i.type == QLatin1String("Movie") || i.type == QLatin1String("Series");
    if (video) form->addRow(q("IMDb ID"), id);
    d->body()->addLayout(form);
    auto* look = new QPushButton(q("Search"));
    look->setAutoDefault(false);
    auto* found = new QListWidget;
    found->setObjectName(q("matches"));
    found->setMinimumHeight(250);
    found->setMouseTracking(true);
    found->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    found->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto* state = text(q("Search, then choose the right one."), "muted");
    auto* row = new QHBoxLayout;
    row->addWidget(state, 1);
    row->addWidget(look);
    d->body()->addLayout(row);
    d->body()->addWidget(found, 1);
    d->setReady(false, q("Choose one in the list first."));
    auto matches = std::make_shared<QList<Match>>();
    found->setItemDelegate(new MatchLook(matches.get(), found));
    connect(found, &QObject::destroyed, this, [matches] {});      // (its look reads them as long as the list is there)
    const QPointer<AskDialog> open(d);
    const auto wrong = [state](const QString& why) {              // in red under the fields; empty: not any more
        state->setText(why);
        state->setObjectName(why.isEmpty() ? q("muted") : QString());
        state->setProperty("tone", why.isEmpty() ? QVariant() : QVariant(q("err")));
        state->style()->unpolish(state);
        state->style()->polish(state);
    };
    const auto search = [this, open, i, name, year, id, found, state, look, matches, wrong] {
        QJsonObject info{{q("Name"), name->text().trimmed()}};
        if (year->text().trimmed().toInt() > 0) info[q("Year")] = year->text().trimmed().toInt();
        static const QRegularExpression imdb(q("tt\\d{5,}"));
        const auto typed = imdb.match(id->text());
        if (!id->text().trimmed().isEmpty() && !typed.hasMatch()) {
            wrong(q("That isn't an IMDb ID. It looks like tt0017925, and it is in the address of the title's page."));
            return id->setFocus();
        }
        if (typed.hasMatch()) info[q("ProviderIds")] = QJsonObject{{q("Imdb"), typed.captured()}};
        else if (name->text().trimmed().isEmpty()) {
            wrong(q("Type a name first."));
            return name->setFocus();
        }
        wrong({});
        look->setEnabled(false);
        state->setText(q("Searching…"));
        m_c.send("POST", q("/Items/RemoteSearch/") + i.type, {}, QJsonDocument(QJsonObject{{q("SearchInfo"), info}, {q("ItemId"), i.id}, {q("IncludeDisabledProviders"), true}}).toJson(QJsonDocument::Compact),
                 [open, found, state, look, matches, wrong, byId = typed.hasMatch(), byYear = info.contains(q("Year"))](const JellyfinClient::Answer& a) {
                     if (!open) return;
                     look->setEnabled(true);
                     found->clear();
                     *matches = parseMatches(a.json());
                     for (const Match& m : std::as_const(*matches)) {
                         auto* it = new QListWidgetItem(m.name + (m.year > 0 ? QStringLiteral(" (%1)").arg(m.year) : QString()), found);
                         it->setToolTip(m.about);
                     }
                     if (!a.ok()) return wrong(a.error);
                     state->setText(!matches->isEmpty() ? q("Choose the right one.") : (byId ? q("Nothing was found for this IMDb ID.") : byYear ? q("Nothing was found. Try less of the name, or leave the year out.") : q("Nothing was found. Try less of the name.")) + q(" Or look at Admin > Logs: a source may not have answered."));
                 }, 60000);
    };
    connect(look, &QPushButton::clicked, d, search);
    for (QLineEdit* e : {name, year, id}) connect(e, &QLineEdit::returnPressed, d, search);
    d->okButton()->setAutoDefault(false);
    d->okButton()->setDefault(false);
    connect(found, &QListWidget::currentRowChanged, d, [d](int r) { d->setReady(r >= 0, q("Choose one in the list first.")); });
    connect(found, &QListWidget::itemActivated, d, [d] { if (d->okButton()->isEnabled()) d->okButton()->click(); });      // a double-click, or Enter
    d->setWork([this, i, found, matches, others = QList<QPointer<QWidget>>{name, year, id, look, found}](JellyfinClient::Done said) {
        const int r = found->currentRow();
        if (r < 0 || r >= matches->size()) return said(false, q("Choose one in the list first."));
        // Meanwhile nothing else can be chosen or searched for: the row that is marked is the one that is taken.
        const auto may = [others](bool on) {
            for (QWidget* w : others)
                if (w) w->setEnabled(on);
        };
        may(false);
        const JellyfinClient::Done done = [said, may](bool ok, const QString& why) {
            may(true);
            said(ok, why);
        };
        m_c.send("POST", q("/Items/RemoteSearch/Apply/") + i.id, {{q("replaceAllImages"), q("true")}}, QJsonDocument(matches->at(r).all).toJson(QJsonDocument::Compact),
                 [self = QPointer<JellyActions>(this), done, i, title = matches->at(r).name](const JellyfinClient::Answer& a) {
                     done(a.ok(), a.error);
                     if (!self || !a.ok()) return;
                     emit self->said(QStringLiteral("It is %1 now.").arg(title), false);
                     emit self->renewed(i.id);
                 }, 120000);
    });
    d->open();
    name->setFocus();
    search();
}

// ---------------------------------------------------------------------------------------------------------------
// A place

JellyPlace::JellyPlace(JellyfinClient& c, Settings& s, JellyActions& a, const QString& key, const QList<Need>& needs) : m_c(c), m_s(s), m_do(a), m_needs(needs)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_board = new Dashboard(s, key);
    v->addWidget(m_board);
    connect(m_board, &Dashboard::changed, this, &JellyPlace::settingsChanged);
    connect(m_board->grid(), &DashGrid::shownChanged, this, [this](const QString&) {
        look();
        refill();
    });
    connect(&c, &JellyfinClient::changed, this, [this](int part) {
        for (const Need& n : std::as_const(m_needs))
            if (n.part == part) return refill();
    });
}

void JellyPlace::start() { m_board->start(); }

void JellyPlace::askAgain(JellyfinClient::Part p)
{
    m_asked[p].start();
    m_c.load(p);
}

void JellyPlace::reveal(const QString& card)
{
    QFrame* c = m_board->grid()->card(card);
    if (!c || m_board->grid()->columns() == DashGrid::kColumns) return;   // side by side: it is there already
    const int high = m_board->area()->viewport()->height();
    QScrollBar* bar = m_board->area()->verticalScrollBar();
    if (const int need = c->y() + qMin(c->height(), high * 2 / 3) - high; need > bar->value()) bar->setValue(need);
}

void JellyPlace::look()
{
    for (const Need& n : std::as_const(m_needs)) askAgain(n.part);
}

void JellyPlace::tick()
{
    for (const Need& n : std::as_const(m_needs)) {
        int every = n.every;
        if (every <= 0) continue;
        if (n.part == JellyfinClient::Tasks)                      // while one runs, its bar moves
            for (const Task& t : m_c.tasks())
                if (t.running) every = qMin(every, 3);
        QElapsedTimer& at = m_asked[n.part];
        if (!at.isValid() || at.elapsed() >= every * 1000 - 200) askAgain(n.part);
    }
}

JellyfinClient::Done JellyPlace::told(const QString& good)
{
    return [self = QPointer<JellyPlace>(this), good](bool ok, const QString& why) {
        if (self && !(ok && good.isEmpty())) emit self->said(ok ? good : why, !ok);
    };
}

AskDialog* JellyPlace::ask(const QString& title, const QString& yes, bool danger)
{
    auto* d = new AskDialog(title, yes, window(), danger);
    d->setBusyText(q("Asking Jellyfin…"));
    return d;
}

AskDialog* JellyPlace::sure(const QString& title, const QString& words, const QString& yes, std::function<void(JellyfinClient::Done)> work, bool danger)
{
    AskDialog* d = ask(title, yes, danger);
    d->say(words);
    d->setWork(std::move(work));
    d->open();
    return d;
}

jellyparts::List* JellyPlace::list(QVBoxLayout* into, const jellyparts::List::Shape& shape)
{
    auto* l = new jellyparts::List(m_s, shape);
    into->addWidget(l, 1);
    connect(l, &jellyparts::List::settingsChanged, this, &JellyPlace::settingsChanged);
    return l;
}
