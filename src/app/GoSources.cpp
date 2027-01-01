// What the pages and the window have to offer to Go to Anything (GoSource.h): one goEntries() for each, all of them here.
#include "GoSource.h"

#include "AutoDownloads.h"
#include "AutoTab.h"
#include "CommandsCard.h"
#include "ConsolePage.h"
#include "DockerPage.h"
#include "DockerTabs.h"
#include "FilesChrome.h"
#include "GoWindow.h"
#include "GuidePage.h"
#include "JellyfinAdmin.h"
#include "JellyfinPage.h"
#include "JellyfinPlaces.h"
#include "LibraryCheckPage.h"
#include "LibraryCheckParts.h"
#include "ListTable.h"
#include "MainWindow.h"
#include "MenuHelp.h"
#include "OverviewPage.h"
#include "Page.h"
#include "ServerPage.h"
#include "SettingsDialog.h"
#include "Shortcuts.h"
#include "RoomPage.h"
#include "SpacePage.h"
#include "StoragePage.h"
#include "StagingPage.h"
#include "SyncFolders.h"
#include "TailscalePage.h"
#include "TorrentsPage.h"
#include "TransferPage.h"
#include "VpnPage.h"
#include "YouTubePage.h"
#include "core/AutoRules.h"
#include "core/Docker.h"
#include "core/Folders.h"
#include "core/Format.h"
#include "core/Guide.h"
#include "core/JellyDetails.h"

#include <QAction>
#include <QCoreApplication>
#include <QActionGroup>
#include <QComboBox>
#include <QFileInfo>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QWidgetAction>

namespace {

using E = GoEntry;

constexpr const char* kPictures = "poster cover backdrop logo collection own picture title overview tags";      // what is looked for and means Pictures and Details
QString q(const char* s) { return QString::fromUtf8(s); }

// A tab's name without its count: "Containers 12".
QString tabName(const QTabBar* bar, int i)
{
    static const QRegularExpression count(QStringLiteral(" [\\d.,]+$"));
    return bar->tabText(i).remove(count).remove(QLatin1Char('&'));
}

QString plain(QString text)
{
    text.replace(QStringLiteral("&&"), QStringLiteral("\x01"));
    text.remove(QLatin1Char('&'));
    return text.replace(QLatin1Char('\x01'), QLatin1Char('&'));
}

// "● 67 Need Attention" as it stands behind a name: "67 need attention". Names written in their own way stay ("VPN", "IMDb").
QString quietly(const QString& status)
{
    QStringList words = QString(status).remove(QStringLiteral("● ")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int i = 1; i < words.size(); ++i) {
        QString& w = words[i];
        if (w.size() < 2 || w == QLatin1String("Jellyfin") || w == QLatin1String("Tailscale") || w == QLatin1String("Docker") || w.mid(1) != w.mid(1).toLower()) continue;
        w[0] = w.at(0).toLower();
    }
    return words.join(QLatin1Char(' '));
}

// What a page is looked for by, too: what it does, in everyday words.
QString wordsFor(const QString& page)
{
    static const QHash<QString, QString> all{
        {q("youtube"), q("videos channels playlists")},
        {q("torrents"), q("downloads magnet bandwidth speed limits")},
        {q("staging"), q("rename sort match link source target folders")},
        {q("transfer"), q("upload copy rsync link source target folders")},
        {q("server"), q("file manager explorer upload trash folders")},
        {q("librarycheck"), q("library check duplicates missing episodes names posters subtitles convert")},
        {q("space"), q("what takes up space disk usage free space full size tree map storage cleanup clean up free up make room duplicates")},
        {q("scheduler"), q("cron crontab schedule scheduled timer timers job jobs nightly every night")},
        {q("backup"), q("set-up setup backup schedule scheduled restore settings compose")},
        {q("overview"), q("load processor memory temperature disk space free space bandwidth speed uptime reboot")},
        {q("console"), q("terminal shell ssh saved commands schedule scheduled restart reboot")},
        {q("network"), q("router ports address proxy bandwidth")},
        {q("tailscale"), q("away from home remote")},
        {q("docker"), q("containers images restart update")},
        {q("jellyfin"), q("films shows watch restart")},
    };
    return all.value(page);
}

QString baseName(const QString& path) { return path == QLatin1String("/") ? path : path.section(QLatin1Char('/'), -1, -1, QString::SectionSkipEmpty); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The window: its pages, every command of the menus, the settings

void GoWindow::goEntries(QList<GoEntry>& to) const
{
    for (Page* p : std::as_const(w.m_pages)) {
        QAction* a = w.m_goActions.value(p->key());
        if (!a) continue;                                            // (the page of a film)
        const QString tone = p->statusTone();
        const bool tells = tone == QLatin1String("warn") || tone == QLatin1String("busy") || tone == QLatin1String("err");
        to << E{.group = E::Pages, .id = q("page/") + p->key(), .title = p->title(), .detail = tells ? quietly(p->statusText()) : QString(), .also = p->key() + QLatin1Char(' ') + wordsFor(p->key()), .icon = p->key(), .likely = 20, .chief = true, .run = [a] { a->trigger(); }};
    }
    // The commands of the page shown come first, then the window's, then those of the other pages.
    auto* shown = qobject_cast<Page*>(w.m_stack->currentWidget());
    const auto ofPage = [&](Page* p) {
        if (QMenu* m = p->toolsMenu()) commands(m, p->title(), p->key(), p == shown ? 40 : 0, to);
    };
    if (shown) ofPage(shown);
    for (QAction* top : w.menuBar()->actions()) {
        const QString name = plain(top->text());
        if (top->menu() && name != QLatin1String("Go") && name != QLatin1String("Tools") && name != QLatin1String("Settings")) commands(top->menu(), name, {}, 10, to);
    }
    for (Page* p : std::as_const(w.m_pages))
        if (p != shown) ofPage(p);
    settings(to);
}

// A menu as it would open now: its page greys out what can't be used and says why, and lets go of it again.
void GoWindow::commands(QMenu* menu, const QString& where, const QString& page, int likely, QList<GoEntry>& to) const
{
    emit menu->aboutToShow();
    commandsIn(menu, {where}, page, likely, {}, to);
    emit menu->aboutToHide();
}

void GoWindow::commandsIn(QMenu* menu, const QStringList& where, const QString& page, int likely, const QString& whyNot, QList<GoEntry>& to) const
{
    for (QAction* a : menu->actions()) {
        if (a->isSeparator() || !a->isVisible() || qobject_cast<QWidgetAction*>(a) || a->property("goItself").toBool()) continue;
        const QString no = !whyNot.isEmpty() ? whyNot : a->isEnabled() ? QString() : a->toolTip().isEmpty() || a->toolTip() == plain(a->text()).remove(QStringLiteral("…")) ? q("It can't be used right now.") : a->toolTip();
        if (QMenu* sub = a->menu()) {
            // One that holds a slider only: it opens by itself.
            const auto in = sub->actions();
            if (!in.isEmpty() && std::all_of(in.cbegin(), in.cend(), [](const QAction* x) { return qobject_cast<const QWidgetAction*>(x) != nullptr; })) {
                const QString title = plain(sub->title());
                to << E{.group = E::Commands, .id = q("do/") + (where + QStringList{title}).join(QLatin1Char('/')), .title = title + q("…"), .detail = where.join(q(", ")), .icon = q("sliders"), .whyNot = no, .likely = likely,
                        .run = [sub = QPointer<QMenu>(sub), win = &w] {
                            if (sub) sub->popup(win->mapToGlobal(QPoint((win->width() - sub->sizeHint().width()) / 2, win->height() / 4)));
                        }};
                continue;
            }
            commandsIn(sub, where + QStringList{plain(sub->title())}, page, likely, no, to);
            continue;
        }
        const QString name = plain(a->text());
        if (name.isEmpty()) continue;
        const Command* c = w.m_shortcuts->forAction(a);
        const bool oneOf = a->isCheckable() && a->actionGroup() && a->actionGroup()->isExclusive();
        E e{.group = E::Commands, .id = q("do/") + (where + QStringList{name}).join(QLatin1Char('/'))};
        // One of several is told with what it is one of: "Data: GB", "Dark Themes: Nord".
        e.title = oneOf && where.size() > 1 ? where.last() + q(": ") + name : name;
        e.detail = (oneOf && where.size() > 1 ? where.mid(0, where.size() - 1) : where).join(q(", "));
        if (oneOf) e.detail += a->isChecked() ? q(", in use") : QString();
        else if (a->isCheckable()) e.detail += a->isChecked() ? q(", on now") : q(", off now");
        e.also = where.mid(1).join(QLatin1Char(' '));
        e.icon = menus::iconNameOf(a);
        if (e.icon.isEmpty()) e.icon = oneOf || a->isCheckable() ? q("sliders") : q("right");
        const QKeySequence keys = c ? c->keys : a->shortcut();
        e.keys = keys.toString(QKeySequence::NativeText);
        e.whyNot = no;
        // "Choose a file in the list first.": in which one, when another page is shown.
        if (!page.isEmpty() && w.currentPage() != page) e.whyNot.replace(q(" in the list first."), q(" in ") + where.first() + q(" first."));
        e.likely = oneOf && page.isEmpty() ? -1 : likely;            // (the themes are many)
        e.chief = name.startsWith(q("Check for Updates"));
        e.run = [a = QPointer<QAction>(a), page, win = &w] {
            if (!a) return;
            if (!page.isEmpty() && win->currentPage() != page) win->showPage(page);
            a->trigger();                                            // as from the menu: it asks what it always asks
        };
        to << e;
    }
}

void GoWindow::settings(QList<GoEntry>& to) const
{
    YouTubePage* has = w.m_youtube;                                  // (it opens the Settings window)
    // (Jellyfin has Settings of its own. Whoever types the word means these.)
    to << E{.group = E::Pages, .id = q("settings"), .title = q("Settings"), .detail = QCoreApplication::applicationName(), .also = q("options preferences"), .icon = q("sliders"), .likely = 25, .chief = true, .run = [has] { has->openSettings(0, {}); }};
    const QList<SettingsDialog::Option> all = SettingsDialog::options(w.m_s);
    for (const SettingsDialog::Option& o : all) {
        E e{.group = E::Settings, .icon = q("sliders")};
        if (o.name.isEmpty()) {
            e.id = QStringLiteral("settings/%1").arg(o.page);
            e.title = o.pageName;
            e.detail = q("Settings");
            e.also = q("settings options preferences");
            e.likely = 5;
        } else {
            e.id = QStringLiteral("setting/%1/%2").arg(o.page).arg(o.name);
            e.title = o.value.isEmpty() ? o.name : o.name + q(": ") + o.value;
            e.detail = o.pageName;
        }
        e.run = [has, page = o.page, name = o.name] { has->openSettings(page, name); };
        to << e;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The pages

void ServerPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<ServerPage*>(this);
    for (const core::SshProfile& p : std::as_const(m_s.servers)) {
        const bool here = p.name == m_s.currentServer;
        const auto open = [self, name = p.name] { self->goTo(name); };
        to << E{.group = E::Servers, .id = q("server/") + p.name, .title = p.name, .detail = here && isConnected() ? q("Connected") : p.host, .also = q("server connect ") + p.host, .icon = q("server"), .likely = here ? 10 : 0, .run = open, .inFiles = open};
        // The folders opened lately and the pinned ones.
        QStringList folders = p.recent;
        for (const QString& f : p.pinned)
            if (!folders.contains(f)) folders << f;
        for (const QString& f : std::as_const(folders)) {
            const QString above = baseName(core::parentRemote(f));
            QString detail = p.name;
            if (!above.isEmpty() && above != QLatin1String("/")) detail += q(", ") + above;
            to << E{.group = E::Folders, .id = q("folder/") + p.name + f, .title = baseName(f).isEmpty() ? f : baseName(f), .detail = detail, .also = f, .icon = q("folder"), .likely = here ? 10 : 0,
                    .run = [self, name = p.name, f] { self->goTo(name, f); }, .inFiles = [self, name = p.name, f] { self->goTo(name, f); }};
        }
    }
}

void YouTubePage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<YouTubePage*>(this);
    for (const auto& c : m_channels) {
        const int fresh = c->toDownload();
        // (only the kinds it includes, as its line in Channels counts them)
        const auto all = std::count_if(c->videos.cbegin(), c->videos.cend(), [&c](const core::Video& v) { return c->options.includes(v.kind); });
        QString detail = core::fmt::countOf(all, q("video"), q("videos"));
        if (fresh > 0) detail += QStringLiteral(", %1 new").arg(core::fmt::count(fresh));
        to << E{.group = E::Channels, .id = q("channel/") + c->id, .title = c->name, .detail = detail, .also = c->handle, .icon = q("youtube"), .run = [self, id = c->id] {
                    for (int i = 0; i < int(self->m_channels.size()); ++i)
                        if (self->m_channels[size_t(i)]->id == id) return self->selectChannel(i);
                }};
        for (const core::Video& v : c->videos)
            if (c->options.includes(v.kind))
                to << E{.group = E::Videos, .id = q("video/") + v.id, .title = v.title, .detail = c->name, .icon = q("video"), .run = [self, channel = c->id, id = v.id] { self->goToVideo(channel, id); }};
    }
}

void StagingPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<StagingPage*>(this);
    to << E{.group = E::Pages, .id = q("tab/staging/way"), .title = q("On the Way to Jellyfin"), .detail = title(), .also = title(), .icon = q("jellyfin"), .run = [self] { self->showTab(WayTab); }};
    for (int i = 0; i < m_model->rowCount(); ++i) {
        const StagingRow& r = *m_model->at(i);
        const QString file = QFileInfo(r.file.path).fileName();
        QString title = file;
        if (r.match.isValid()) {
            title = r.match.year > 0 ? QStringLiteral("%1 (%2)").arg(r.match.title).arg(r.match.year) : r.match.title;
            const core::Release n = r.match.numbered(r.file.release);
            if (r.match.kind == core::Release::Episode && n.episode >= 0) title += QStringLiteral(", Season %1, Episode %2").arg(std::max(0, n.season)).arg(n.episode);
        }
        const QString path = r.file.path;
        QString state = m_model->index(i, StagingModel::State).data().toString();
        if (state.size() > 2 && !state.at(0).isLetterOrNumber() && state.at(1) == QLatin1Char(' ')) state.remove(0, 2);   // "! Needs a Match"
        to << E{.group = E::Staging, .id = q("staged/") + path, .title = title, .detail = quietly(state), .also = file, .icon = q("video"), .run = [self, path] { self->goToRow(path); }};
    }
}

void TorrentsPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<TorrentsPage*>(this);
    to << E{.group = E::Pages, .id = q("tab/torrents/automatic"), .title = q("Automatic Downloads"), .detail = title(), .also = title() + q(" rss feeds rules"), .icon = q("refresh"), .run = [self] { self->showTab(AutomaticTab); }};
    for (const core::autodl::Rule& r : m_auto->book().rules)
        to << E{.group = E::Pages, .id = q("rule/") + r.id, .title = r.name, .detail = q("Automatic Downloads"), .also = r.lookFor, .icon = q("refresh"), .run = [self, id = r.id] {
                    self->showTab(AutomaticTab);
                    self->m_autoTab->showRule(id);
                }};
    for (int i = 0; i < m_model->rowCount(); ++i) {
        const core::QbtTorrent& t = *m_model->at(i);
        to << E{.group = E::Torrents, .id = q("torrent/") + t.hash, .title = t.name, .detail = t.isDone() ? t.stateText() : t.stateText() + q(", ") + core::fmt::percent(t.progress * 100), .icon = q("torrents"), .run = [self, hash = t.hash] {
                    // One that the search or the Show box leaves out is shown all the same.
                    self->showTab(ListTab);
                    self->selectTorrent(hash);
                    if (self->selectedHashes() != QStringList{hash}) {
                        self->m_search->clear();
                        self->m_filterCombo->setCurrentIndex(0);
                        self->selectTorrent(hash);
                    }
                    self->m_table->setFocus();
                }};
    }
}

void DockerPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<DockerPage*>(this);
    static const char* icons[] = {"docker", "tasks", "disc", "drive", "network"};
    for (int i = 0; i < TabCount; ++i)
        to << E{.group = E::Pages, .id = QStringLiteral("tab/docker/%1").arg(i), .title = tabName(m_bar, i), .detail = title(), .also = title(), .icon = q(icons[i]), .run = [self, i] { self->showTab(i); }};
    for (const core::docker::Container& c : m_docker->host().containers)
        to << E{.group = E::Containers, .id = q("container/") + c.name, .title = c.name, .detail = core::docker::stateText(c), .also = c.image.section(QLatin1Char('/'), -1).section(QLatin1Char(':'), 0, 0) + q(" restart stop start"), .icon = q("docker"), .run = [self, id = c.id] {
                    self->showTab(Containers);
                    self->tab(Containers)->choose(id);
                    self->tab(Containers)->list()->setFocus();
                }};
}

QString JellyfinPage::goMissing() const
{
    return m_c->state() == JellyfinClient::Ready || !m_goFilms.isEmpty() ? QString() : q("Films and shows are found once Packrat is signed in on the Jellyfin page.");
}

void JellyfinPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<JellyfinPage*>(this);
    if (m_c->state() == JellyfinClient::Ready) {
        const auto place = [&](const QString& id, const QString& name, const QString& icon) {
            to << E{.group = E::Pages, .id = q("jellyfin/") + id, .title = name, .detail = title(), .also = title(), .icon = icon, .run = [self, id] { self->go(id); }};
        };
        for (const core::jelly::Item& v : m_c->views())
            if (v.collection != QLatin1String("livetv")) place(q("library/") + v.id, v.name, v.collection == QLatin1String("music") ? q("music") : v.collection == QLatin1String("tvshows") ? q("tv") : q("video"));
        place(q("favorites"), q("Favorites"), q("star"));
        if (m_c->isAdmin())
            for (const jellyadmin::Entry& e : jellyadmin::entries()) place(e.id, e.name, e.icon);
        // Of the title that is open there. (Without one the guide says how: GuidePage.)
        if (const core::jelly::Item i = openTitle(); core::jelly::details::offered(i.type))
            to << E{.group = E::Pages, .id = q("jellyfin/pictures"), .title = q("Pictures and Details"), .detail = i.name, .also = q(kPictures), .icon = q("picture"), .whyNot = m_do->whyNotEdit(), .likely = 30, .run = [self, i] { self->openDetails(i); }};
    }
    for (const GoFilm& f : m_goFilms) {
        E e{.group = E::Films, .id = q("film/") + f.id, .title = f.title, .detail = title(), .icon = f.show ? q("tv") : q("video")};
        e.run = [self, id = f.id] {
            for (const GoFilm& one : std::as_const(self->m_goFilms)) {
                if (one.id != id) continue;
                core::jelly::Item i;
                i.id = id;
                i.type = one.show ? q("Series") : q("Movie");
                i.name = one.name;
                i.year = one.year;
                i.folder = one.show;
                i.path = one.path;
                return self->open(i);
            }
        };
        if (!f.path.isEmpty()) e.inFiles = [self, path = f.path] { emit self->fileWanted(path); };
        to << e;
    }
}

// The names of the films and shows, once in a while and only while somebody looks for something: a moment after the box was opened.
void JellyfinPage::goOpened()
{
    QTimer::singleShot(350, this, [this] {
        if (!goChanged) return;
        m_c->wake();
        askGoFilms(0);
    });
}

void JellyfinPage::askGoFilms(int from)
{
    static constexpr int kEach = 2000, kMost = 20000;
    if (m_c->state() != JellyfinClient::Ready || (from == 0 && m_goAsked.isValid() && m_goAsked.elapsed() < 5 * 60 * 1000)) return;
    if (from == 0) {
        m_goAsked.start();
        m_goComing.clear();
    }
    m_c->get(q("/Items"), {{q("userId"), m_c->userId()}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Movie,Series")}, {q("fields"), q("Path")}, {q("enableImages"), q("false")}, {q("enableUserData"), q("false")},
                           {q("sortBy"), q("SortName")}, {q("startIndex"), QString::number(from)}, {q("limit"), QString::number(kEach)}},
             [this, from](const JellyfinClient::Answer& a) {
                 if (!a.ok()) {
                     m_goAsked.invalidate();                         // the next time the box opens
                     return;
                 }
                 const core::jelly::Items got = core::jelly::parseItems(a.json());
                 for (const core::jelly::Item& i : got.items)
                     m_goComing << GoFilm{i.id, i.name, i.year > 0 ? QStringLiteral("%1 (%2)").arg(i.name).arg(i.year) : i.name, i.path, i.year, i.type == QLatin1String("Series")};
                 if (!got.items.isEmpty() && from + int(got.items.size()) < std::min(got.total, kMost)) return askGoFilms(from + int(got.items.size()));
                 m_goFilms = std::exchange(m_goComing, {});
                 if (goChanged) goChanged();
             });
}

void TailscalePage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<TailscalePage*>(this);
    static const char* icons[] = {"device", "plug", "network", "person", "shield", "activity", "settings"};
    for (int i = 0; i < TabCount; ++i)
        to << E{.group = E::Pages, .id = QStringLiteral("tab/tailscale/%1").arg(i), .title = i == Options ? q("Tailscale Settings") : tabName(m_bar, i), .detail = title(), .also = title(), .icon = q(icons[i]), .run = [self, i] { self->showTab(i); }};
}

void TransferPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<TransferPage*>(this);
    for (const int i : {int(SendFiles), int(SyncTab)})
        to << E{.group = E::Pages, .id = QStringLiteral("tab/transfer/%1").arg(i), .title = tabName(m_tabs, i), .detail = title(), .also = title(), .icon = i == SyncTab ? q("refresh") : q("upload"), .run = [self, i] { self->showTab(i); }};
}

void SpacePage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<SpacePage*>(this);
    for (const int i : {0, 1})
        to << E{.group = E::Pages, .id = QStringLiteral("tab/space/%1").arg(i), .title = tabName(m_bar, i), .detail = title(), .also = title(), .icon = i ? q("list") : q("columns"), .run = [self, i] { self->showTab(i); }};
}

void StoragePage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<StoragePage*>(this);
    m_space->goEntries(to);
    to << E{.group = E::Pages, .id = q("tab/space/2"), .title = m_room->title(), .detail = title(), .also = title() + q(" clean up free up make room full drive disk space storage recovery empty trash"), .icon = m_room->key(), .run = [self] { self->showTab(Cleanup); }};
    const qsizetype first = to.size();
    m_room->goEntries(to);
    for (qsizetype i = first; i < to.size(); ++i)
        to[i].run = [self, then = to.at(i).run] {
            self->showTab(Cleanup);
            then();
        };
}

void RoomPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<RoomPage*>(this);
    for (const core::room::Kind k : core::room::kinds())
        to << E{.group = E::Pages, .id = q("tab/room/") + core::room::key(k), .title = core::room::title(k), .detail = title(), .also = title() + q(" duplicates half downloads samples"), .icon = q("room"), .run = [self, k] { self->openKind(k); }};
}

void OverviewPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<OverviewPage*>(this);
    to << E{.group = E::Pages, .id = q("tab/overview/dashboard"), .title = q("Dashboard"), .detail = title(), .also = title(), .icon = q("overview"), .run = [self] { self->showTab(DashboardTab); }};
    to << E{.group = E::Pages, .id = q("tab/overview/health"), .title = q("Health and Alerts"), .detail = title(), .also = title() + q(" smart drives rules quiet hours"), .icon = q("alert"), .run = [self] { self->showTab(HealthTab); }};
}

void VpnPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<VpnPage*>(this);
    for (int i = 0; i < m_which->count(); ++i) {
        const QString id = m_which->itemData(i).toString();
        if (!id.isEmpty()) to << E{.group = E::Pages, .id = q("tab/vpn/") + id, .title = m_which->itemText(i), .detail = title(), .also = title(), .icon = q("vpn"), .run = [self, id] { self->choose(id); }};
    }
}

void ConsolePage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<ConsolePage*>(this);
    for (int i = 0; i < m_bar->count(); ++i) {
        const QString name = plain(m_bar->bar()->tabText(i));
        QWidget* terminal = m_tabs->widget(i);
        to << E{.group = E::Pages, .id = QStringLiteral("tab/console/%1/%2").arg(i).arg(name), .title = name, .detail = title(), .also = q("console session"), .icon = q("console"), .run = [self, terminal = QPointer<QWidget>(terminal)] {
                    if (const int at = terminal ? self->m_tabs->indexOf(terminal) : -1; at >= 0) self->m_bar->setCurrent(at);
                    self->takeKeyboard();
                }};
    }
    // The saved commands: shown and chosen there, where Run is.
    for (const core::commands::Command& c : std::as_const(m_s.savedCommands.commands))
        to << E{.group = E::Commands, .id = q("command/") + c.id, .title = c.name, .detail = q("Saved Commands"), .also = q("command schedule ") + c.folder, .icon = q("console"), .run = [self, id = c.id] { self->m_commands->choose(id); }};
}

void LibraryCheckPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<LibraryCheckPage*>(this);
    if (!m_checker->isChecked()) return;                             // the lists are empty until then
    QList<int> lists;
    for (const core::check::Kind k : core::check::kinds()) lists << int(k);
    lists << librarycheck::kIgnored;
    for (const int i : std::as_const(lists))
        to << E{.group = E::Pages, .id = q("tab/librarycheck/") + librarycheck::listKey(i), .title = librarycheck::listTitle(i), .detail = title(), .also = title(), .icon = q("librarycheck"), .run = [self, i] { self->openList(i); }};
    if (!m_checker->found(core::check::Kind::Twice).isEmpty())
        to << E{.group = E::Commands, .id = q("do/librarycheck/compare"), .title = q("Compare Duplicates…"), .detail = title(), .also = title() + q(" the same film or show twice"), .icon = q("duplicate"), .run = [self] { self->openCompare(); }};
}

void GuidePage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<GuidePage*>(this);
    for (const core::guide::Article& a : m_guide.articles)
        to << E{.group = E::Guide, .id = q("guide/") + a.id, .title = a.title, .detail = a.group, .also = q("guide help ") + a.name, .icon = q("guide"), .run = [self, id = a.id] { self->showArticle(id); }};
    for (const auto& [article, part, also] : {std::tuple(q("jellyfin"), q("Pictures and Details"), q(kPictures))})
        if (const core::guide::Article* a = m_guide.find(article)) to << E{.group = E::Guide, .id = q("guide/") + article + QLatin1Char('/') + part, .title = part, .detail = a->title, .also = also, .icon = q("guide"), .run = [self, article, part] { self->showArticle(article, part); }};
    for (const core::guide::Problem& p : m_guide.problems) {
        if (p.part.isEmpty()) continue;                              // (the article itself)
        const core::guide::Article* a = m_guide.find(p.article);
        to << E{.group = E::Guide, .id = q("guide/") + p.article + QLatin1Char('/') + p.part, .title = core::guide::plain(p.text), .detail = a ? a->title : QString(), .icon = q("question"), .run = [self, id = p.article, part = p.part] { self->showArticle(id, part); }};
    }
}
