#include "JellyfinAdmin.h"

#include "DashParts.h"
#include "Dashboard.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "JellyfinStats.h"
#include "PathField.h"
#include "MenuHelp.h"
#include "TailscaleDialogs.h"
#include "VpnParts.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace core::jelly;
using dash::Rows;
using jellyparts::add;
using jellyparts::button;
using jellyparts::Field;
using jellyparts::Form;
using jellyparts::List;
using jellyparts::may;
using jellyparts::text;
using Kind = DashGrid::Kind;
using P = JellyfinClient;
using RowKind = pagetable::RowDelegate::Kind;
using Row = Rows::Row;
using vpnparts::SwitchLine;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QDateTime now() { return QDateTime::currentDateTimeUtc(); }
QString day(const QDateTime& t) { return t.isValid() ? QLocale::system().toString(t.toLocalTime(), QLocale::ShortFormat) : QString(); }
QString path(const QString& part) { return QString::fromLatin1(QUrl::toPercentEncoding(part)); }
QLabel* heading(const QString& t)
{
    auto* l = new QLabel(t.toUpper());
    l->setObjectName(q("cardTitle"));
    return l;
}

QString seconds(double s)
{
    const int n = qRound(s);
    if (n >= 3600 && n % 3600 == 0) return core::fmt::countOf(n / 3600, q("Hour"), q("Hours"));
    return n >= 60 && n % 60 == 0 ? core::fmt::countOf(n / 60, q("Minute"), q("Minutes")) : core::fmt::countOf(n, q("Second"), q("Seconds"));
}
QString thousandths(double ms) { return ms / 1000 == qRound(ms / 1000) ? seconds(ms / 1000) : QStringLiteral("%1 Seconds").arg(QLocale().toString(ms / 1000, 'f', 1)); }
QString percent(double p) { return core::fmt::percent(p); }
QString days(double d)
{
    const int n = qRound(d);
    return n >= 365 && n % 365 == 0 ? core::fmt::countOf(n / 365, q("Year"), q("Years")) : core::fmt::countOf(n, q("Day"), q("Days"));
}
QString plain(double n) { return QString::number(qRound(n)); }

// A number as a drop-down with the values that are usual. One that was set elsewhere is added when it comes.
Field pick(const char* key, const char* title, std::initializer_list<int> values, QString (*say)(double), const char* note = "", const QList<QPair<QString, QString>>& more = {})
{
    Field f{.type = Field::Choice, .key = q(key), .title = q(title), .note = q(note)};
    for (const int v : values) f.choices << qMakePair(say(v), QString::number(v));
    f.choices += more;
    f.say = say;
    return f;
}

// A card's content in a scrolled area, for a card that is lower than it.
QVBoxLayout* inside(QVBoxLayout* into, int spacing = 10)
{
    auto* in = new QWidget;
    auto* v = new QVBoxLayout(in);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(spacing);
    into->addWidget(dash::scrolled(in), 1);
    return v;
}

// ---------------------------------------------------------------------------------------------------------------
// Dashboard

class DashboardPlace : public JellyPlace {
public:
    DashboardPlace(P& c, Settings& s, JellyActions& a)
        : JellyPlace(c, s, a, q("jellyfin_dashboard"), {{P::Sessions, 5}, {P::Info, 30}, {P::Libraries, 30}, {P::Tasks, 10}, {P::Activity, 20}, {P::Counts, 300}, {P::Storage, 300}, {P::Users, 60}})
    {
        m_board->grid()->setRowHeights(44, 72);
        m_board->add(Kind{.id = q("watching"), .name = q("Watching Now"), .usual = QRect(0, 0, 8, 2), .least = QSize(4, 2), .fill = [this](QVBoxLayout* l) {
            m_watching = new jellyparts::Watching(m_c);
            l->addWidget(dash::scrolled(m_watching), 1);
            connect(m_watching, &jellyparts::Watching::said, this, &JellyPlace::said);
            connect(m_watching, &jellyparts::Watching::opened, &m_do, &JellyActions::openWanted);
        }, .tip = q("What is being played, for whom, and whether Jellyfin has to convert it."), .low = 2});
        m_board->add(Kind{.id = q("server"), .name = q("Server"), .usual = QRect(8, 0, 4, 3), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
            m_server = new Rows(Rows::Facts);
            l->addWidget(dash::scrolled(m_server), 1);
            auto* row = new WrapRow(8);
            m_scan = button(row, q("Scan All Libraries"), [this] {
                m_c.change("POST", q("/Library/Refresh"), {}, {}, {P::Tasks}, told(q("Jellyfin is looking for new and changed files.")));
            }, "primary");
            m_restart = button(row, q("Restart…"), [this] {
                sure(q("Restart Jellyfin"), q("Jellyfin is away for about a minute. Whatever is being watched stops."), q("Restart"), [this](P::Done done) { m_c.restart(done); });
            });
            l->addLayout(row);
        }, .low = 4});
        m_board->add(Kind{.id = q("libraries"), .name = q("Libraries"), .usual = QRect(0, 2, 8, 2), .least = QSize(4, 2), .fill = [this](QVBoxLayout* l) {
            m_libraries = new Rows(Rows::Table);
            l->addWidget(dash::scrolled(m_libraries), 1);
            connect(m_libraries, &Rows::opened, this, [this](const QString& id) { emit placeWanted(q("library/") + id); });
        }, .tip = q("What is in each library, its folder, and when it was looked through last."), .link = q("Add Library…"), .linked = [this] { emit placeWanted(q("libraries/add")); }, .low = 3});
        m_board->add(Kind{.id = q("tasks"), .name = q("Running Tasks"), .usual = QRect(8, 3, 4, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
            QVBoxLayout* v = inside(l, 8);
            m_tasks = new Rows(Rows::Bars);
            m_tasks->setEmptyText(q("Nothing is running."));
            v->addWidget(m_tasks);
            connect(m_tasks, &Rows::opened, this, [this](const QString& id) { emit placeWanted(q("tasks/") + id); });
            m_next = text({}, "muted");
            v->addWidget(m_next);
            v->addStretch(1);
        }, .link = q("All Tasks"), .linked = [this] { emit placeWanted(q("tasks")); }, .low = 4});
        m_board->add(Kind{.id = q("activity"), .name = q("Activity"), .usual = QRect(0, 4, 8, 7), .least = QSize(4, 2), .fill = [this](QVBoxLayout* l) {
            m_activity = new Rows(Rows::Table);
            m_activity->setPlain(true);
            m_activity->setWhole(true);                           // the older ones are under All Activity
            l->addWidget(m_activity, 1);
            connect(m_activity, &Rows::opened, this, [this](const QString& id) {
                Item i;
                i.id = id;
                emit m_do.openWanted(i);
            });
        }, .link = q("All Activity"), .linked = [this] { emit placeWanted(q("activity")); }});
        m_board->add(Kind{.id = q("space"), .name = q("Space"), .usual = QRect(8, 5, 4, 3), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
            m_space = new Rows(Rows::Bars);
            l->addWidget(dash::scrolled(m_space), 1);
        }, .tip = q("The drives that Jellyfin's libraries and its own files are on.")});
        m_board->add(Kind{.id = q("counts"), .name = q("In All Libraries"), .usual = QRect(8, 8, 4, 3), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
            m_counts = new Rows(Rows::Facts);
            l->addWidget(dash::scrolled(m_counts), 1);
        }, .tip = q("How many movies, shows, episodes, albums and songs there are.")});
        m_board->add(Kind{.id = q("users"), .name = q("Users"), .usual = QRect(0, 0, 4, 4), .atStart = false, .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
            m_users = new Rows(Rows::Table);
            l->addWidget(dash::scrolled(m_users), 1);
            connect(m_users, &Rows::opened, this, [this](const QString& id) { emit placeWanted(q("users/") + id); });
        }, .tip = q("When each user was there last."), .link = q("Manage"), .linked = [this] { emit placeWanted(q("users")); }});
        start();
    }

    void refill() override
    {
        const auto empty = [this](Rows* r, P::Part p, const QString& none) { r->setEmptyText(m_c.has(p) ? none : m_c.problemOf(p).isEmpty() ? q("Asking Jellyfin…") : m_c.problemOf(p)); };
        const Task* scan = nullptr;
        for (const Task& t : m_c.tasks())
            if (t.key == QLatin1String("RefreshLibrary")) scan = &t;
        const bool scanning = scan && scan->running;
        if (m_watching) m_watching->refresh();
        if (m_server) {
            const Info& i = m_c.info();
            QList<Row> l{{.name = q("Version"), .text = i.version}};
            if (i.updateAvailable) l << Row{.name = q("Update"), .text = q("A newer version is out"), .tone = q("warn")};
            if (!i.system.isEmpty()) l << Row{.name = q("Runs On"), .text = i.system};
            l << Row{.name = q("Address"), .text = QUrl(m_c.address()).authority()};
            if (i.restartNeeded) l << Row{.name = q("Restart"), .text = q("Needed for the latest changes"), .tone = q("warn")};
            m_server->setRows(l);
            may(m_scan, scanning ? q("It is being done right now.") : QString(), q("Looks for new, changed and removed files in every library."));
        }
        if (m_libraries) {
            QList<Row> l;
            for (const Library& x : m_c.libraries()) {
                const QString count = m_c.countOf(x), folder = x.folders.isEmpty() ? QString() : x.folders.first() + (x.folders.size() > 1 ? QStringLiteral(" and %1 more").arg(x.folders.size() - 1) : QString());
                l << Row{.name = x.name, .text = count.isEmpty() ? folder : folder.isEmpty() ? count : QStringLiteral("%1 in %2").arg(count, folder),
                         .right = x.progress >= 0 ? percent(x.progress * 100) : scanning ? q("Being scanned") : scan && scan->to.isValid() ? QStringLiteral("Scanned %1").arg(agoIn(scan->to, now())) : QString(),
                         .share = x.progress, .key = x.id, .tip = x.folders.join(QLatin1Char('\n')), .icon = libraryIcon(x.kind)};
            }
            m_libraries->setRows(l);
            empty(m_libraries, P::Libraries, q("There is no library yet."));
        }
        if (m_tasks) {
            QList<Row> l;
            for (const Task& t : m_c.tasks())
                if (t.running) l << Row{.name = t.name, .right = t.stopping ? q("Stopping") : t.progress >= 0 ? percent(t.progress * 100) : QString(), .share = qMax(0.0, t.progress), .key = t.id};
            m_tasks->setRows(l);
            empty(m_tasks, P::Tasks, q("Nothing is running."));
            QString at;
            const QString next = nextTask(m_c.tasks(), &at);
            m_next->setText(next.isEmpty() ? QString() : QStringLiteral("Next: %1 at %2").arg(next, at));
            m_next->setVisible(!next.isEmpty());
        }
        if (m_activity) {
            QList<Row> l;
            for (const Event& e : m_c.activity().mid(0, 40)) l << Row{.name = e.text, .right = ago(e.at, now()), .tone = tone(e.level), .dot = true, .key = e.item, .tip = e.more.isEmpty() ? QString() : e.text + QLatin1Char('\n') + e.more};
            m_activity->setRows(l);
            empty(m_activity, P::Activity, q("Nothing has happened yet."));
        }
        if (m_space) {
            QList<Row> l;
            for (const Drive& d : m_c.storage())
                l << Row{.name = d.holds.join(q(", ")), .right = QStringLiteral("%1 free of %2").arg(core::fmt::size(d.free), core::fmt::size(d.used + d.free)), .tone = d.share() > 0.93 ? q("err") : d.share() > 0.85 ? q("warn") : QString(), .share = d.share(), .tip = d.folders.join(QLatin1Char('\n'))};
            m_space->setRows(l);
            empty(m_space, P::Storage, q("Jellyfin doesn't tell."));
        }
        if (m_counts) {
            const Counts& k = m_c.counts();
            QList<Row> l;
            const auto line = [&l](const char* name, int n) {
                if (n > 0) l << Row{.name = q(name), .text = core::fmt::count(n)};
            };
            line("Movies", k.movies);
            line("Shows", k.shows);
            line("Episodes", k.episodes);
            line("Albums", k.albums);
            line("Songs", k.songs);
            line("Music Videos", k.musicVideos);
            line("Books", k.books);
            line("Collections", k.collections);
            m_counts->setRows(l);
            empty(m_counts, P::Counts, q("Nothing is in the libraries yet."));
        }
        if (m_users) {
            QList<User> all = m_c.users();
            std::stable_sort(all.begin(), all.end(), [](const User& a, const User& b) { return a.seen > b.seen; });
            QList<Row> l;
            for (const User& u : std::as_const(all)) l << Row{.name = u.name, .text = roleText(u) + (u.off ? q(", turned off") : QString()), .right = ago(u.seen, now()), .tone = u.off ? q("idle") : u.seen.isValid() && u.seen.secsTo(now()) < 300 ? q("ok") : q("muted"), .dot = true, .key = u.id};
            m_users->setRows(l);
            empty(m_users, P::Users, q("There is no user yet."));
        }
    }

private:
    jellyparts::Watching* m_watching = nullptr;
    Rows *m_server = nullptr, *m_libraries = nullptr, *m_tasks = nullptr, *m_activity = nullptr, *m_space = nullptr, *m_counts = nullptr, *m_users = nullptr;
    QLabel* m_next = nullptr;
    QPushButton *m_scan = nullptr, *m_restart = nullptr;
};

// ---------------------------------------------------------------------------------------------------------------
// The devices that are signed in (on the places Users and Devices)

List::Shape deviceShape(const char* key, bool search)
{
    return {.key = q(key), .headers = {q("Device"), q("App"), q("User"), q("Last Seen"), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Text, RowKind::Text, RowKind::Button},
            .columns = {.widths = {260, 190, 130, 120, 110}, .sortColumn = 3, .sortOrder = Qt::DescendingOrder, .least = {0, 110, 70, 0, 0}, .goFirst = {1, 2}}, .search = search ? q("Search by Device, App, User") : QString()};
}

QList<QList<QStandardItem*>> deviceRows(const P& c)
{
    QList<QList<QStandardItem*>> rows;
    for (const Device& d : c.devices()) {
        const bool own = d.id == c.deviceId();
        QList<QStandardItem*> r = List::row(d.id, d.name, own ? QStringList{q("info|This App")} : QStringList(), {}, {}, d.app + QLatin1Char(' ') + d.user);
        const QDateTime seen = own ? now() : d.seen;              // (Jellyfin notes it now and then only)
        r << List::cell(QStringLiteral("%1 %2").arg(d.app, d.version).trimmed()) << List::cell(d.user) << List::cell(ago(seen, now()), seen.isValid() ? seen.toSecsSinceEpoch() : 0) << List::cell(own ? QString() : q("Sign Out"));
        r.at(3)->setToolTip(day(seen));
        rows << r;
    }
    return rows;
}

void signOutDevice(P& c, const QString& id, const std::function<AskDialog*(const QString&, const QString&, const QString&, std::function<void(P::Done)>)>& sure)
{
    for (const Device& d : c.devices()) {
        if (d.id != id || id == c.deviceId()) continue;
        sure(QStringLiteral("Sign Out %1").arg(d.name), QStringLiteral("%1 is signed out on this device (%2), and has to sign in there again to watch.").arg(d.user.isEmpty() ? q("Its user") : d.user, d.app), q("Sign Out"),
             [&c, id](P::Done done) { c.change("DELETE", q("/Devices"), {{q("id"), id}}, {}, {P::Devices, P::Sessions}, done); });
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Users

class UsersPlace : public JellyPlace {
public:
    UsersPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_users"), {{P::Users, 30}, {P::Libraries, 0}, {P::Devices, 30}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("users"), .name = q("Users"), .usual = QRect(0, 0, 7, 10), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_users"), .headers = {q("Name"), q("Role"), q("Libraries"), q("Last Seen"), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Text, RowKind::Text, RowKind::Menu},
                              .columns = {.widths = {150, 130, 170, 110, 44}, .fillMin = 170, .sortColumn = 0, .least = {0, 90, 90, 0, 44}, .goFirst = {3, 2, 1}}});
            m_list->menuFor = [this](const QString& id) { return menuFor(id); };
            m_list->rename = [this](const QString& id) { if (const User* u = user(id)) rename(*u); };
            m_list->remove = [this](const QString& id) { if (const User* u = user(id)) remove(*u); };
            connect(m_list, &List::chosenChanged, this, [this] { showUser(); });
            connect(m_list, &List::clicked, this, [this](const QString&, int column) { if (column < 4) reveal(q("user")); });
        }, .link = q("Add User…"), .linked = [this] { addUser(); }, .low = 5});
        m_board->add(Kind{.id = q("user"), .name = q("The Chosen User"), .usual = QRect(7, 0, 5, 10), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) { makeDetails(l); }, .low = 13});
        m_board->add(Kind{.id = q("devices"), .name = q("Signed In"), .usual = QRect(0, 10, 12, 4), .least = QSize(5, 3), .fill = [this](QVBoxLayout* l) {
            m_devices = list(l, deviceShape("jellyfin_signed_in", false));
            connect(m_devices, &List::clicked, this, [this](const QString& id, int column) {
                if (column == 4) signOutDevice(m_c, id, [this](const QString& a, const QString& b, const QString& y, std::function<void(P::Done)> w) { return sure(a, b, y, std::move(w)); });
            });
        }, .tip = q("The devices where somebody is signed in.")});
        start();
    }

    void refill() override
    {
        if (m_list) {
            QList<QList<QStandardItem*>> rows;
            for (const User& u : m_c.users()) {
                QStringList chips;
                if (isMe(u)) chips << q("info|You");
                if (u.off) chips << q("idle|Turned Off");
                if (!u.password) chips << q("warn|No Password");
                QList<QStandardItem*> r = List::row(u.id, u.name, chips);
                if (!u.password) r.first()->setToolTip(q("Anybody who knows this name can sign in with it. New Password sets one."));
                const QDateTime seen = isMe(u) ? now() : u.seen;
                r << List::cell(roleText(u)) << List::cell(librariesText(u, m_c.libraries())) << List::cell(ago(seen, now()), seen.isValid() ? seen.toSecsSinceEpoch() : 0) << List::dots();
                r.at(3)->setToolTip(day(seen));
                rows << r;
            }
            m_list->put(rows, m_c.problemOf(P::Users));
            for (const User& u : m_c.users()) {
                if (m_wanted.isEmpty() || plainId(u.id) != plainId(m_wanted)) continue;
                m_list->choose(u.id);
                m_wanted.clear();
            }
            if (m_list->chosen().isEmpty() && !m_c.users().isEmpty()) m_list->choose(m_c.users().first().id);
        }
        showUser();
        if (m_devices) m_devices->put(deviceRows(m_c), m_c.has(P::Devices) ? q("Nobody is signed in.") : m_c.problemOf(P::Devices));
    }
    void open(const QString& id) override
    {
        m_wanted = id;
        refill();
    }

private:
    struct Option {
        QString key;                                              // of the policy; "!": the other way round
        SwitchLine* line;
    };
    const User* user(const QString& id) const
    {
        for (const User& u : m_c.users())
            if (u.id == id) return &u;
        return nullptr;
    }
    const User* chosen() const { return m_list ? user(m_list->chosen()) : m_c.users().isEmpty() ? nullptr : &m_c.users().first(); }
    bool isMe(const User& u) const { return plainId(u.id) == plainId(m_c.userId()); }

    void makeDetails(QVBoxLayout* l)
    {
        QVBoxLayout* v = inside(l, 11);
        m_none = text(q("Choose a user in the list."), "muted");
        v->addWidget(m_none);
        m_all = new QWidget;
        v->addWidget(m_all);
        v->addStretch(1);
        auto* in = new QVBoxLayout(m_all);
        in->setContentsMargins(0, 0, 0, 0);
        in->setSpacing(10);
        const auto option = [&](const char* key, const char* title, const char* tip) {
            SwitchLine* line = jellyparts::switchLine(q(title));
            line->setObjectName(q(key));
            line->setToolTip(q(tip));
            in->addWidget(line);
            m_options << Option{q(key), line};
            connect(line, &SwitchLine::switched, this, [this, key = q(key), title = q(title)](bool on) {
                const User* u = chosen();
                if (!u) return;
                const bool turned = key.startsWith(QLatin1Char('!'));
                const auto set = [this, id = u->id, key = turned ? key.mid(1) : key, value = on != turned](P::Done done) {
                    policy(id, [key, value](QJsonObject& p) { p[key] = value; }, std::move(done));
                };
                if (key == QLatin1String("IsAdministrator") && (on || isMe(*u))) {
                    // The right to everything, and one's own, which only another administrator can give back.
                    AskDialog* d = on ? sure(QStringLiteral("Let %1 Manage the Server").arg(u->name), QStringLiteral("%1 can then change and delete everything here: the users, the libraries and the settings.").arg(u->name), q("Allow It"), set, false)
                                      : sure(q("Stop Managing the Server"), q("This is your own account. Without this right the admin half of this page goes away, and only another administrator can give it back."), q("Give It Up"), set);
                    connect(d, &QDialog::rejected, this, [this] { refill(); });
                    return;
                }
                set(told({}));
            });
        };
        option("IsAdministrator", "Can Manage the Server", "Everything in the admin half of this page.");
        option("!IsDisabled", "Can Sign In", "Off: the account stays, but nobody can use it.");
        option("EnableRemoteAccess", "Can Connect From Outside", "From the internet, not only from the home network.");
        option("EnableContentDownloading", "Can Download", "Save movies and episodes on a device, to watch them without the server.");
        option("EnableContentDeletion", "Can Delete Media", "In Jellyfin's apps and web page. The files on the server's drives are deleted with it.");
        option("EnableVideoPlaybackTranscoding", "Can Have Video Converted", "When a device can't play a video as it is. Off: such a video doesn't play there.");
        option("!IsHidden", "Shown on the Sign-In Page", "Off: the name has to be typed.");
        in->addSpacing(2);
        in->addWidget(heading(q("Libraries")));
        m_every = new QCheckBox(q("All, Also New Ones"));
        in->addWidget(m_every);
        connect(m_every, &QCheckBox::clicked, this, [this](bool on) {
            const User* u = chosen();
            if (!u) return;
            // Ticked off, the ones there are stay ticked: one of them is what should go.
            QJsonArray all;
            for (const Library& x : m_c.libraries()) all << x.id;
            policy(u->id, [on, all](QJsonObject& p) {
                p[q("EnableAllFolders")] = on;
                if (!on) p[q("EnabledFolders")] = all;
            }, told({}));
        });
        m_ticks = new QVBoxLayout;
        m_ticks->setSpacing(7);
        in->addLayout(m_ticks);
        in->addSpacing(2);
        in->addWidget(heading(q("Limits")));
        auto* form = new QFormLayout;
        form->setHorizontalSpacing(14);
        form->setVerticalSpacing(8);
        m_speed = new QComboBox;
        m_speed->setToolTip(q("Most that this user gets from outside. Above it, Jellyfin converts the video to a smaller one."));
        m_speed->addItem(q("The Server's Limit"), 0);
        for (const int mbit : {120, 80, 60, 40, 25, 20, 15, 10, 8, 6, 4, 3, 2, 1}) m_speed->addItem(QStringLiteral("%1 Mbit/s").arg(mbit), mbit * 1000000);
        m_age = new QComboBox;
        m_age->setToolTip(q("Titles rated higher aren't shown to this user."));
        m_age->addItem(q("All"), -1);
        m_atOnce = new QComboBox;
        m_atOnce->setToolTip(q("On how many devices this user can be signed in at the same time."));
        m_atOnce->addItem(q("No Limit"), 0);
        for (const int n : {1, 2, 3, 4, 5, 8, 10}) m_atOnce->addItem(core::fmt::countOf(n, q("Device"), q("Devices")), n);
        form->addRow(q("Speed Outside"), m_speed);
        form->addRow(q("Highest Age Rating"), m_age);
        form->addRow(q("Devices at Once"), m_atOnce);
        in->addLayout(form);
        const auto pick = [this](QComboBox* b, const QString& key) {
            connect(b, &QComboBox::activated, this, [this, b, key] {
                const User* u = chosen();
                const int v = b->currentData().toInt();
                if (u) policy(u->id, [key, v](QJsonObject& p) { p[key] = v < 0 ? QJsonValue() : QJsonValue(v); }, told({}));
            });
        };
        pick(m_speed, q("RemoteClientBitrateLimit"));
        pick(m_age, q("MaxParentalRating"));
        pick(m_atOnce, q("MaxActiveSessions"));
        auto* row = new WrapRow(8);
        button(row, q("New Password…"), [this] { if (const User* u = chosen()) password(*u); });
        button(row, q("Rename…"), [this] { if (const User* u = chosen()) rename(*u); });
        m_delete = button(row, q("Delete User…"), [this] { if (const User* u = chosen()) remove(*u); });
        in->addSpacing(2);
        in->addLayout(row);
        m_c.get(q("/Localization/ParentalRatings"), {}, [box = QPointer<QComboBox>(m_age), self = QPointer<UsersPlace>(this)](const P::Answer& a) {
            if (!box || !self) return;
            QHash<int, QStringList> names;                        // several countries' names for one age
            QList<int> ages;
            for (const QJsonValue& v : a.json().array()) {
                const QJsonObject o = v.toObject(), score = o.value(q("RatingScore")).toObject();
                const QJsonValue value = score.isEmpty() ? o.value(q("Value")) : score.value(q("score"));
                if (!value.isDouble()) continue;
                if (!ages.contains(value.toInt())) ages << value.toInt();
                if (names[value.toInt()].size() < 3) names[value.toInt()] << o.value(q("Name")).toString();
            }
            std::sort(ages.begin(), ages.end());
            for (const int age : std::as_const(ages)) box->addItem(names.value(age).join(q(", ")), age);
            self->showUser();
        });
    }

    void showUser()
    {
        if (!m_all) return;
        const User* u = chosen();
        m_none->setVisible(!u);
        m_all->setVisible(u);
        m_board->grid()->setTitle(q("user"), u ? u->name : q("The Chosen User"));
        if (!u) return;
        const QJsonObject p = u->all.value(q("Policy")).toObject();
        for (const Option& o : std::as_const(m_options)) {
            const bool turned = o.key.startsWith(QLatin1Char('!'));
            o.line->setWhyNot(o.key == QLatin1String("!IsDisabled") ? whyStaysOn(*u) : QString());
            o.line->setOn(p.value(turned ? o.key.mid(1) : o.key).toBool() != turned);
        }
        QStringList ids;
        for (const Library& x : m_c.libraries()) ids << x.id + x.name;
        if (ids != m_shown) {
            m_shown = ids;
            qDeleteAll(m_libraries);
            m_libraries.clear();
            for (const Library& x : m_c.libraries()) {
                auto* b = new QCheckBox(x.name);
                b->setProperty("id", x.id);
                m_ticks->addWidget(b);
                m_libraries << b;
                connect(b, &QCheckBox::clicked, this, [this, id = x.id](bool on) {
                    const User* w = chosen();
                    if (w) policy(w->id, [id, on](QJsonObject& o) {
                        QJsonArray l;
                        for (const QJsonValue& v : o.value(q("EnabledFolders")).toArray())
                            if (plainId(v.toString()) != plainId(id)) l << v;
                        if (on) l << id;
                        o[q("EnabledFolders")] = l;
                        o[q("EnableAllFolders")] = false;
                    }, told({}));
                });
            }
        }
        m_every->setChecked(u->everyLibrary);
        QStringList mine;
        for (const QString& id : u->libraries) mine << plainId(id);
        for (QCheckBox* b : std::as_const(m_libraries)) {
            b->setChecked(u->everyLibrary || mine.contains(plainId(b->property("id").toString())));
            may(b, u->everyLibrary ? q("All of them are chosen above.") : QString());
        }
        const auto set = [](QComboBox* b, int v, const QString& name) {
            int i = b->findData(v);
            if (i < 0 && b->count() > 1) {                        // one that was set elsewhere
                b->addItem(name, v);
                i = b->count() - 1;
            }
            b->setCurrentIndex(qMax(0, i));
        };
        const int speed = p.value(q("RemoteClientBitrateLimit")).toInt(), age = p.value(q("MaxParentalRating")).isDouble() ? p.value(q("MaxParentalRating")).toInt() : -1, most = p.value(q("MaxActiveSessions")).toInt();
        set(m_speed, speed, rate(speed));
        set(m_age, age, QString::number(age));
        set(m_atOnce, most, core::fmt::countOf(most, q("Device"), q("Devices")));
        may(m_delete, isMe(*u) ? q("This is the account you are signed in with.") : QString());
    }

    QString whyStaysOn(const User& u) const { return isMe(u) ? q("Your own account stays on.") : u.admin ? q("Jellyfin doesn't turn off administrators. Take the right to manage the server away first.") : QString(); }

    // What a user may do: the newest rights are fetched, changed and sent back, one change after the other (two switches
    // clicked quickly would else undo each other).
    void policy(const QString& id, std::function<void(QJsonObject&)> edit, P::Done done)
    {
        m_edits << Edit{id, std::move(edit), std::move(done)};
        if (m_edits.size() == 1) nextEdit();
    }
    void nextEdit()
    {
        if (m_edits.isEmpty()) return;
        const auto end = [self = QPointer<UsersPlace>(this)](bool ok, const QString& why) {
            if (!self) return;
            const Edit e = self->m_edits.takeFirst();
            if (e.done) e.done(ok, why);
            if (!self) return;
            if (!ok) self->refill();                              // back to how it is
            if (self->m_edits.isEmpty()) self->m_c.load(P::Users);
            self->nextEdit();
        };
        m_c.get(q("/Users/") + m_edits.first().id, {}, [self = QPointer<UsersPlace>(this), end](const P::Answer& a) {
            if (!self) return;
            QJsonObject p = a.json().object().value(q("Policy")).toObject();
            if (!a.ok() || p.isEmpty()) return end(false, a.ok() ? q("Jellyfin's answer couldn't be read.") : a.error);
            self->m_edits.first().edit(p);
            self->m_c.change("POST", QStringLiteral("/Users/%1/Policy").arg(self->m_edits.first().id), {}, p, {}, end);
        });
    }

    QMenu* menuFor(const QString& id)
    {
        const User* u = user(id);
        if (!u) return nullptr;
        auto* m = new QMenu(this);
        m->addAction(q("New &Password…"), m, [this, u = *u] { password(u); });
        m->addAction(q("&Rename…"), m, [this, u = *u] { rename(u); });
        add(m, u->off ? q("&Turn On") : q("&Turn Off"), u->off ? QString() : whyStaysOn(*u), [this, u = *u] { policy(u.id, [off = u.off](QJsonObject& p) { p[q("IsDisabled")] = !off; }, told({})); }, q("Off: the account stays, but nobody can use it."));
        m->addSeparator();
        add(m, q("&Delete…"), isMe(*u) ? q("This is the account you are signed in with.") : QString(), [this, u = *u] { remove(u); });
        return m;
    }

    void addUser()
    {
        AskDialog* d = ask(q("Add a User"), q("Add"));
        auto* form = new QFormLayout;
        auto *name = new QLineEdit, *one = new QLineEdit, *two = new QLineEdit;
        one->setEchoMode(QLineEdit::Password);
        two->setEchoMode(QLineEdit::Password);
        form->addRow(q("Name"), name);
        form->addRow(q("Password"), one);
        form->addRow(q("Password Again"), two);
        d->body()->addLayout(form);
        auto* outside = new QCheckBox(q("Can Connect From Outside"));
        outside->setChecked(true);
        d->body()->addWidget(outside);
        auto* note = d->say(QString(), true);
        const auto check = [=, others = names()] {
            const QString n = name->text().trimmed(), bad = userNameProblem(n, others);
            const bool same = one->text() == two->text();
            // (the second password is said to be another one once it is as long as the first)
            const QString wrong = !n.isEmpty() && !bad.isEmpty() ? bad : !same && two->text().size() >= one->text().size() ? q("The two passwords aren't the same.") : QString();
            d->setReady(bad.isEmpty() && same, bad.isEmpty() ? q("The two passwords aren't the same.") : bad);
            d->hint(wrong);
            note->setText(one->text().isEmpty() ? q("Without a password, anybody who knows the name can sign in with it.") : q("The new user sees all libraries. The rights are beside the list."));
        };
        for (QLineEdit* e : {name, one, two}) connect(e, &QLineEdit::textChanged, d, check);
        check();
        d->setWork([this, name, one, outside](P::Done done) {
            m_c.send("POST", q("/Users/New"), {}, QJsonDocument(QJsonObject{{q("Name"), name->text().trimmed()}, {q("Password"), one->text()}}).toJson(QJsonDocument::Compact),
                     [self = QPointer<UsersPlace>(this), done, inHome = !outside->isChecked()](const P::Answer& a) {
                         done(a.ok(), a.error);
                         if (!self || !a.ok()) return;
                         const QString id = a.json().object().value(q("Id")).toString();
                         self->m_wanted = id;
                         if (inHome && !id.isEmpty()) self->policy(id, [](QJsonObject& p) { p[q("EnableRemoteAccess")] = false; }, self->told({}));
                         self->askAgain(P::Users);
                     });
        });
        d->open();
        name->setFocus();
    }

    void password(const User& u)
    {
        const bool me = isMe(u);
        AskDialog* d = ask(QStringLiteral("New Password for %1").arg(u.name), q("Change"));
        auto* form = new QFormLayout;
        auto *old = new QLineEdit, *one = new QLineEdit, *two = new QLineEdit;
        for (QLineEdit* e : {old, one, two}) e->setEchoMode(QLineEdit::Password);
        if (me) form->addRow(q("Password Now"), old);
        else old->setParent(d), old->hide();
        form->addRow(q("New Password"), one);
        form->addRow(q("New Password Again"), two);
        d->body()->addLayout(form);
        if (!me) d->say(QStringLiteral("%1 signs in with it from now on.").arg(u.name), true);
        const auto check = [=] {
            const bool same = one->text() == two->text();
            d->setReady(!one->text().isEmpty() && same, one->text().isEmpty() ? q("Type the new password first.") : q("The two passwords aren't the same."));
            d->hint(!same && two->text().size() >= one->text().size() ? q("The two passwords aren't the same.") : QString());
        };
        for (QLineEdit* e : {one, two}) connect(e, &QLineEdit::textChanged, d, check);
        check();
        d->setWork([this, old, one, id = u.id, name = u.name](P::Done done) {
            m_c.change("POST", q("/Users/Password"), {{q("userId"), id}}, QJsonObject{{q("CurrentPw"), old->text()}, {q("NewPw"), one->text()}}, {P::Users},
                       [self = QPointer<UsersPlace>(this), done, name](bool ok, const QString& why) {
                           done(ok, why);
                           if (self && ok) emit self->said(QStringLiteral("%1 has a new password.").arg(name), false);
                       });
        });
        d->open();
        (me ? old : one)->setFocus();
    }

    void rename(const User& u)
    {
        AskDialog* d = ask(QStringLiteral("Rename %1").arg(u.name), q("Rename"));
        auto* form = new QFormLayout;
        auto* name = new QLineEdit(u.name);
        form->addRow(q("Name"), name);
        d->body()->addLayout(form);
        d->say(q("It is also the name to sign in with."), true);
        QStringList others = names();
        others.removeAll(u.name);                                 // (its own, in other letters: "Kim" for "kim")
        const auto check = [=] {
            const QString n = name->text().trimmed(), bad = n == u.name ? q("Type another name first.") : userNameProblem(n, others);
            d->setReady(bad.isEmpty(), bad);
            d->hint(n.isEmpty() || n == u.name ? QString() : bad);
        };
        connect(name, &QLineEdit::textChanged, d, check);
        check();
        d->setWork([this, name, id = u.id](P::Done done) {
            m_c.get(q("/Users/") + id, {}, [self = QPointer<UsersPlace>(this), id, done, to = name->text().trimmed()](const P::Answer& a) {
                QJsonObject o = a.json().object();
                if (!self || !a.ok() || o.isEmpty()) return done(false, a.error);
                o[q("Name")] = to;
                self->m_c.change("POST", q("/Users"), {{q("userId"), id}}, o, {P::Users}, done);
            });
        });
        d->open();
        name->selectAll();
        name->setFocus();
    }

    void remove(const User& u)
    {
        if (isMe(u)) return;
        sure(QStringLiteral("Delete %1").arg(u.name), QStringLiteral("The account goes away, and with it what %1 has watched, their favorites and their playlists. The movies and shows stay.").arg(u.name), q("Delete User"),
             [this, u](P::Done done) {
                 m_c.change("DELETE", q("/Users/") + u.id, {}, {}, {P::Users, P::Devices}, [self = QPointer<UsersPlace>(this), done, name = u.name](bool ok, const QString& why) {
                     done(ok, why);
                     if (!self || !ok) return;
                     if (self->m_list) self->m_list->table()->setFocus();      // (not on Delete User any more: that is the next one's now)
                     emit self->said(QStringLiteral("%1 was deleted.").arg(name), false);
                 });
             });
    }
    QStringList names() const
    {
        QStringList l;
        for (const User& u : m_c.users()) l << u.name;
        return l;
    }

    struct Edit {
        QString id;
        std::function<void(QJsonObject&)> edit;
        P::Done done;
    };
    QList<Edit> m_edits;
    List *m_list = nullptr, *m_devices = nullptr;
    QWidget* m_all = nullptr;
    QLabel* m_none = nullptr;
    QList<Option> m_options;
    QCheckBox* m_every = nullptr;
    QVBoxLayout* m_ticks = nullptr;
    QList<QCheckBox*> m_libraries;
    QStringList m_shown;
    QComboBox *m_speed = nullptr, *m_age = nullptr, *m_atOnce = nullptr;
    QPushButton* m_delete = nullptr;
    QString m_wanted;
};

// ---------------------------------------------------------------------------------------------------------------
// Forms over the server's settings

QList<QPair<QString, QString>> codes(const QJsonArray& all, const char* name, const char* code)
{
    QList<QPair<QString, QString>> l;
    for (const QJsonValue& v : all) {
        const QString n = v.toObject().value(QLatin1String(name)).toString(), k = v.toObject().value(QLatin1String(code)).toString();
        if (!n.isEmpty() && !k.isEmpty()) l << qMakePair(n, k);
    }
    std::sort(l.begin(), l.end(), [](const auto& a, const auto& b) { return a.first.localeAwareCompare(b.first) < 0; });
    return l;
}

class FormsPlace : public JellyPlace {
public:
    using JellyPlace::JellyPlace;
    void refill() override
    {
        for (const auto& f : std::as_const(m_forms))
            if (m_c.has(f.first)) f.second->setValues(m_c.settingsOf(f.first));
    }
    bool isBusy() const override
    {
        for (const auto& f : m_forms)
            if (f.second->isChanged()) return true;
        return false;
    }

protected:
    Form* form(QVBoxLayout* into, P::Part part, const QList<Field>& fields, const QString& good = q("Saved."))
    {
        auto* f = new Form(fields);
        into->addWidget(f, 1);
        m_forms << qMakePair(part, f);
        connect(f, &Form::saveWanted, this, [this, f, part, good] {
            const QString words = f->good ? f->good(f->changedKeys()) : good;
            f->setBusy(true);
            m_c.changeSettings(part, [f = QPointer<Form>(f)](QJsonObject& o) { if (f) f->put(o); }, [self = QPointer<FormsPlace>(this), f = QPointer<Form>(f), good = words](bool ok, const QString& why) {
                if (!self || !f) return;
                if (ok) f->saved();
                f->setBusy(false);
                emit self->said(ok ? good : why, !ok);
                if (ok) self->m_c.load(P::Info);                  // is a restart needed now
            });
        });
        return f;
    }
    // Drop-downs whose choices come from the server.
    void languages(Form* f, const QString& language, const QString& country)
    {
        m_c.get(q("/Localization/Cultures"), {}, [f = QPointer<Form>(f), language](const P::Answer& a) { if (f) f->setChoices(language, codes(a.json().array(), "DisplayName", "TwoLetterISOLanguageName")); });
        m_c.get(q("/Localization/Countries"), {}, [f = QPointer<Form>(f), country](const P::Answer& a) { if (f) f->setChoices(country, codes(a.json().array(), "DisplayName", "TwoLetterISORegionName")); });
    }
    QList<QPair<P::Part, Form*>> m_forms;
};

// How much an encoder may take away: a lower number is better, and the file larger. The middle one is the usual one.
Field quality(const char* key, const char* title, const QList<int>& values)
{
    Field f{.type = Field::Choice, .key = q(key), .title = q(title)};
    const QStringList words{q("Best, Large"), q("Better"), q("Usual"), q("Lower"), q("Lowest, Small")};
    for (int i = 0; i < values.size(); ++i) f.choices << qMakePair(QStringLiteral("%1 (%2)").arg(words.at(i)).arg(values.at(i)), QString::number(values.at(i)));
    f.say = plain;
    return f;
}

class PlaybackPlace : public FormsPlace {
public:
    PlaybackPlace(P& c, Settings& s, JellyActions& a) : FormsPlace(c, s, a, q("jellyfin_playback"), {{P::Encoding, 0}, {P::Config, 0}})
    {
        m_board->grid()->setRowHeights(46, 60);
        // What only the graphics card does is greyed while the processor does the work.
        const auto noCard = [](const QJsonObject& o) { const QString by = o.value(q("HardwareAccelerationType")).toString(); return by.isEmpty() || by == QLatin1String("none") ? q("The processor does the work now. Choose a graphics card at Done By first.") : QString(); };
        const auto noVaapi = [](const QJsonObject& o) { return o.value(q("HardwareAccelerationType")).toString() == QLatin1String("vaapi") ? QString() : q("Only for Intel or AMD on Linux (VAAPI), at Done By."); };
        m_board->add(Kind{.id = q("convert"), .name = q("Converting Video"), .usual = QRect(0, 0, 7, 12), .least = QSize(4, 4), .fill = [this, noCard, noVaapi](QVBoxLayout* l) {
            form(l, P::Encoding, {
                {.type = Field::Choice, .key = q("HardwareAccelerationType"), .title = q("Done By"), .note = q("The graphics card is many times faster than the processor."),
                 .choices = {{q("The Processor"), q("none")}, {q("NVIDIA (NVENC)"), q("nvenc")}, {q("Intel (Quick Sync)"), q("qsv")}, {q("AMD (AMF)"), q("amf")}, {q("Intel or AMD on Linux (VAAPI)"), q("vaapi")}, {q("Apple (VideoToolbox)"), q("videotoolbox")}, {q("Rockchip (RKMPP)"), q("rkmpp")}, {q("Raspberry Pi (V4L2)"), q("v4l2m2m")}}},
                {.type = Field::Text, .key = q("VaapiDevice"), .title = q("Its Device"), .note = q("As the server names the graphics card."), .hint = q("/dev/dri/renderD128"), .off = noVaapi},
                {.type = Field::Ticks, .key = q("HardwareDecodingCodecs"), .title = q("Kinds of Video the Card Reads"), .note = q("One that it can't read makes playing fail."),
                 .choices = {{q("H.264"), q("h264")}, {q("HEVC"), q("hevc")}, {q("AV1"), q("av1")}, {q("VP9"), q("vp9")}, {q("VP8"), q("vp8")}, {q("VC-1"), q("vc1")}, {q("MPEG-2"), q("mpeg2video")}}, .off = noCard},
                {.type = Field::Switch, .key = q("EnableDecodingColorDepth10Hevc"), .title = q("The Card Reads 10-Bit HEVC"), .off = noCard},
                {.type = Field::Switch, .key = q("EnableHardwareEncoding"), .title = q("The Card Writes the New Video Too"), .off = noCard},
                {.type = Field::Switch, .key = q("AllowHevcEncoding"), .title = q("HEVC for Devices That Play It"), .note = q("Smaller than H.264 at the same quality.")},
                {.type = Field::Switch, .key = q("AllowAv1Encoding"), .title = q("AV1 for Devices That Play It"), .note = q("Only the newest cards write it.")},
                {.type = Field::Choice, .key = q("EncoderPreset"), .title = q("Speed or Quality"), .choices = {{q("Automatic"), q("auto")}, {q("Fastest"), q("ultrafast")}, {q("Very Fast"), q("veryfast")}, {q("Fast"), q("fast")}, {q("Medium"), q("medium")}, {q("Slow, Better"), q("slow")}, {q("Very Slow, Best"), q("veryslow")}}, .usual = q("auto")},
                quality("H264Crf", "H.264 Quality", {18, 20, 23, 26, 28}),
                quality("H265Crf", "HEVC Quality", {22, 25, 28, 31, 34}),
                {.type = Field::Choice, .key = q("EncodingThreadCount"), .title = q("Processor Threads"), .choices = {{q("Automatic"), q("-1")}, {q("1"), q("1")}, {q("2"), q("2")}, {q("4"), q("4")}, {q("6"), q("6")}, {q("8"), q("8")}, {q("12"), q("12")}, {q("16"), q("16")}, {q("All"), q("0")}}},
            }, q("Saved. What plays next is converted this way."));
        }});
        m_board->add(Kind{.id = q("picture"), .name = q("HDR and Old Video"), .usual = QRect(7, 0, 5, 5), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            form(l, P::Encoding, {
                {.type = Field::Switch, .key = q("EnableTonemapping"), .title = q("HDR Looks Right on Other Screens"), .note = q("Without this, its colors are pale after converting.")},
                {.type = Field::Choice, .key = q("TonemappingAlgorithm"), .title = q("How HDR Is Changed"), .choices = {{q("BT.2390"), q("bt2390")}, {q("Hable"), q("hable")}, {q("Reinhard"), q("reinhard")}, {q("Mobius"), q("mobius")}, {q("Linear"), q("linear")}, {q("Gamma"), q("gamma")}, {q("Clip"), q("clip")}, {q("None"), q("none")}}},
                {.type = Field::Choice, .key = q("DeinterlaceMethod"), .title = q("Old TV Recordings"), .note = q("How the stripes of old recordings are removed."), .choices = {{q("Yadif"), q("yadif")}, {q("Bwdif, Better"), q("bwdif")}}},
            });
        }});
        m_board->add(Kind{.id = q("work"), .name = q("While It Converts"), .usual = QRect(7, 5, 5, 7), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            form(l, P::Encoding, {
                {.type = Field::Switch, .key = q("EnableThrottling"), .title = q("Pause When Far Enough Ahead"), .note = q("Saves power, and space for the converted video.")},
                pick("ThrottleDelaySeconds", "Ahead By", {60, 120, 180, 300, 600, 1800}, seconds),
                {.type = Field::Switch, .key = q("EnableSegmentDeletion"), .title = q("Delete Converted Video Once It Was Watched"), .note = q("Only what Jellyfin made. Your files stay.")},
                pick("SegmentKeepSeconds", "Keep the Last", {60, 180, 300, 720, 1800, 3600}, seconds),
                {.type = Field::Text, .key = q("TranscodingTempPath"), .title = q("Folder for Converted Video"), .hint = q("Jellyfin's own")},
            });
        }});
        m_board->add(Kind{.id = q("resume"), .name = q("Continue Watching"), .usual = QRect(0, 12, 5, 8), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            form(l, P::Config, {
                pick("MinResumePct", "Begun After", {0, 1, 2, 5, 10, 15}, percent, "Below that it isn't kept in Continue Watching."),
                pick("MaxResumePct", "Watched After", {80, 85, 90, 95, 98}, percent, "From there on it counts as watched."),
                pick("MinResumeDurationSeconds", "Only Videos Longer Than", {60, 120, 300, 600, 1200}, seconds, "", {{q("Any Length"), q("0")}}),
                {.type = Field::Choice, .key = q("RemoteClientBitrateLimit"), .title = q("Speed Outside"), .note = q("Most that one device gets from outside your home."),
                 .choices = {{q("No Limit"), q("0")}, {q("80 Mbit/s"), q("80000000")}, {q("60 Mbit/s"), q("60000000")}, {q("40 Mbit/s"), q("40000000")}, {q("25 Mbit/s"), q("25000000")}, {q("20 Mbit/s"), q("20000000")}, {q("15 Mbit/s"), q("15000000")}, {q("10 Mbit/s"), q("10000000")}, {q("8 Mbit/s"), q("8000000")}, {q("4 Mbit/s"), q("4000000")}, {q("2 Mbit/s"), q("2000000")}}},
            });
        }});
        m_board->add(Kind{.id = q("trickplay"), .name = q("Pictures Over the Time Bar"), .usual = QRect(5, 12, 7, 8), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            form(l, P::Config, {
                {.type = Field::Switch, .key = q("TrickplayOptions.EnableHwAcceleration"), .title = q("The Graphics Card Reads the Video")},
                {.type = Field::Switch, .key = q("TrickplayOptions.EnableHwEncoding"), .title = q("The Graphics Card Makes the Pictures")},
                {.type = Field::Switch, .key = q("TrickplayOptions.EnableKeyFrameOnlyExtraction"), .title = q("Only Key Frames"), .note = q("Much faster, the times are less exact.")},
                {.type = Field::Choice, .key = q("TrickplayOptions.ScanBehavior"), .title = q("While Scanning"), .choices = {{q("The Scan Goes On Meanwhile"), q("NonBlocking")}, {q("The Scan Waits for Them"), q("Blocking")}}},
                {.type = Field::Choice, .key = q("TrickplayOptions.ProcessPriority"), .title = q("Importance"), .choices = {{q("Lowest"), q("Idle")}, {q("Low"), q("BelowNormal")}, {q("Normal"), q("Normal")}, {q("High"), q("AboveNormal")}}},
                pick("TrickplayOptions.Interval", "One Every", {2000, 5000, 10000, 15000, 30000, 60000}, thousandths),
                pick("TrickplayOptions.JpegQuality", "Quality", {70, 80, 90, 95, 100}, percent),
                {.type = Field::Choice, .key = q("TrickplayOptions.ProcessThreads"), .title = q("Processor Threads"), .choices = {{q("Automatic"), q("0")}, {q("1"), q("1")}, {q("2"), q("2")}, {q("4"), q("4")}, {q("8"), q("8")}}},
            });
        }, .tip = q("The small pictures that show where in a movie the pointer is. Each library has a switch for them.")});
        start();
    }
};

class NetworkPlace : public FormsPlace {
public:
    NetworkPlace(P& c, Settings& s, JellyActions& a) : FormsPlace(c, s, a, q("jellyfin_network"), {{P::Networking, 0}})
    {
        m_board->grid()->setRowHeights(46, 60);
        const QString later = q("Saved. This takes effect after a restart of Jellyfin.");
        // An address, or a name such as that of a container. Something with digits and dots that isn't one was mistyped.
        const auto place = [](const QString& x) { return core::jelly::isAddress(x, true) || (!x.contains(QLatin1Char(' ')) && !x.contains(QLatin1Char('/')) && std::any_of(x.cbegin(), x.cend(), [](QChar c) { return c.isLetter(); }) && !x.contains(QLatin1Char(':'))); };
        const auto range = [](const QString& x) { return core::jelly::isAddress(x, true); };
        const auto lines = [](const QJsonObject& o, const char* key, const std::function<bool(const QString&)>& good, const char* like) -> QPair<QString, QString> {
            for (const QJsonValue& v : o.value(QLatin1String(key)).toArray())
                if (const QString x = v.toString().trimmed(); !x.isEmpty() && !good(x)) return {QLatin1String(key), QStringLiteral("“%1” isn't an address. Type one such as %2.").arg(x, QLatin1String(like))};
            return {};
        };
        m_board->add(Kind{.id = q("server"), .name = q("Address and Ports"), .usual = QRect(0, 0, 6, 10), .least = QSize(4, 4), .fill = [this, later, place, lines](QVBoxLayout* l) {
            Form* f = form(l, P::Networking, {
                {.type = Field::Number, .key = q("InternalHttpPort"), .title = q("Port"), .least = 1, .most = 65535},
                {.type = Field::Text, .key = q("BaseUrl"), .title = q("Path"), .note = q("Only when Jellyfin is behind a proxy under a path."), .hint = q("/jellyfin")},
                {.type = Field::Lines, .key = q("LocalNetworkAddresses"), .title = q("Answers Only at These Addresses"), .note = q("One in each line. Empty: at all of the server's."), .hint = q("192.168.1.20")},
                {.type = Field::Switch, .key = q("EnableHttps"), .title = q("Use HTTPS"), .note = q("Not needed behind a proxy such as Nginx Proxy Manager, which does that.")},
                {.type = Field::Number, .key = q("InternalHttpsPort"), .title = q("HTTPS Port"), .least = 1, .most = 65535},
                {.type = Field::Switch, .key = q("RequireHttps"), .title = q("Only HTTPS From Outside")},
                {.type = Field::Text, .key = q("CertificatePath"), .title = q("Certificate"), .note = q("A .pfx file on the server."), .hint = q("/config/certificate.pfx")},
                {.type = Field::Secret, .key = q("CertificatePassword"), .title = q("Its Password")},
            }, later);
            f->check = [place, lines](const QJsonObject& o) -> QPair<QString, QString> {
                const QString base = o.value(q("BaseUrl")).toString();
                if (base.contains(QLatin1Char(' ')) || base.contains(QLatin1String("://"))) return {q("BaseUrl"), q("The path is only the part after the address, such as /jellyfin.")};
                if (const auto wrong = lines(o, "LocalNetworkAddresses", place, "192.168.1.20"); !wrong.second.isEmpty()) return wrong;
                if (o.value(q("EnableHttps")).toBool() && o.value(q("InternalHttpPort")).toInt() == o.value(q("InternalHttpsPort")).toInt()) return {q("InternalHttpsPort"), q("The two ports have to be different ones.")};
                if (o.value(q("RequireHttps")).toBool() && !o.value(q("EnableHttps")).toBool()) return {q("RequireHttps"), q("Only HTTPS From Outside works when Use HTTPS is on.")};
                if (o.value(q("EnableHttps")).toBool() && o.value(q("CertificatePath")).toString().isEmpty()) return {q("CertificatePath"), q("HTTPS needs a certificate.")};
                return {};
            };
        }});
        m_board->add(Kind{.id = q("outside"), .name = q("From Outside"), .usual = QRect(6, 0, 6, 13), .least = QSize(4, 4), .fill = [this, later, place, range, lines](QVBoxLayout* l) {
            Form* f = form(l, P::Networking, {
                {.type = Field::Switch, .key = q("EnableRemoteAccess"), .title = q("Can Be Reached From Outside"), .note = q("Off: only from your home network. Tailscale counts as outside unless it is in the list under Home Network.")},
                {.type = Field::Lines, .key = q("KnownProxies"), .title = q("Your Proxy's Address"), .note = q("So that Jellyfin sees who really connects. For Nginx Proxy Manager in Docker: its container's address or network."), .hint = q("172.18.0.0/16")},
                {.type = Field::Lines, .key = q("RemoteIPFilter"), .title = q("Addresses From Outside"), .note = q("One in each line. Only these may connect, or all but these."), .hint = q("203.0.113.0/24")},
                {.type = Field::Switch, .key = q("IsRemoteIPFilterBlacklist"), .title = q("All but These"), .note = q("On: the addresses above may not connect.")},
                {.type = Field::Number, .key = q("PublicHttpPort"), .title = q("Port on Your Router"), .least = 1, .most = 65535},
                {.type = Field::Number, .key = q("PublicHttpsPort"), .title = q("HTTPS Port on Your Router"), .least = 1, .most = 65535},
                {.type = Field::Lines, .key = q("PublishedServerUriBySubnet"), .title = q("Address It Tells Apps"), .note = q("Per network: its range, =, the address."), .hint = q("all=https://jellyfin.example.com")},
            }, later);
            f->check = [place, range, lines](const QJsonObject& o) -> QPair<QString, QString> {
                if (const auto wrong = lines(o, "KnownProxies", place, "172.18.0.0/16"); !wrong.second.isEmpty()) return wrong;
                if (const auto wrong = lines(o, "RemoteIPFilter", range, "203.0.113.0/24"); !wrong.second.isEmpty()) return wrong;
                for (const QJsonValue& v : o.value(q("PublishedServerUriBySubnet")).toArray())
                    if (const QString x = v.toString().trimmed(); !x.isEmpty() && x.indexOf(QLatin1Char('=')) < 1) return {q("PublishedServerUriBySubnet"), QStringLiteral("“%1” needs a =, such as all=https://jellyfin.example.com.").arg(x)};
                return {};
            };
        }});
        m_board->add(Kind{.id = q("home"), .name = q("Home Network"), .usual = QRect(0, 10, 6, 7), .least = QSize(4, 3), .fill = [this, later, range, lines](QVBoxLayout* l) {
            Form* f = form(l, P::Networking, {
                {.type = Field::Lines, .key = q("LocalNetworkSubnets"), .title = q("What Counts as Home"), .note = q("One in each line. Empty: all private addresses. With 100.64.0.0/10 Tailscale counts as home."), .hint = q("192.168.1.0/24")},
                {.type = Field::Switch, .key = q("AutoDiscovery"), .title = q("Apps Find It Automatically"), .note = q("On the home network, without typing its address.")},
                {.type = Field::Switch, .key = q("EnableIPv4"), .title = q("IPv4")},
                {.type = Field::Switch, .key = q("EnableIPv6"), .title = q("IPv6")},
                {.type = Field::Switch, .key = q("IgnoreVirtualInterfaces"), .title = q("Leave Out Virtual Networks"), .note = q("Docker's and virtual machines' own.")},
            }, later);
            f->check = [range, lines](const QJsonObject& o) -> QPair<QString, QString> {
                if (const auto wrong = lines(o, "LocalNetworkSubnets", range, "192.168.1.0/24"); !wrong.second.isEmpty()) return wrong;
                if (!o.value(q("EnableIPv4")).toBool() && !o.value(q("EnableIPv6")).toBool()) return {q("EnableIPv4"), q("Jellyfin needs IPv4 or IPv6.")};
                return {};
            };
        }});
        start();
    }
};

class SettingsPlace : public FormsPlace {
public:
    SettingsPlace(P& c, Settings& s, JellyActions& a) : FormsPlace(c, s, a, q("jellyfin_settings"), {{P::Config, 0}, {P::Branding, 0}})
    {
        m_board->grid()->setRowHeights(44, 60);
        m_board->add(Kind{.id = q("general"), .name = q("General"), .usual = QRect(0, 0, 6, 8), .least = QSize(4, 4), .fill = [this](QVBoxLayout* l) {
            Form* f = form(l, P::Config, {
                {.type = Field::Text, .key = q("ServerName"), .title = q("Name of the Server"), .hint = q("The computer's name")},
                {.type = Field::Choice, .key = q("UICulture"), .title = q("Language of Its Pages"), .choices = {{q("English"), q("en-US")}}},
                {.type = Field::Choice, .key = q("PreferredMetadataLanguage"), .title = q("Language of Titles and Descriptions"), .choices = {{q("English"), q("en")}}},
                {.type = Field::Choice, .key = q("MetadataCountryCode"), .title = q("Country"), .note = q("For age ratings and release dates."), .choices = {{q("United States"), q("US")}}},
                {.type = Field::Switch, .key = q("QuickConnectAvailable"), .title = q("Quick Connect"), .note = q("Signing in with six digits instead of a password.")},
                pick("LogFileRetentionDays", "Keep Logs For", {1, 3, 7, 14, 30, 90}, days),
                // (For ever is "nothing" to Jellyfin. Its 0 would delete all of the activity.)
                pick("ActivityLogRetentionDays", "Keep the Activity For", {7, 30, 90, 365}, days, "", {{q("No Limit"), QString()}}),
            });
            languages(f, q("PreferredMetadataLanguage"), q("MetadataCountryCode"));
            m_c.get(q("/Localization/Options"), {}, [f = QPointer<Form>(f)](const P::Answer& a) { if (f) f->setChoices(q("UICulture"), codes(a.json().array(), "Name", "Value")); });
        }});
        m_board->add(Kind{.id = q("shown"), .name = q("In the Libraries"), .usual = QRect(6, 0, 6, 8), .least = QSize(4, 4), .fill = [this](QVBoxLayout* l) {
            form(l, P::Config, {
                {.type = Field::Switch, .key = q("EnableGroupingMoviesIntoCollections"), .title = q("Movies of a Collection as One"), .note = q("In the library's list. Opening it shows its movies.")},
                {.type = Field::Switch, .key = q("EnableGroupingShowsIntoCollections"), .title = q("Shows of a Collection as One")},
                {.type = Field::Switch, .key = q("DisplaySpecialsWithinSeasons"), .title = q("Specials Among the Episodes"), .note = q("In the season they were shown in.")},
                {.type = Field::Switch, .key = q("EnableFolderView"), .title = q("Folder View"), .note = q("One more library, with the plain folders in it.")},
                pick("LibraryMonitorDelay", "Wait Before Reading New Files", {30, 60, 120, 300, 600}, seconds, "So that a file that is still being copied isn't read too soon."),
                {.type = Field::Choice, .key = q("LibraryScanFanoutConcurrency"), .title = q("Folders Scanned at Once"), .choices = {{q("Automatic"), q("0")}, {q("1"), q("1")}, {q("2"), q("2")}, {q("4"), q("4")}, {q("8"), q("8")}, {q("16"), q("16")}}},
                {.type = Field::Choice, .key = q("ParallelImageEncodingLimit"), .title = q("Pictures Made at Once"), .choices = {{q("Automatic"), q("0")}, {q("1"), q("1")}, {q("2"), q("2")}, {q("4"), q("4")}, {q("8"), q("8")}, {q("16"), q("16")}}},
            });
        }});
        m_board->add(Kind{.id = q("look"), .name = q("Sign-In Page and Look"), .usual = QRect(0, 8, 6, 7), .least = QSize(4, 4), .fill = [this](QVBoxLayout* l) {
            form(l, P::Branding, {
                {.type = Field::Words, .key = q("LoginDisclaimer"), .title = q("Text on the Sign-In Page"), .hint = q("Welcome!")},
                {.type = Field::Code, .key = q("CustomCss"), .title = q("Custom CSS"), .note = q("Changes how Jellyfin's web page looks."), .hint = q("@import url(\"…\");")},
                {.type = Field::Switch, .key = q("SplashscreenEnabled"), .title = q("Posters Behind the Sign-In Page")},
            });
        }});
        m_board->add(Kind{.id = q("folders"), .name = q("Folders and Upkeep"), .usual = QRect(6, 8, 6, 7), .least = QSize(4, 4), .fill = [this](QVBoxLayout* l) {
            Form* f = form(l, P::Config, {
                {.type = Field::Text, .key = q("CachePath"), .title = q("Folder for the Cache"), .hint = q("Jellyfin's own")},
                {.type = Field::Text, .key = q("MetadataPath"), .title = q("Folder for Pictures and Facts"), .hint = q("Jellyfin's own")},
                {.type = Field::Switch, .key = q("EnableSlowResponseWarning"), .title = q("Note Slow Answers in the Log")},
                {.type = Field::Switch, .key = q("EnableMetrics"), .title = q("Prometheus Metrics"), .note = q("At /metrics, for everybody who can reach the server.")},
                {.type = Field::Lines, .key = q("CorsHosts"), .title = q("Web Pages That May Use It"), .note = q("One in each line. * allows all."), .hint = q("*")},
            });
            // Only what needs a restart says so.
            f->good = [](const QStringList& keys) { return keys.contains(q("CachePath")) || keys.contains(q("MetadataPath")) ? q("Saved. The folder changes after a restart of Jellyfin.") : q("Saved."); };
        }});
        start();
    }
};

// ---------------------------------------------------------------------------------------------------------------
// Libraries

// Choosing a folder of the server.
class FolderDialog : public AskDialog {
public:
    FolderDialog(P& c, const QString& at, QWidget* parent) : AskDialog(q("Choose a Folder on the Server"), q("Choose"), parent), m_c(c)
    {
        setObjectName(q("serverFolder"));
        setBusyText(q("Asking Jellyfin…"));
        auto* row = new QHBoxLayout;
        m_path = new PathField(at);
        m_path->setPlaceholderText(q("/media/Movies"));
        auto* up = new ToolIcon(q("up"), q("Folder Above"));
        connect(up, &QAbstractButton::clicked, this, [this] {
            QString p = m_path->text().trimmed();
            while (p.size() > 1 && p.endsWith(QLatin1Char('/'))) p.chop(1);
            const qsizetype cut = qMax(p.lastIndexOf(QLatin1Char('/')), p.lastIndexOf(QLatin1Char('\\')));
            go(cut < 0 ? QString() : cut == 0 && p.size() > 1 ? q("/") : cut == 0 ? QString() : p.left(cut));
        });
        row->addWidget(m_path, 1);
        row->addWidget(up);
        body()->addLayout(row);
        m_list = new QListWidget;
        m_list->setMinimumHeight(260);
        body()->addWidget(m_list, 1);
        m_state = say({}, true);
        say(q("Folders as Jellyfin sees them: in Docker they are the container's, such as /media."), true);
        setMinimumWidth(520);
        connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* i) { m_path->setText(i->data(Qt::UserRole).toString()); });
        connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* i) { go(i->data(Qt::UserRole).toString()); });
        connect(m_path, &QLineEdit::textChanged, this, [this] { setReady(!m_path->text().trimmed().isEmpty(), q("Choose a folder first.")); });
        setReady(!at.isEmpty(), q("Choose a folder first."));
        m_path->setFocus();
        go(at);
    }
    QString path() const { return m_path->text().trimmed(); }
    // What is done with it, once the server has said that it is there.
    void whenChosen(std::function<void(P::Done)> then = {})
    {
        setWork([this, then](P::Done done) {
            m_c.checkFolder(path(), [self = QPointer<FolderDialog>(this), then, done](bool ok, const QString& why) {
                if (ok && then) return then(done);
                done(ok, why);
                if (ok || !self) return;
                self->m_path->setFocus();                         // it is typed again
                self->m_path->selectAll();
            });
        });
    }

private:
    void go(const QString& to)
    {
        m_path->setText(to);
        m_state->setText(q("Asking Jellyfin…"));
        const auto show = [self = QPointer<FolderDialog>(this), to](const P::Answer& a) {
            if (!self || self->m_path->text() != to) return;
            self->m_list->clear();
            QList<QPair<QString, QString>> l;
            for (const QJsonValue& v : a.json().array()) l << qMakePair(v.toObject().value(q("Name")).toString(), v.toObject().value(q("Path")).toString());
            std::sort(l.begin(), l.end(), [](const auto& x, const auto& y) { return x.first.compare(y.first, Qt::CaseInsensitive) < 0; });
            for (const auto& one : std::as_const(l)) {
                auto* it = new QListWidgetItem(icons::icon(q("folder"), self->palette().color(QPalette::WindowText), 16), one.first.isEmpty() ? one.second : one.first, self->m_list);
                it->setData(Qt::UserRole, one.second);
            }
            self->m_state->setText(!a.ok() ? a.error : l.isEmpty() ? q("No folders are in it.") : QString());
        };
        if (to.isEmpty()) m_c.get(q("/Environment/Drives"), {}, show);
        else m_c.get(q("/Environment/DirectoryContents"), {{q("path"), to}, {q("includeFiles"), q("false")}, {q("includeDirectories"), q("true")}}, show);
    }
    P& m_c;
    QLineEdit* m_path;
    QListWidget* m_list;
    QLabel* m_state;
};

class LibrariesPlace : public JellyPlace {
public:
    LibrariesPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_libraries"), {{P::Libraries, 10}, {P::Counts, 300}, {P::Tasks, 10}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("libraries"), .name = q("Libraries"), .usual = QRect(0, 0, 7, 11), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_libraries"), .headers = {q("Name"), q("Kind"), q("In It"), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Text, RowKind::Menu},
                              .columns = {.widths = {260, 100, 180, 44}, .fillMin = 160, .sortColumn = 0, .least = {0, 70, 90, 44}}});
            m_list->menuFor = [this](const QString& id) { return menuFor(id); };
            m_list->rename = [this](const QString& id) { if (const Library* x = library(id)) rename(*x); };
            m_list->remove = [this](const QString& id) { if (const Library* x = library(id)) remove(*x); };
            connect(m_list, &List::chosenChanged, this, [this] { showLibrary(); });
            connect(m_list, &List::clicked, this, [this](const QString&, int column) { if (column < 3) reveal(q("library")); });
            connect(m_list, &List::opened, this, [this](const QString& id) { emit placeWanted(q("library/") + id); });
        }, .link = q("Add Library…"), .linked = [this] { addLibrary(); }, .low = 5});
        m_board->add(Kind{.id = q("library"), .name = q("The Chosen Library"), .usual = QRect(7, 0, 5, 11), .least = QSize(4, 4), .fill = [this](QVBoxLayout* l) { makeDetails(l); }, .low = 12});
        start();
    }

    void refill() override
    {
        if (m_list) {
            QList<QList<QStandardItem*>> rows;
            for (const Library& x : m_c.libraries()) {
                QStringList chips;
                if (m_drafts.contains(x.id)) chips << q("warn|Not Saved");
                if (x.progress >= 0) chips << QStringLiteral("warn|Scanning, %1").arg(percent(x.progress * 100));
                QList<QStandardItem*> r = List::row(x.id, x.name, chips, x.folders.join(q(", ")));
                r.first()->setToolTip(x.folders.join(QLatin1Char('\n')));
                r << List::cell(libraryKind(x.kind)) << List::cell(m_c.countOf(x)) << List::dots();
                rows << r;
            }
            m_list->put(rows, m_c.has(P::Libraries) ? q("There is no library yet. Add Library makes one.") : m_c.problemOf(P::Libraries));
            // The one just added or renamed is chosen as soon as the server has it (its id is another one then).
            for (const Library& x : m_c.libraries()) {
                if (m_wanted.isEmpty() || x.name != m_wanted || x.id.isEmpty()) continue;
                m_list->choose(x.id);
                m_wanted.clear();
            }
            if (m_wanted.isEmpty() && m_list->chosen().isEmpty() && !m_c.libraries().isEmpty()) m_list->chooseFirst();
        }
        showLibrary();
    }
    void open(const QString& what) override
    {
        if (what == QLatin1String("add")) addLibrary();
        else if (m_list) m_list->choose(what);
    }
    bool isBusy() const override { return !m_drafts.isEmpty() || (m_form && m_form->isChanged()); }

private:
    const Library* library(const QString& id) const
    {
        for (const Library& x : m_c.libraries())
            if (x.id == id) return &x;
        return nullptr;
    }
    const Library* chosen() const { return m_list ? library(m_list->chosen()) : m_c.libraries().isEmpty() ? nullptr : &m_c.libraries().first(); }

    void makeDetails(QVBoxLayout* l)
    {
        l->addWidget(heading(q("Folders")));
        m_folders = new QVBoxLayout;
        m_folders->setSpacing(4);
        l->addLayout(m_folders);
        auto* row = new WrapRow(8);
        button(row, q("Add Folder…"), [this] {
            const Library* x = chosen();
            if (!x) return;
            auto* d = new FolderDialog(m_c, x->folders.isEmpty() ? QString() : x->folders.first().section(QLatin1Char('/'), 0, -2), window());
            d->whenChosen([this, d, name = x->name](P::Done done) { m_c.change("POST", q("/Library/VirtualFolders/Paths"), {{q("refreshLibrary"), q("true")}}, QJsonObject{{q("Name"), name}, {q("PathInfo"), QJsonObject{{q("Path"), d->path()}}}}, {P::Libraries}, done); });
            d->open();
        });
        button(row, q("Scan"), [this] { if (const Library* x = chosen()) scan(*x); }, "", q("Looks for new, changed and removed files in this library."));
        button(row, q("Rename…"), [this] { if (const Library* x = chosen()) rename(*x); });
        button(row, q("Remove Library…"), [this] { if (const Library* x = chosen()) remove(*x); }, "", q("Takes it off Jellyfin's list. The files stay."));
        l->addLayout(row);
        m_form = new Form({
            {.type = Field::Switch, .key = q("EnableRealtimeMonitor"), .title = q("Notice New Files at Once"), .note = q("Without this, they appear after the next scan.")},
            {.type = Field::Choice, .key = q("PreferredMetadataLanguage"), .title = q("Language"), .choices = {{q("The Server's"), QString()}}},
            {.type = Field::Choice, .key = q("MetadataCountryCode"), .title = q("Country"), .choices = {{q("The Server's"), QString()}}},
            {.type = Field::Choice, .key = q("AutomaticRefreshIntervalDays"), .title = q("Look Facts Up Again"), .choices = {{q("Never"), q("0")}, {q("Every 30 Days"), q("30")}, {q("Every 60 Days"), q("60")}, {q("Every 90 Days"), q("90")}}},
            {.type = Field::Switch, .key = q("SaveLocalMetadata"), .title = q("Keep Pictures Beside the Media"), .note = q("Other programs find them there too.")},
            {.type = Field::Switch, .key = q("EnableTrickplayImageExtraction"), .title = q("Pictures Over the Time Bar"), .note = q("Made once for each video. That takes the server a while.")},
            {.type = Field::Switch, .key = q("EnableChapterImageExtraction"), .title = q("Pictures of the Chapters")},
            {.type = Field::Switch, .key = q("EnableEmbeddedTitles"), .title = q("Titles From Inside the Files"), .note = q("Instead of their names.")},
            {.type = Field::Switch, .key = q("AutomaticallyAddToCollection"), .title = q("Make Collections Automatically"), .note = q("For movies that belong together.")},
            {.type = Field::Switch, .key = q("Enabled"), .title = q("Shown to the Users")},
        });
        l->addSpacing(4);
        l->addWidget(heading(q("Options")));
        l->addWidget(m_form, 1);
        const auto choices = [](const P::Answer& a, const char* code) {
            QList<QPair<QString, QString>> all = codes(a.json().array(), "DisplayName", code);
            all.prepend({q("The Server's"), QString()});
            return all;
        };
        m_c.get(q("/Localization/Cultures"), {}, [f = QPointer<Form>(m_form), choices](const P::Answer& a) { if (f && a.ok()) f->setChoices(q("PreferredMetadataLanguage"), choices(a, "TwoLetterISOLanguageName")); });
        m_c.get(q("/Localization/Countries"), {}, [f = QPointer<Form>(m_form), choices](const P::Answer& a) { if (f && a.ok()) f->setChoices(q("MetadataCountryCode"), choices(a, "TwoLetterISORegionName")); });
        connect(m_form, &Form::saveWanted, this, [this] {
            const Library* x = chosen();
            if (!x) return;
            m_form->setBusy(true);
            const QStringList keys = m_form->changedKeys();
            QJsonObject wanted;
            m_form->put(wanted);
            const auto end = [self = QPointer<LibrariesPlace>(this), id = x->id](bool ok, const QString& why) {
                if (!self || !self->m_form) return;
                if (ok && self->m_shown == id) self->m_form->saved();
                if (ok && self->m_drafts.remove(id)) self->refill();      // (another library was looked at meanwhile)
                self->m_form->setBusy(false);
                emit self->said(ok ? q("Saved. This takes effect at the next scan.") : why, !ok);
            };
            // The newest options first, as for the server's settings.
            m_c.get(q("/Library/VirtualFolders"), {}, [self = QPointer<LibrariesPlace>(this), id = x->id, end, keys, wanted](const P::Answer& a) {
                if (!self) return;
                for (const Library& y : parseLibraries(a.json())) {
                    if (y.id != id) continue;
                    QJsonObject o = y.options;
                    for (const QString& key : keys) jellyparts::setAt(o, key, jellyparts::at(wanted, key));
                    return self->m_c.change("POST", q("/Library/VirtualFolders/LibraryOptions"), {}, QJsonObject{{q("Id"), id}, {q("LibraryOptions"), o}}, {P::Libraries}, end);
                }
                end(false, a.ok() ? q("Jellyfin doesn't have this library any more.") : a.error);
            });
        });
    }

    void showLibrary()
    {
        if (!m_form) return;
        const Library* x = chosen();
        m_board->grid()->setTitle(q("library"), x ? x->name : q("The Chosen Library"));
        if (!x) return;
        const bool other = m_shown != x->id;
        if (other) {
            // What was changed for the last one and not saved is there again when it is chosen again; its row says so.
            QJsonObject draft;
            m_form->put(draft);
            if (!draft.isEmpty() && library(m_shown)) m_drafts.insert(m_shown, draft);
            const QJsonObject own = m_drafts.take(x->id);
            const bool told = !draft.isEmpty() || !own.isEmpty();
            m_shown = x->id;
            m_form->undo();
            m_form->setValues({});
            m_form->setValues(x->options);
            m_form->change(own);
            if (told) QTimer::singleShot(0, this, [this] { refill(); });
        } else {
            m_form->setValues(x->options);
        }
        const QString now = x->id + x->folders.join(QLatin1Char('\n'));
        if (now == m_folderText) return;
        m_folderText = now;
        while (QLayoutItem* i = m_folders->takeAt(0)) {
            if (QWidget* w = i->widget()) {
                w->setParent(nullptr);
                w->deleteLater();
            }
            delete i;
        }
        for (const QString& f : x->folders) {
            auto* row = new QWidget;
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            auto* t = text(f);
            t->setTextInteractionFlags(Qt::TextSelectableByMouse);
            h->addWidget(t, 1);
            auto* gone = new QToolButton;
            gone->setObjectName(q("link"));
            gone->setText(q("Remove…"));
            gone->setToolTip(q("Jellyfin doesn't look into it any more. The files stay."));
            h->addWidget(gone, 0, Qt::AlignTop);
            connect(gone, &QToolButton::clicked, this, [this, f, name = x->name] {
                sure(q("Remove a Folder"), QStringLiteral("Jellyfin doesn't look into %1 any more, and what is in it goes away from %2.\n\nThe files stay on the server's drive.").arg(f, name), q("Remove Folder"),
                     [this, f, name](P::Done done) { m_c.change("DELETE", q("/Library/VirtualFolders/Paths"), {{q("name"), name}, {q("path"), f}, {q("refreshLibrary"), q("true")}}, {}, {P::Libraries}, done); });
            });
            m_folders->addWidget(row);
        }
    }

    QMenu* menuFor(const QString& id)
    {
        const Library* x = library(id);
        if (!x) return nullptr;
        auto* m = new QMenu(this);
        m->addAction(q("&Open"), m, [this, id] { emit placeWanted(q("library/") + id); });
        m->addAction(q("&Scan"), m, [this, x = *x] { scan(x); });
        m->addSeparator();
        m->addAction(q("&Rename…"), m, [this, x = *x] { rename(x); });
        m->addAction(q("Re&move…"), m, [this, x = *x] { remove(x); });
        return m;
    }

    void scan(const Library& x)
    {
        m_c.change("POST", QStringLiteral("/Items/%1/Refresh").arg(x.id), {{q("metadataRefreshMode"), q("Default")}, {q("imageRefreshMode"), q("Default")}, {q("replaceAllMetadata"), q("false")}, {q("replaceAllImages"), q("false")}}, {}, {P::Libraries}, told(QStringLiteral("Jellyfin is looking through %1.").arg(x.name)));
    }

    void rename(const Library& x)
    {
        QStringList others = names();
        others.removeAll(x.name);                                 // (its own, in other letters)
        AskDialog* d = ask(QStringLiteral("Rename %1").arg(x.name), q("Rename"));
        auto* form = new QFormLayout;
        auto* name = new QLineEdit(x.name);
        form->addRow(q("Name"), name);
        d->body()->addLayout(form);
        const auto check = [=] {
            const QString n = name->text().trimmed(), bad = n == x.name ? q("Type another name first.") : core::jelly::libraryNameProblem(n, others);
            d->setReady(bad.isEmpty(), bad);
            d->hint(n.isEmpty() || n == x.name ? QString() : bad);
        };
        connect(name, &QLineEdit::textChanged, d, check);
        check();
        d->setWork([this, name, x](P::Done done) {
            const QString to = name->text().trimmed();
            m_c.change("POST", q("/Library/VirtualFolders/Name"), {{q("name"), x.name}, {q("newName"), to}, {q("refreshLibrary"), q("true")}}, {}, {}, changed(done, QStringLiteral("%1 is called %2 now.").arg(x.name, to), to));
        });
        d->open();
        name->selectAll();
        name->setFocus();
    }

    void remove(const Library& x)
    {
        sure(QStringLiteral("Remove %1").arg(x.name), QStringLiteral("%1 goes away from Jellyfin for everybody, with what it knows about the titles in it.\n\nThe files stay on the server's drive, and the library can be added again.").arg(x.name), q("Remove Library"),
             [this, x](P::Done done) { m_c.change("DELETE", q("/Library/VirtualFolders"), {{q("name"), x.name}, {q("refreshLibrary"), q("true")}}, {}, {}, changed(done, QStringLiteral("%1 is removed. Its files stay on the server.").arg(x.name))); });
    }

    // After a library came, went or got another name: it is said, the lists and the menu follow, and chosen is the one meant.
    P::Done changed(const P::Done& done, const QString& good, const QString& choose = {})
    {
        return [self = QPointer<LibrariesPlace>(this), done, good, choose](bool ok, const QString& why) {
            done(ok, why);
            if (!self || !ok) return;
            self->m_wanted = choose;
            QTimer::singleShot(30000, self, [self, choose] { if (self->m_wanted == choose) self->m_wanted.clear(); });
            emit self->said(good, false);
            self->m_c.followLibraries();
        };
    }

    QStringList names() const
    {
        QStringList l;
        for (const Library& x : m_c.libraries()) l << x.name;
        return l;
    }

    void addLibrary()
    {
        AskDialog* d = ask(q("Add a Library"), q("Add"));
        d->setMinimumWidth(520);
        auto* form = new QFormLayout;
        auto* kind = new QComboBox;
        for (const auto& k : libraryKinds()) kind->addItem(k.first, k.second);
        const QStringList others = names();
        auto* name = new QLineEdit(core::jelly::freeName(kind->currentText(), others));
        form->addRow(q("Kind"), kind);
        form->addRow(q("Name"), name);
        d->body()->addLayout(form);
        d->body()->addWidget(text(q("Folders")));
        auto* folders = new QListWidget;
        folders->setObjectName(q("folders"));
        folders->setFixedHeight(110);
        d->body()->addWidget(folders);
        auto* row = new QHBoxLayout;
        QPushButton* more = button(row, q("Add Folder…"), {});
        QPushButton* gone = button(row, q("Remove"), {});
        more->setAutoDefault(false);
        gone->setAutoDefault(false);
        row->addStretch(1);
        d->body()->addLayout(row);
        d->say(q("Jellyfin reads what is in them and looks up its facts and pictures. The files aren't changed."), true);
        const auto check = [=] {
            const QString n = name->text().trimmed(), bad = core::jelly::libraryNameProblem(n, others);
            d->setReady(bad.isEmpty() && folders->count() > 0, bad.isEmpty() ? q("Add a folder first.") : bad);
            d->hint(n.isEmpty() ? QString() : bad);
            gone->setEnabled(folders->currentRow() >= 0);
        };
        connect(kind, &QComboBox::activated, d, [=] {
            for (const auto& k : libraryKinds())
                if (name->text() == core::jelly::freeName(k.first, others) || name->text().trimmed().isEmpty()) return name->setText(core::jelly::freeName(kind->currentText(), others));
        });
        connect(name, &QLineEdit::textChanged, d, check);
        connect(folders, &QListWidget::currentRowChanged, d, check);
        connect(gone, &QPushButton::clicked, d, [=] {
            delete folders->takeItem(folders->currentRow());
            check();
        });
        connect(more, &QPushButton::clicked, d, [=, this] {
            auto* f = new FolderDialog(m_c, folders->count() ? folders->item(folders->count() - 1)->text().section(QLatin1Char('/'), 0, -2) : QString(), d);
            f->whenChosen();
            connect(f, &QDialog::accepted, d, [=] {
                if (folders->findItems(f->path(), Qt::MatchExactly).isEmpty()) folders->addItem(f->path());
                check();
            });
            f->open();
        });
        check();
        d->setWork([this, kind, name, folders](P::Done done) {
            P::Query query{{q("name"), name->text().trimmed()}, {q("refreshLibrary"), q("true")}};
            QJsonArray paths;
            for (int i = 0; i < folders->count(); ++i) paths << QJsonObject{{q("Path"), folders->item(i)->text()}};
            query << qMakePair(q("collectionType"), kind->currentData().toString());
            const QString added = name->text().trimmed();
            m_c.change("POST", q("/Library/VirtualFolders"), query, QJsonObject{{q("LibraryOptions"), QJsonObject{{q("PathInfos"), paths}, {q("EnableRealtimeMonitor"), true}}}}, {P::Tasks},      // (as its own page adds one)
                       changed(done, QStringLiteral("%1 is added. Jellyfin looks through its folders now.").arg(added), added));
        });
        d->open();
        name->selectAll();
        name->setFocus();
    }

    List* m_list = nullptr;
    Form* m_form = nullptr;
    QVBoxLayout* m_folders = nullptr;
    QString m_shown, m_folderText, m_wanted;
    QHash<QString, QJsonObject> m_drafts;                         // by library: options that were changed and aren't saved
};

// ---------------------------------------------------------------------------------------------------------------
// Devices

class DevicesPlace : public JellyPlace {
public:
    DevicesPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_devices"), {{P::Devices, 20}, {P::Sessions, 10}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("devices"), .name = q("Devices"), .usual = QRect(0, 0, 8, 12), .least = QSize(5, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, deviceShape("jellyfin_devices", true));
            m_list->menuFor = [this](const QString& id) { return menuFor(id); };
            connect(m_list, &List::clicked, this, [this](const QString& id, int column) { if (column == 4) signOut(id); });
        }, .tip = q("Every device where somebody signed in."), .low = 5});
        m_board->add(Kind{.id = q("quick"), .name = q("Let a Device In"), .usual = QRect(8, 0, 4, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
            QVBoxLayout* v = inside(l);
            v->addWidget(text(q("A TV or a phone that shows a Quick Connect code: type the code here, and it is signed in as you, without a password."), "muted"));
            auto* row = new QHBoxLayout;
            m_code = new QLineEdit;
            m_code->setPlaceholderText(q("123456"));
            m_code->setAccessibleName(q("Quick Connect Code"));
            row->addWidget(m_code, 1);
            m_let = button(row, q("Let It In"), [this] { letIn(); }, "primary");
            v->addLayout(row);
            m_said = text({}, "muted");
            v->addWidget(m_said);
            v->addStretch(1);
            connect(m_code, &QLineEdit::textChanged, this, [this] { showQuick(); });
            connect(m_code, &QLineEdit::returnPressed, this, [this] { if (m_let->isEnabled()) letIn(); });
            showQuick();
        }});
        m_board->add(Kind{.id = q("open"), .name = q("Open Now"), .usual = QRect(8, 4, 4, 8), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
            m_open = new Rows(Rows::Table);
            m_open->setEmptyText(q("Jellyfin isn't open anywhere right now."));
            l->addWidget(dash::scrolled(m_open), 1);
        }, .tip = q("Where Jellyfin is open right now.")});
        start();
    }
    void hideEvent(QHideEvent* e) override
    {
        JellyPlace::hideEvent(e);
        if (std::exchange(m_wrong, false)) {                      // a code that wasn't right isn't there the next time
            m_code->clear();
            sayQuick({}, {});
        }
    }
    void look() override
    {
        JellyPlace::look();
        m_c.get(q("/QuickConnect/Enabled"), {}, [self = QPointer<DevicesPlace>(this)](const P::Answer& a) {
            if (!self || !a.ok()) return;
            self->m_off = a.body.trimmed().toLower() == "false";
            self->showQuick();
        });
    }
    void refill() override
    {
        if (m_list) m_list->put(deviceRows(m_c), m_c.has(P::Devices) ? q("Nobody is signed in.") : m_c.problemOf(P::Devices));
        if (m_open) {
            QList<Row> l;
            for (const Session& s : m_c.sessions())
                l << Row{.name = s.device.isEmpty() ? s.client : s.device, .text = s.on ? fullName(s.item) : s.user, .right = s.on ? s.paused ? q("Paused") : how(s) : ago(s.active, now()), .tone = s.on ? q("ok") : q("muted"), .dot = true, .tip = QStringLiteral("%1 %2, %3, %4").arg(s.client, s.version, s.user, s.address)};
            m_open->setRows(l);
        }
    }
    bool focusSearch() override
    {
        if (m_list) m_list->focusSearch();
        return m_list;
    }

private:
    void signOut(const QString& id)
    {
        signOutDevice(m_c, id, [this](const QString& a, const QString& b, const QString& y, std::function<void(P::Done)> w) { return sure(a, b, y, std::move(w)); });
    }
    QMenu* menuFor(const QString& id)
    {
        auto* m = new QMenu(this);
        const bool own = id == m_c.deviceId();
        m->addAction(q("&Rename…"), m, [this, id] {
            for (const Device& d : m_c.devices()) {
                if (d.id != id) continue;
                AskDialog* a = tsdialogs::line(q("Rename a Device"), q("Name"), d.name, q("Rename"), [](const QString& t) { return t.trimmed().isEmpty() ? q("Type a name first.") : QString(); },
                                               [this, id](const QString& t, P::Done done) { m_c.change("POST", q("/Devices/Options"), {{q("id"), id}}, QJsonObject{{q("CustomName"), t.trimmed()}}, {P::Devices}, done); }, window());
                a->setBusyText(q("Asking Jellyfin…"));
                if (auto* name = a->findChild<QLineEdit*>()) {        // (a small correction shouldn't mean typing all of it)
                    name->setText(d.name);
                    name->selectAll();
                }
                return a->open();
            }
        });
        add(m, q("&Sign Out…"), own ? q("This is Packrat itself: More, Sign Out.") : QString(), [this, id] { signOut(id); });
        return m;
    }
    // Where Quick Connect is turned off nothing can be typed, and the card says why.
    void showQuick()
    {
        if (!m_code) return;
        const QString off = q("Quick Connect is turned off on this server. It can be turned on under Settings.");
        if (m_off && !m_code->text().isEmpty()) return m_code->clear();      // (which comes back here)
        may(m_code, m_off ? off : QString());
        may(m_let, m_off ? off : m_code->text().trimmed().isEmpty() ? q("Type the code first.") : QString());
        if (m_off || m_said->text() == off) sayQuick(m_off ? off : QString(), {});
    }
    void sayQuick(const QString& t, const QString& tone = {})
    {
        m_said->setText(t);
        jellyparts::tint(m_said, tone);
    }
    void letIn()
    {
        const QString code = m_code->text().remove(QRegularExpression(q("\\s")));
        sayQuick(q("Asking Jellyfin…"), {});
        m_c.send("POST", q("/QuickConnect/Authorize"), {{q("code"), code}, {q("userId"), m_c.userId()}}, {}, [self = QPointer<DevicesPlace>(this)](const P::Answer& a) {
            if (!self) return;
            const bool in = a.ok() && a.body.trimmed() != "false";
            self->sayQuick(in ? q("The device is signed in as you now.") : a.status == 404 || a.ok() ? q("No device waits with this code. A code counts for ten minutes.") : a.status == 401 ? q("Quick Connect is turned off on this server (Settings, General).") : a.error);
            self->m_wrong = !in;
            if (in) self->m_code->clear();
            else self->m_code->selectAll();                       // the next one is typed over it
            if (in) QTimer::singleShot(3000, self, [self] { self->askAgain(P::Devices); });
        });
    }
    List* m_list = nullptr;
    QLineEdit* m_code = nullptr;
    QPushButton* m_let = nullptr;
    QLabel* m_said = nullptr;
    Rows* m_open = nullptr;
    bool m_off = false, m_wrong = false;                          // Quick Connect; the code that was typed
};

// ---------------------------------------------------------------------------------------------------------------
// Activity

class ActivityPlace : public JellyPlace {
public:
    ActivityPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_activity"), {{P::Activity, 15}, {P::Users, 0}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("activity"), .name = q("Activity"), .usual = QRect(0, 0, 12, 12), .least = QSize(5, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_activity"), .headers = {q("What"), q("User"), q("When"), q("Kind")}, .kinds = {RowKind::TwoLines, RowKind::Text, RowKind::Text, RowKind::State},
                              .columns = {.widths = {420, 120, 150, 130}, .sortColumn = 2, .sortOrder = Qt::DescendingOrder, .least = {0, 70, 0, 0}}, .search = q("Search the Activity"),
                              .shows = {{q("Everything"), q("all")}, {q("Problems"), q("problem")}, {q("What Users Did"), q("user")}, {q("What the Server Did"), q("!user")}}});
            m_more = button(m_list->top(), q("Show More"), [this] { m_c.setActivityCount(int(m_c.activity().size()) + 300); }, "", q("Older ones."));
            connect(m_list, &List::opened, this, [this](const QString& id) {
                for (const Event& e : m_c.activity())
                    if (QString::number(e.id) == id && !e.item.isEmpty()) {
                        Item i;
                        i.id = e.item;
                        emit m_do.openWanted(i);
                    }
            });
        }});
        start();
    }
    void refill() override
    {
        if (!m_list) return;
        QHash<QString, QString> names;
        for (const User& u : m_c.users()) names.insert(plainId(u.id), u.name);
        QList<QList<QStandardItem*>> rows;
        for (const Event& e : m_c.activity()) {
            const QString user = names.value(plainId(e.userId));
            const bool bad = tone(e.level) != QLatin1String("ok");
            QStringList states;
            if (!user.isEmpty()) states << q("user");
            if (bad) states << q("problem");
            QList<QStandardItem*> r = List::row(QString::number(e.id), e.text, {}, {}, states, e.more + QLatin1Char(' ') + user);
            r.first()->setData(e.more, pagetable::kMoreRole);
            r << List::cell(user) << List::cell(day(e.at), e.at.toMSecsSinceEpoch()) << List::cell(e.level == QLatin1String("Information") ? q("Notice") : e.level == QLatin1String("Error") || e.level == QLatin1String("Critical") ? q("Problem") : e.level, {}, tone(e.level));
            rows << r;
        }
        m_list->put(rows, m_c.has(P::Activity) ? q("Nothing has happened yet.") : m_c.problemOf(P::Activity));
        may(m_more, m_c.activity().size() >= m_c.activityTotal() ? q("These are all of them.") : QString(), QStringLiteral("%1 of %2 are shown.").arg(core::fmt::count(m_c.activity().size()), core::fmt::count(m_c.activityTotal())));
    }
    bool focusSearch() override
    {
        if (m_list) m_list->focusSearch();
        return m_list;
    }

private:
    List* m_list = nullptr;
    QPushButton* m_more = nullptr;
};

// ---------------------------------------------------------------------------------------------------------------
// Tasks

class TasksPlace : public JellyPlace {
public:
    TasksPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_tasks"), {{P::Tasks, 10}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("tasks"), .name = q("Tasks"), .usual = QRect(0, 0, 8, 12), .least = QSize(5, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_tasks"), .headers = {q("Task"), q("State"), q("When"), QString()}, .kinds = {RowKind::Name, RowKind::State, RowKind::Text, RowKind::Button},
                              .columns = {.widths = {300, 190, 160, 90}, .fillMin = 170, .sortColumn = 0, .least = {0, 110, 90, 0}}, .search = q("Search for a Task"),
                              .shows = {{q("All"), q("all")}, {q("Running"), q("running")}, {q("Failed"), q("failed")}}, .sentence = true});
            connect(m_list, &List::clicked, this, [this](const QString& id, int column) { if (column == 3) toggle(id); });
            connect(m_list, &List::chosenChanged, this, [this] { showTask(); });
            connect(m_list, &List::clicked, this, [this](const QString&, int column) { if (column < 3) reveal(q("task")); });
        }, .low = 6});
        m_board->add(Kind{.id = q("task"), .name = q("The Chosen Task"), .usual = QRect(8, 0, 4, 12), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
            QVBoxLayout* v = inside(l);
            m_about = text({}, "muted");
            m_state = text({});
            v->addWidget(m_about);
            v->addWidget(m_state);
            m_triggers = new QVBoxLayout;
            m_triggers->setSpacing(4);
            v->addLayout(m_triggers);
            auto* row = new WrapRow(8);
            m_run = button(row, q("Run Now"), [this] { if (const Task* t = chosen()) toggle(t->id); }, "primary");
            m_time = button(row, q("Add a Time…"), [this] { addTime(); });
            v->addLayout(row);
            v->addStretch(1);
        }, .low = 6});
        start();
    }
    void refill() override
    {
        if (m_list) {
            QList<QList<QStandardItem*>> rows;
            for (const Task& t : m_c.tasks()) {
                QStringList states;
                if (t.running) states << q("running");
                if (t.ended == QLatin1String("Failed")) states << q("failed");
                QStringList when;
                for (const QJsonValue& v : t.triggers) {
                    const QString one = triggerText(v.toObject());
                    when << (when.isEmpty() ? one : one.left(1).toLower() + one.mid(1));
                }
                QList<QStandardItem*> r = List::row(t.id, t.name, {}, t.about, states, t.group);
                r << List::cell(taskState(t, now()), t.running ? 0 : t.to.isValid() ? -t.to.toSecsSinceEpoch() : 1, t.running ? q("warn") : tone(t.ended)) << List::cell(when.isEmpty() ? q("Only Manually") : when.join(q(", "))) << List::cell(t.running ? q("Stop") : q("Run"));
                if (!t.error.isEmpty()) r.at(1)->setToolTip(t.error);
                rows << r;
            }
            m_list->put(rows, m_c.has(P::Tasks) ? q("Jellyfin has no tasks.") : m_c.problemOf(P::Tasks));
            if (m_list->chosen().isEmpty() && !m_c.tasks().isEmpty()) m_list->chooseFirst();
        }
        showTask();
    }
    void open(const QString& id) override
    {
        if (m_list) m_list->choose(id);
    }
    bool focusSearch() override
    {
        if (m_list) m_list->focusSearch();
        return m_list;
    }

private:
    const Task* task(const QString& id) const
    {
        for (const Task& t : m_c.tasks())
            if (t.id == id) return &t;
        return nullptr;
    }
    const Task* chosen() const { return m_list ? task(m_list->chosen()) : m_c.tasks().isEmpty() ? nullptr : &m_c.tasks().first(); }
    void toggle(const QString& id)
    {
        const Task* t = task(id);
        if (!t || t->stopping) return;
        m_c.change(t->running ? "DELETE" : "POST", q("/ScheduledTasks/Running/") + id, {}, {}, {P::Tasks}, told(t->running ? QStringLiteral("%1 is being stopped.").arg(t->name) : QStringLiteral("%1 runs.").arg(t->name)));
    }
    void showTask()
    {
        if (!m_about) return;
        const Task* t = chosen();
        m_board->grid()->setTitle(q("task"), t ? t->name : q("The Chosen Task"));
        m_about->setText(t ? t->about : q("Choose a task in the list."));
        m_state->setText(t ? taskState(*t, now()) + (t->error.isEmpty() ? QString() : QLatin1Char('\n') + t->error) : QString());
        m_run->setVisible(t);
        m_time->setVisible(t);
        if (t) {
            m_run->setText(t->running ? q("Stop") : q("Run Now"));
            may(m_run, t->stopping ? q("It is being stopped.") : QString());
        }
        const QByteArray now = t ? t->id.toUtf8() + QJsonDocument(t->triggers).toJson() : QByteArray();
        if (now == m_shown) return;
        m_shown = now;
        while (QLayoutItem* i = m_triggers->takeAt(0)) {
            if (QWidget* w = i->widget()) {
                w->setParent(nullptr);
                w->deleteLater();
            }
            delete i;
        }
        if (!t) return;
        m_triggers->addWidget(heading(q("When")));
        if (t->triggers.isEmpty()) m_triggers->addWidget(text(q("Only manually."), "muted"));
        for (int k = 0; k < t->triggers.size(); ++k) {
            const QJsonObject o = t->triggers.at(k).toObject();
            auto* row = new QWidget;
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            const qint64 most = qint64(o.value(q("MaxRuntimeTicks")).toDouble());
            h->addWidget(text(triggerText(o) + (most > 0 ? QStringLiteral(", for at most %1").arg(length(most)) : QString())), 1);
            auto* gone = new QToolButton;
            gone->setObjectName(q("link"));
            gone->setText(q("Remove"));
            h->addWidget(gone, 0, Qt::AlignTop);
            connect(gone, &QToolButton::clicked, this, [this, id = t->id, o] {
                changeTriggers(id, [o](const QJsonArray& now) {
                    QJsonArray l;
                    bool done = false;
                    for (const QJsonValue& v : now) {
                        if (!done && v.toObject() == o) done = true;
                        else l << v;
                    }
                    return l;
                }, told({}));
            });
            m_triggers->addWidget(row);
        }
    }
    // As they are now, not as they were at the last look: what was added in the browser meanwhile stays.
    void changeTriggers(const QString& id, const std::function<QJsonArray(const QJsonArray&)>& change, P::Done done)
    {
        m_c.send("GET", QStringLiteral("/ScheduledTasks/%1").arg(id), {}, {}, [self = QPointer<TasksPlace>(this), id, change, done](const P::Answer& a) {
            const QJsonObject o = QJsonDocument::fromJson(a.body).object();
            if (!a.ok() || !o.value(q("Triggers")).isArray()) return done(false, a.ok() ? q("Jellyfin didn't say when it runs now.") : a.error);
            if (self) self->setTriggers(id, change(o.value(q("Triggers")).toArray()), done);
        });
    }
    void setTriggers(const QString& id, const QJsonArray& l, P::Done done)
    {
        // (an empty list has to be sent as one)
        m_c.send("POST", QStringLiteral("/ScheduledTasks/%1/Triggers").arg(id), {}, QJsonDocument(l).toJson(QJsonDocument::Compact), [self = QPointer<TasksPlace>(this), done](const P::Answer& a) {
            done(a.ok(), a.error);
            if (self) self->askAgain(P::Tasks);
        });
    }
    void addTime()
    {
        const Task* t = chosen();
        if (!t) return;
        AskDialog* d = ask(QStringLiteral("When %1 Runs").arg(t->name), q("Add"));
        auto* form = new QFormLayout;
        auto* kind = new QComboBox;
        kind->addItem(q("Every Day"), q("DailyTrigger"));
        kind->addItem(q("Every Week"), q("WeeklyTrigger"));
        kind->addItem(q("At Intervals"), q("IntervalTrigger"));
        kind->addItem(q("When Jellyfin Starts"), q("StartupTrigger"));
        auto* day = new QComboBox;
        for (const char* n : {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"}) day->addItem(q(n), q(n));
        // Any time can be typed, and the full hours are in its list.
        auto* at = new QComboBox;
        at->setEditable(true);
        at->setInsertPolicy(QComboBox::NoInsert);
        at->setCompleter(nullptr);
        at->lineEdit()->setTextMargins(-2, 0, 0, 0);              // in line with the words of the other boxes
        for (int h = 0; h < 24; ++h) at->addItem(QLocale::system().toString(QTime(h, 0), QLocale::ShortFormat));
        at->setCurrentIndex(3);
        auto* every = new QComboBox;
        for (const int m : {15, 30, 60, 120, 180, 240, 360, 480, 720, 1440}) every->addItem(m < 60 ? QStringLiteral("Every %1 Minutes").arg(m) : m == 60 ? q("Every Hour") : QStringLiteral("Every %1 Hours").arg(m / 60), m);
        every->setCurrentIndex(every->findData(720));
        auto* most = new QComboBox;
        most->addItem(q("When It Is Done"), 0);
        for (const int h : {1, 2, 3, 4, 6, 8}) most->addItem(QStringLiteral("After %1").arg(core::fmt::countOf(h, q("Hour"), q("Hours"))), h);
        form->addRow(q("Runs"), kind);
        form->addRow(q("Day"), day);
        form->addRow(q("Time"), at);
        form->addRow(q("Interval"), every);
        form->addRow(q("Stops"), most);
        d->body()->addLayout(form);
        d->say(q("By the server's own clock."), true);
        const auto show = [=] {
            const QString k = kind->currentData().toString();
            form->setRowVisible(day, k == QLatin1String("WeeklyTrigger"));
            form->setRowVisible(at, k == QLatin1String("DailyTrigger") || k == QLatin1String("WeeklyTrigger"));
            form->setRowVisible(every, k == QLatin1String("IntervalTrigger"));
        };
        const auto trigger = [=] {
            const QString k = kind->currentData().toString();
            QJsonObject o{{q("Type"), k}};
            if (k == QLatin1String("DailyTrigger") || k == QLatin1String("WeeklyTrigger")) o[q("TimeOfDayTicks")] = double(QTime(0, 0).secsTo(core::jelly::readTime(at->currentText())) * kTicks);
            if (k == QLatin1String("WeeklyTrigger")) o[q("DayOfWeek")] = day->currentData().toString();
            if (k == QLatin1String("IntervalTrigger")) o[q("IntervalTicks")] = double(every->currentData().toInt() * 60 * kTicks);
            return o;
        };
        const auto there = [trigger, all = t->triggers] {         // however long it may run then
            const QJsonObject o = trigger();
            return std::any_of(all.begin(), all.end(), [&o](const QJsonValue& v) {
                const QJsonObject x = v.toObject();
                return x.value(q("Type")) == o.value(q("Type")) && x.value(q("TimeOfDayTicks")).toDouble() == o.value(q("TimeOfDayTicks")).toDouble()
                    && x.value(q("DayOfWeek")).toString() == o.value(q("DayOfWeek")).toString() && x.value(q("IntervalTicks")).toDouble() == o.value(q("IntervalTicks")).toDouble();
            });
        };
        while (at->currentIndex() < 23 && there()) at->setCurrentIndex(at->currentIndex() + 1);      // (the first hour that is free)
        const auto check = [=] {
            const bool bad = form->isRowVisible(at) && !core::jelly::readTime(at->currentText()).isValid(), twice = !bad && there();
            const QString why = twice ? q("It runs then already.") : QStringLiteral("That isn't a time. It looks like %1.").arg(QLocale::system().toString(QTime(16, 30), QLocale::ShortFormat));
            d->setReady(!bad && !twice, why);
            d->hint(twice || (bad && !at->currentText().trimmed().isEmpty()) ? why : QString());
        };
        connect(kind, &QComboBox::activated, d, [=] {
            show();
            check();
        });
        connect(at, &QComboBox::editTextChanged, d, check);
        connect(day, &QComboBox::activated, d, check);
        connect(every, &QComboBox::activated, d, check);
        connect(at->lineEdit(), &QLineEdit::returnPressed, d, [d] { if (d->okButton()->isEnabled()) d->okButton()->click(); });
        show();
        check();
        d->setWork([this, id = t->id, trigger, most](P::Done done) {
            if (!task(id)) return done(false, q("Jellyfin doesn't have this task any more."));
            QJsonObject o = trigger();
            if (most->currentData().toInt() > 0) o[q("MaxRuntimeTicks")] = double(most->currentData().toInt() * 3600 * kTicks);
            changeTriggers(id, [o](QJsonArray l) {
                l << o;
                return l;
            }, done);
        });
        d->open();
        kind->setFocus();
    }
    List* m_list = nullptr;
    QLabel *m_about = nullptr, *m_state = nullptr;
    QVBoxLayout* m_triggers = nullptr;
    QPushButton *m_run = nullptr, *m_time = nullptr;
    QByteArray m_shown;
};

// ---------------------------------------------------------------------------------------------------------------
// Plugins

// "MoviesAndShows", "LiveTV": as the catalog writes them, in words.
QString groupName(QString group)
{
    static const QRegularExpression word(q("(?<=[a-z])(?=[A-Z])"));
    return group.replace(word, q(" ")).replace(q(" And "), q(" and "));
}

class PluginsPlace : public JellyPlace {
public:
    PluginsPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_plugins"), {{P::Plugins, 0}, {P::Repositories, 0}, {P::Info, 30}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("plugins"), .name = q("Installed"), .usual = QRect(0, 0, 7, 6), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_plugins"), .headers = {q("Name"), q("Version"), q("State"), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Pill, RowKind::Menu}, .columns = {.widths = {280, 90, 140, 44}, .sortColumn = 0, .least = {0, 0, 0, 44}}, .sentence = true});
            m_list->menuFor = [this](const QString& id) { return menuFor(id); };
        }, .low = 5});
        m_board->add(Kind{.id = q("repositories"), .name = q("Where They Come From"), .usual = QRect(7, 0, 5, 6), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            m_from = list(l, {.key = q("jellyfin_repositories"), .headers = {q("Name"), q("State"), QString()}, .kinds = {RowKind::Name, RowKind::Pill, RowKind::Menu}, .columns = {.widths = {260, 80, 44}, .sortColumn = 0, .least = {0, 0, 44}}});
            m_from->menuFor = [this](const QString& id) { return repositoryMenu(id); };
        }, .tip = q("The lists that the catalog is made of."), .link = q("Add…"), .linked = [this] { addRepository(); }, .low = 4});
        m_board->add(Kind{.id = q("catalog"), .name = q("Catalog"), .usual = QRect(0, 6, 12, 7), .least = QSize(5, 3), .fill = [this](QVBoxLayout* l) {
            m_catalog = list(l, {.key = q("jellyfin_catalog"), .headers = {q("Name"), q("Kind"), q("Newest"), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Text, RowKind::Button}, .columns = {.widths = {480, 130, 100, 110}, .sortColumn = 0, .least = {0, 80, 0, 0}},
                                 .search = q("Search the Catalog"), .shows = {{q("All"), q("all")}, {q("Not Installed"), q("!installed")}, {q("Installed"), q("installed")}}, .sentence = true});
            connect(m_catalog, &List::clicked, this, [this](const QString& id, int column) { if (column == 3) install(id); });
        }});
        connect(&c, &P::changed, this, [this](int part) { if (part == P::Packages) refill(); });
        start();
    }
    void look() override
    {
        JellyPlace::look();
        // The server fetches the catalog from the internet: once is enough.
        if (!m_asked || !m_c.problemOf(P::Packages).isEmpty()) m_c.load(P::Packages);
        m_asked = true;
    }
    void refill() override
    {
        QHash<QString, QString> have;
        QSet<QString> broke;                                      // installed, and Jellyfin couldn't load them
        for (const Plugin& p : m_c.plugins())
            if (p.status == QLatin1String("NotSupported") || p.status == QLatin1String("Malfunctioned")) broke << plainId(p.id);
        for (const Plugin& p : m_c.plugins())
            if (p.status != QLatin1String("Deleted") && p.status != QLatin1String("Superseded") && p.status != QLatin1String("Superceded")) have.insert(plainId(p.id), p.version);
        if (m_list) {
            QList<QList<QStandardItem*>> rows;
            for (const Plugin& p : m_c.plugins()) {
                QList<QStandardItem*> r = List::row(p.id + QLatin1Char('/') + p.version, p.name, {}, p.about);
                r << List::cell(p.version) << List::cell(pluginState(p.status), {}, tone(p.status)) << List::dots();
                rows << r;
            }
            m_list->put(rows, m_c.has(P::Plugins) ? q("No plugin is installed.") : m_c.problemOf(P::Plugins));
        }
        if (m_from) {
            QList<QList<QStandardItem*>> rows;
            for (const Repository& r : m_c.repositories()) rows << (List::row(r.url, r.name, {}, r.url) << List::cell(r.on ? q("On") : q("Off"), {}, r.on ? q("ok") : q("idle")) << List::dots());
            m_from->put(rows, m_c.has(P::Repositories) ? q("There is no list.") : m_c.problemOf(P::Repositories));
        }
        if (m_catalog) {
            QList<QList<QStandardItem*>> rows;
            for (const Package& p : m_c.packages()) {
                const bool in = have.contains(plainId(p.id));
                const QList<Package::Version> good = fitting(p);
                const QString newest = !good.isEmpty() ? good.first().version : p.versions.isEmpty() ? QString() : p.versions.first().version;
                const bool newer = in && !good.isEmpty() && newest != have.value(plainId(p.id));
                const bool broken = broke.contains(plainId(p.id));
                QList<QStandardItem*> r = List::row(p.id, p.name, broken ? QStringList{q("err|Doesn't Work Here")} : in ? QStringList{q("ok|Installed")} : QStringList(), p.about.isEmpty() ? p.more : p.about, in ? QStringList{q("installed")} : QStringList(), p.owner + QLatin1Char(' ') + groupName(p.group));
                r << List::cell(groupName(p.group)) << List::cell(newest) << List::cell(good.isEmpty() ? QString() : !in ? q("Install") : newer ? q("Update") : QString());
                if (good.isEmpty() && !in) r.at(2)->setText(q("Doesn't Fit"));
                if (good.isEmpty() && !in) r.at(2)->setToolTip(QStringLiteral("None of its versions is made for Jellyfin %1.").arg(m_c.info().version));
                r.first()->setToolTip(p.more.isEmpty() ? p.about : p.more);
                rows << r;
            }
            m_catalog->put(rows, m_c.has(P::Packages) ? q("The catalog is empty.") : m_c.problemOf(P::Packages).isEmpty() ? q("Jellyfin is fetching the catalog…") : m_c.problemOf(P::Packages));
        }
    }
    bool focusSearch() override
    {
        if (m_catalog) m_catalog->focusSearch();
        return m_catalog;
    }
    void open(const QString& name) override                       // that one in the catalog
    {
        if (m_catalog) m_catalog->searchFor(name);
        reveal(q("catalog"));
    }

private:
    QMenu* menuFor(const QString& id)
    {
        for (const Plugin& p : m_c.plugins()) {
            if (p.id + QLatin1Char('/') + p.version != id) continue;
            auto* m = new QMenu(this);
            const bool off = p.status == QLatin1String("Disabled"), gone = p.status == QLatin1String("Deleted");
            const QString at = QStringLiteral("/Plugins/%1/%2").arg(p.id, p.version), later = gone ? q("It is removed when Jellyfin restarts.") : QString();
            m->addAction(q("Its &Settings in the Browser"), m, [this] { m_do.browse(QUrl(m_c.pageAddress() + q("#/dashboard/plugins"))); })->setToolTip(q("Every plugin has its own page for them."));
            // (Jellyfin turns its own ones on again at every start)
            add(m, off ? q("Turn &On") : q("Turn &Off"), gone ? later : !off && !p.canRemove ? q("It is a part of Jellyfin and stays on. Which sources a library asks is chosen in the browser, for each library.") : QString(), [this, p, off] { turn(p, off); });
            m->addSeparator();
            add(m, q("&Uninstall…"), gone ? later : p.canRemove ? QString() : q("It is a part of Jellyfin."), [this, at, name = p.name] {
                sure(QStringLiteral("Uninstall %1").arg(name), q("The plugin and its settings go away when Jellyfin restarts. Your media stays."), q("Uninstall"), [this, at](P::Done done) { m_c.change("DELETE", at, {}, {}, {P::Plugins, P::Info}, done); });
            });
            return m;
        }
        return nullptr;
    }
    QList<Package::Version> fitting(const Package& p) const
    {
        QList<Package::Version> l;
        for (const Package::Version& v : p.versions)
            if (core::jelly::fits(v.needs, m_c.info().version)) l << v;
        return l;
    }
    // Jellyfin turns some of them on or off and says "not found" all the same: what the list says then is what counts.
    void turn(const Plugin& p, bool on)
    {
        const P::Done said = told(QStringLiteral("%1 is turned %2. That takes effect after a restart of Jellyfin.").arg(p.name, on ? q("on") : q("off")));
        m_c.send("POST", QStringLiteral("/Plugins/%1/%2/%3").arg(p.id, p.version, on ? q("Enable") : q("Disable")), {}, {}, [self = QPointer<PluginsPlace>(this), id = p.id, version = p.version, on, said](const P::Answer& a) {
            if (!self) return;
            self->m_c.load(P::Info);                              // is a restart needed now
            if (a.status != 404) {
                self->m_c.load(P::Plugins);
                return said(a.ok(), a.error);
            }
            self->m_c.get(q("/Plugins"), {}, [self, id, version, on, said, why = a.error](const P::Answer& b) {
                if (!self) return;
                bool done = false;
                for (const Plugin& x : parsePlugins(b.json()))
                    if (x.id == id && x.version == version) done = (x.status != QLatin1String("Disabled")) == on;
                self->m_c.load(P::Plugins);
                said(done, why);
            });
        });
    }
    void install(const QString& id)
    {
        for (Package p : m_c.packages()) {
            if (p.id != id) continue;
            p.versions = fitting(p);                              // (another one would only say after the restart that it doesn't work)
            if (p.versions.isEmpty()) return;
            AskDialog* d = ask(QStringLiteral("Install %1").arg(p.name), q("Install"));
            d->say(p.about.isEmpty() ? p.more : p.about);
            auto* form = new QFormLayout;
            auto* version = new QComboBox;
            for (const Package::Version& v : p.versions) version->addItem(v.at.isValid() ? QStringLiteral("%1, %2").arg(v.version, QLocale::system().toString(v.at.toLocalTime().date(), QLocale::ShortFormat)) : v.version);
            form->addRow(q("Version"), version);
            d->body()->addLayout(form);
            QLabel* made = d->say({}, true);
            auto* from = d->say({}, true);
            const auto show = [=, server = m_c.info().version] {
                const Package::Version& v = p.versions.at(version->currentIndex());
                made->setText(v.needs.isEmpty() ? q("The catalog doesn't say which Jellyfin it is made for.")
                                                : QStringLiteral("The catalog says it is made for Jellyfin %1. This server has %2. Whether it really works shows after the restart.").arg(v.needs.section(QLatin1Char('.'), 0, 2), server));
                from->setText(QStringLiteral("By %1%2. A plugin runs inside Jellyfin and can do whatever Jellyfin can: install only what you trust.\n\nIt works after Jellyfin restarts.").arg(p.owner.isEmpty() ? q("an unnamed author") : p.owner, v.repository.isEmpty() ? QString() : QStringLiteral(", from %1").arg(v.repository)));
            };
            connect(version, &QComboBox::activated, d, show);
            show();
            d->setWork([this, p, version](P::Done done) {
                const Package::Version& v = p.versions.at(version->currentIndex());
                m_c.change("POST", q("/Packages/Installed/") + path(p.name), {{q("assemblyGuid"), p.id}, {q("version"), v.version}, {q("repositoryUrl"), v.url}}, {}, {P::Plugins, P::Info}, [self = QPointer<PluginsPlace>(this), done, name = p.name](bool ok, const QString& why) {
                    done(ok, why);
                    if (!self || !ok) return;
                    emit self->said(QStringLiteral("%1 is being installed. It works after Jellyfin restarts.").arg(name), false);
                    QTimer::singleShot(8000, self, [self] { self->m_c.load(P::Plugins); });
                });
            });
            return d->open();
        }
    }
    void setRepositories(std::function<void(QList<Repository>&)> edit, P::Done done)
    {
        // The newest list first; it is sent back whole.
        m_c.get(q("/Repositories"), {}, [self = QPointer<PluginsPlace>(this), edit, done](const P::Answer& a) {
            if (!self || !a.ok()) return done(false, a.error);
            QList<Repository> l = parseRepositories(a.json());
            edit(l);
            QJsonArray all;
            for (const Repository& r : std::as_const(l)) all << QJsonObject{{q("Name"), r.name}, {q("Url"), r.url}, {q("Enabled"), r.on}};
            self->m_c.send("POST", q("/Repositories"), {}, QJsonDocument(all).toJson(QJsonDocument::Compact), [self, done](const P::Answer& b) {
                done(b.ok(), b.error);
                if (!self || !b.ok()) return;
                self->m_c.load(P::Repositories);
                self->m_c.load(P::Packages);
            });
        });
    }
    QMenu* repositoryMenu(const QString& url)
    {
        for (const Repository& r : m_c.repositories()) {
            if (r.url != url) continue;
            auto* m = new QMenu(this);
            m->addAction(r.on ? q("Turn &Off") : q("Turn &On"), m, [this, url, on = r.on] {
                setRepositories([url, on](QList<Repository>& l) { for (Repository& x : l) if (x.url == url) x.on = !on; }, told({}));
            });
            m->addAction(q("&Copy Address"), m, [url] { QApplication::clipboard()->setText(url); });
            m->addSeparator();
            m->addAction(q("&Remove…"), m, [this, r] {
                sure(QStringLiteral("Remove %1").arg(r.name), q("Its plugins go away from the catalog. The ones that are installed stay, but get no updates any more."), q("Remove"),
                     [this, url = r.url](P::Done done) { setRepositories([url](QList<Repository>& l) { l.removeIf([&url](const Repository& x) { return x.url == url; }); }, done); });
            });
            return m;
        }
        return nullptr;
    }
    void addRepository()
    {
        AskDialog* d = ask(q("Add a List of Plugins"), q("Add"));
        auto* form = new QFormLayout;
        auto *name = new QLineEdit, *url = new QLineEdit;
        url->setPlaceholderText(q("https://example.com/manifest.json"));
        form->addRow(q("Name"), name);
        form->addRow(q("Address"), url);
        d->body()->addLayout(form);
        d->say(q("A plugin runs inside Jellyfin and can do whatever Jellyfin can: add only lists you trust."), true);
        const auto check = [=] {
            const QUrl u(url->text().trimmed(), QUrl::StrictMode);
            const bool good = u.isValid() && (u.scheme() == QLatin1String("https") || u.scheme() == QLatin1String("http")) && !u.host().isEmpty();
            d->setReady(!name->text().trimmed().isEmpty() && good, name->text().trimmed().isEmpty() ? q("Type a name first.") : q("The address begins with https:// and ends with .json."));
        };
        connect(name, &QLineEdit::textChanged, d, check);
        connect(url, &QLineEdit::textChanged, d, check);
        check();
        d->setWork([this, name, url](P::Done done) {
            setRepositories([n = name->text().trimmed(), u = url->text().trimmed()](QList<Repository>& l) {
                l.removeIf([&u](const Repository& x) { return x.url == u; });
                l << Repository{n, u, true};
            }, done);
        });
        d->open();
        name->setFocus();
    }
    List *m_list = nullptr, *m_from = nullptr, *m_catalog = nullptr;
    bool m_asked = false;
};

// ---------------------------------------------------------------------------------------------------------------
// API keys

class KeysPlace : public JellyPlace {
public:
    KeysPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_keys"), {{P::Keys, 0}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("keys"), .name = q("API Keys"), .usual = QRect(0, 0, 8, 12), .least = QSize(5, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_keys"), .headers = {q("App"), q("Key"), q("Made"), QString(), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Text, RowKind::Button, RowKind::Menu}, .columns = {.widths = {220, 130, 150, 80, 44}, .sortColumn = 2, .sortOrder = Qt::DescendingOrder, .least = {0, 0, 0, 0, 44}}});
            m_list->menuFor = [this](const QString& id) {
                auto* m = new QMenu(this);
                m->addAction(q("&Copy the Key"), m, [this, id] { copy(id); });
                m->addSeparator();
                m->addAction(q("&Revoke…"), m, [this, id] { m_list->remove(id); });
                return m;
            };
            m_list->remove = [this](const QString& id) {
                QString app = q("the app");
                for (const Key& k : m_c.keys())
                    if (k.key == id) app = k.app;
                sure(QStringLiteral("Revoke the Key of %1").arg(app), QStringLiteral("Whatever uses the key that ends with %1 can't reach Jellyfin any more, until it gets a new one.").arg(id.right(4)), q("Revoke Key"),
                     [this, id](P::Done done) { m_c.change("DELETE", q("/Auth/Keys/") + path(id), {}, {}, {P::Keys}, done); });
            };
            connect(m_list, &List::clicked, this, [this](const QString& id, int column) { if (column == 3) copy(id); });
        }, .link = q("New Key…"), .linked = [this] {
            AskDialog* d = tsdialogs::line(q("New API Key"), q("For Which App"), q("Sonarr"), q("Make Key"), [](const QString& t) { return t.trimmed().isEmpty() ? q("Type the app's name first.") : QString(); },
                                           [this](const QString& t, P::Done done) {
                                               m_c.change("POST", q("/Auth/Keys"), {{q("app"), t.trimmed()}}, {}, {P::Keys}, [self = QPointer<KeysPlace>(this), t, done](bool ok, const QString& why) {
                                                   done(ok, why);
                                                   if (!self || !ok) return;
                                                   self->m_had.clear();
                                                   for (const Key& k : self->m_c.keys()) self->m_had << k.key;
                                                   self->m_new = true;
                                                   emit self->said(QStringLiteral("The key for %1 is made. Copy takes it to the other program.").arg(t.trimmed()), false);
                                               });
                                           }, window());
            d->setBusyText(q("Asking Jellyfin…"));
            d->open();
        }, .low = 5});
        m_board->add(Kind{.id = q("about"), .name = q("What They Are For"), .usual = QRect(8, 0, 4, 5), .least = QSize(3, 2), .fill = [](QVBoxLayout* l) {
            QVBoxLayout* v = inside(l);
            v->addWidget(text(q("Other programs use Jellyfin with a key instead of a name and a password: Sonarr and Radarr, to say that something new is there, or a home automation.")));
            v->addWidget(text(q("A key can do everything an administrator can. Give each program its own, so that one can be revoked without the others."), "muted"));
            v->addStretch(1);
        }});
        start();
    }
    void refill() override
    {
        if (!m_list) return;
        QList<QList<QStandardItem*>> rows;
        for (const Key& k : m_c.keys()) rows << (List::row(k.key, k.app, {}, {}, {}) << List::cell(k.key.left(4) + q("…") + k.key.right(4)) << List::cell(day(k.made), k.made.toSecsSinceEpoch()) << List::cell(q("Copy")) << List::dots());
        m_list->put(rows, m_c.has(P::Keys) ? q("There is no key yet. New Key makes one.") : m_c.problemOf(P::Keys));
        for (const Key& k : m_c.keys()) {
            if (!m_new || m_had.contains(k.key)) continue;
            m_list->choose(k.key);                                // the one just made
            m_new = false;
        }
    }

private:
    void copy(const QString& key)
    {
        QApplication::clipboard()->setText(key);
        emit said(q("The key is copied."), false);
    }
    List* m_list = nullptr;
    QStringList m_had;                                            // the keys before a new one was made
    bool m_new = false;
};

// ---------------------------------------------------------------------------------------------------------------
// Backups

class BackupsPlace : public JellyPlace {
public:
    BackupsPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_backups"), {{P::Backups, 0}, {P::Storage, 0}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("backups"), .name = q("Backups"), .usual = QRect(0, 0, 8, 12), .least = QSize(5, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_backups"), .headers = {q("Made"), q("Jellyfin"), q("Holds"), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Text, RowKind::Button}, .columns = {.widths = {260, 90, 240, 110}, .sortColumn = 0, .sortOrder = Qt::DescendingOrder, .least = {0, 0, 110, 0}}});
            connect(m_list, &List::clicked, this, [this](const QString& id, int column) { if (column == 3) restore(id); });
        }, .low = 4});
        m_board->add(Kind{.id = q("make"), .name = q("Make a Backup"), .usual = QRect(8, 0, 4, 6), .least = QSize(3, 4), .fill = [this](QVBoxLayout* l) {
            QVBoxLayout* v = inside(l);
            v->addWidget(text(q("Jellyfin's settings, its users and what everybody has watched. Your media isn't in it."), "muted"));
            auto* always = new QCheckBox(q("Settings and Users"));
            always->setChecked(true);
            may(always, q("They are always in it."));
            v->addWidget(always);
            for (const auto& [key, name, tip] : std::initializer_list<std::tuple<const char*, const char*, const char*>>{{"Metadata", "Pictures and Facts", "Without them Jellyfin fetches them again after restoring."}, {"Subtitles", "Subtitles It Took Out", ""}, {"Trickplay", "Pictures Over the Time Bar", "These can be large."}}) {
                auto* b = new QCheckBox(q(name));
                b->setToolTip(q(tip));
                b->setProperty("key", q(key));
                v->addWidget(b);
                m_what << b;
            }
            auto* row = new QHBoxLayout;
            m_make = button(row, q("Back Up Now"), [this] { make(); }, "primary");
            row->addStretch(1);
            v->addLayout(row);
            m_said = text({}, "muted");
            v->addWidget(m_said);
            v->addStretch(1);
        }, .low = 6});
        start();
    }
    void refill() override
    {
        if (m_list) {
            QList<QList<QStandardItem*>> rows;
            for (const Backup& b : m_c.backups()) {
                QList<QStandardItem*> r = List::row(b.path, day(b.made), {}, b.path.section(QRegularExpression(q("[/\\\\]")), -1));
                r.first()->setToolTip(b.path);
                r.first()->setData(b.made.toSecsSinceEpoch(), pagetable::kSortRole);
                rows << (r << List::cell(b.version) << List::cell(b.holds.join(q(", "))) << List::cell(q("Restore…")));
            }
            m_list->put(rows, m_c.has(P::Backups) ? q("There is no backup yet.") : m_c.problemOf(P::Backups));
        }
        if (m_make && !m_busy) may(m_make, m_c.atLeast(10, 11) ? QString() : q("This needs Jellyfin 10.11 or newer."));
    }

private:
    void make()
    {
        QJsonObject o{{q("Database"), true}};
        for (const QCheckBox* b : std::as_const(m_what)) o[b->property("key").toString()] = b->isChecked();
        m_busy = true;
        may(m_make, q("It is being made right now."));
        m_said->setText(q("Jellyfin is making the backup. With pictures it can take several minutes."));
        toned({});
        m_c.send("POST", q("/Backup/Create"), {}, QJsonDocument(o).toJson(QJsonDocument::Compact), [self = QPointer<BackupsPlace>(this)](const P::Answer& a) {
            if (!self) return;
            self->m_busy = false;
            self->m_said->setText(a.ok() ? q("The backup is made.") : self->whyNot(a));
            self->toned(a.ok() ? q("ok") : q("err"));
            may(self->m_make, {});
            self->m_c.load(P::Backups);
        }, 30 * 60 * 1000);
    }
    void toned(const QString& tone)
    {
        m_said->setObjectName(tone.isEmpty() ? q("muted") : QString());
        m_said->setProperty("tone", tone);
        m_said->style()->unpolish(m_said);
        m_said->style()->polish(m_said);
    }
    // Jellyfin only says that something went wrong; the usual reason is that it wants 5 GB free where it keeps its own files.
    QString whyNot(const P::Answer& a) const
    {
        if (a.status < 500) return a.error;
        for (const Drive& d : m_c.storage())
            if (d.holds.contains(q("Jellyfin's Own Files")) && d.free < 5LL * 1024 * 1024 * 1024)
                return QStringLiteral("Jellyfin couldn't make the backup: it wants 5 GB of free room where it keeps its own files, and there are %1.").arg(core::fmt::size(d.free));
        return q("Jellyfin couldn't make the backup. The newest file under Logs says why.");
    }
    void restore(const QString& id)
    {
        for (const Backup& b : m_c.backups())
            if (b.path == id)
                sure(q("Restore a Backup"), QStringLiteral("Jellyfin restarts and is again as it was on %1. What changed since then is lost: new users, settings, and what everybody has watched.\n\nYour media stays as it is.").arg(day(b.made)), q("Restore"),
                     [this, name = b.path.section(QRegularExpression(q("[/\\\\]")), -1)](P::Done done) { m_c.change("POST", q("/Backup/Restore"), {}, QJsonObject{{q("ArchiveFileName"), name}}, {}, done); });
    }
    List* m_list = nullptr;
    QList<QCheckBox*> m_what;
    QPushButton* m_make = nullptr;
    QLabel* m_said = nullptr;
    bool m_busy = false;
};

// ---------------------------------------------------------------------------------------------------------------
// Logs

class LogsPlace : public JellyPlace {
public:
    LogsPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_logs"), {{P::Logs, 60}})
    {
        m_board->grid()->setRowHeights(42, 72);
        m_board->add(Kind{.id = q("files"), .name = q("Logs"), .usual = QRect(0, 0, 4, 12), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
            m_list = list(l, {.key = q("jellyfin_logs"), .headers = {q("Name"), q("Changed")}, .kinds = {RowKind::Name, RowKind::Text}, .columns = {.widths = {220, 110}, .fillMin = 120, .sortColumn = 1, .sortOrder = Qt::DescendingOrder, .least = {0, 0}}});
            connect(m_list, &List::chosenChanged, this, [this] { read(); });
            connect(m_list, &List::clicked, this, [this] { reveal(q("log")); });
        }, .low = 4});
        m_board->add(Kind{.id = q("log"), .name = q("Contents"), .usual = QRect(4, 0, 8, 12), .least = QSize(4, 3), .fill = [this](QVBoxLayout* l) {
            auto* row = new WrapRow(8);
            m_only = new QLineEdit;
            m_only->setPlaceholderText(q("Only Lines With"));
            m_only->setClearButtonEnabled(true);
            m_only->setMinimumWidth(180);
            m_which = new QComboBox;
            m_which->addItem(q("Everything"), q("all"));
            m_which->addItem(q("Warnings and Errors"), q("bad"));
            row->addWidget(m_only);
            row->addWidget(m_which);
            button(row, q("Refresh"), [this] { read(); });
            m_copy = button(row, q("Copy"), [this] {
                QApplication::clipboard()->setText(m_text->toPlainText());
                emit said(q("What is shown is copied."), false);
            }, "", q("What is shown."));
            l->addLayout(row);
            m_text = new QPlainTextEdit;
            m_text->setReadOnly(true);
            m_text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
            m_text->setMinimumHeight(60);
            l->addWidget(m_text, 1);
            connect(m_only, &QLineEdit::textChanged, this, [this] { showLines(); });
            connect(m_which, &QComboBox::activated, this, [this] { showLines(); });
            read();
        }, .low = 8});
        start();
    }
    void refill() override
    {
        if (!m_list) return;
        QList<QList<QStandardItem*>> rows;
        for (const LogFile& f : m_c.logs()) {
            QList<QStandardItem*> r = List::row(f.name, f.name, {}, core::fmt::size(f.size));
            rows << (r << List::cell(ago(f.changed, now()), f.changed.toSecsSinceEpoch()));
            r.first()->setToolTip(QStringLiteral("%1\n%2").arg(f.name, day(f.changed)));
        }
        m_list->put(rows, m_c.has(P::Logs) ? q("There is no log.") : m_c.problemOf(P::Logs));
        if (!m_list->chosen().isEmpty() || m_c.logs().isEmpty()) return;
        // Jellyfin's own newest one, not that of a converted video.
        for (const LogFile& f : m_c.logs())
            if (f.name.startsWith(QLatin1String("log_"))) return m_list->choose(f.name);
        m_list->choose(m_c.logs().first().name);
    }
    bool focusSearch() override
    {
        if (m_only) m_only->setFocus();
        return m_only;
    }

private:
    void read()
    {
        const QString name = m_list ? m_list->chosen() : m_c.logs().isEmpty() ? QString() : m_c.logs().first().name;
        if (!m_text || name.isEmpty()) return;
        if (name != m_name) m_text->setPlainText(q("Asking Jellyfin…"));
        m_name = name;
        m_c.get(q("/System/Logs/Log"), {{q("name"), name}}, [self = QPointer<LogsPlace>(this), name](const P::Answer& a) {
            if (!self || self->m_name != name) return;
            self->m_lines = a.ok() ? QString::fromUtf8(a.body).split(QLatin1Char('\n')) : QStringList{a.error};
            while (!self->m_lines.isEmpty() && self->m_lines.last().trimmed().isEmpty()) self->m_lines.removeLast();
            self->showLines();
        }, 60000);
    }
    void showLines()
    {
        if (!m_text) return;
        static const QRegularExpression head(q("^\\[[^\\]]+\\] \\[(\\w+)\\]"));
        const bool bad = m_which->currentData() == QLatin1String("bad");
        const QString only = m_only->text().trimmed();
        QStringList l;
        bool in = true;                                           // the lines under a heading ("   at System...") belong to it
        for (const QString& line : std::as_const(m_lines)) {
            if (bad)
                if (const auto m = head.match(line); m.hasMatch()) in = m.capturedView(1) == QLatin1String("WRN") || m.capturedView(1) == QLatin1String("ERR") || m.capturedView(1) == QLatin1String("FTL");
            if (in && (only.isEmpty() || line.contains(only, Qt::CaseInsensitive))) l << line;
        }
        constexpr int most = 5000;
        const qsizetype all = l.size();
        if (all > most) l = QStringList{QStringLiteral("(%1 earlier lines aren't shown)").arg(core::fmt::count(all - most))} + l.mid(all - most);
        // (said in the box's own grey, not as if it were a line of the log)
        m_text->setPlaceholderText(!only.isEmpty() ? QStringLiteral("Nothing %1 has “%2”.").arg(bad ? q("among the warnings and errors") : q("in this log"), only) : bad ? q("No warnings and no errors.") : q("The log is empty."));
        may(m_copy, l.isEmpty() ? q("There is nothing to copy.") : QString(), q("What is shown."));
        const bool end = m_text->verticalScrollBar()->value() >= m_text->verticalScrollBar()->maximum() - 2 || m_text->blockCount() < 3;
        const int at = m_text->verticalScrollBar()->value();
        m_text->setPlainText(l.join(QLatin1Char('\n')));
        m_text->verticalScrollBar()->setValue(end ? m_text->verticalScrollBar()->maximum() : at);
    }
    List* m_list = nullptr;
    QLineEdit* m_only = nullptr;
    QComboBox* m_which = nullptr;
    QPlainTextEdit* m_text = nullptr;
    QPushButton* m_copy = nullptr;
    QStringList m_lines;
    QString m_name;
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------

namespace jellyadmin {

QList<Entry> entries()
{
    return {{q("dashboard"), q("Dashboard"), q("overview")}, {q("statistics"), q("Watch Statistics"), q("chart")}, {q("users"), q("Users"), q("person")},      {q("libraries"), q("Libraries"), q("folder")}, {q("playback"), q("Playback"), q("play")}, {q("devices"), q("Devices"), q("device")},
            {q("activity"), q("Activity"), q("activity")},   {q("tasks"), q("Tasks"), q("tasks")},       {q("plugins"), q("Plugins"), q("plug")},       {q("network"), q("Network"), q("network")}, {q("keys"), q("API Keys"), q("key")},
            {q("backups"), q("Backups"), q("save")},         {q("logs"), q("Logs"), q("text")},          {q("settings"), q("Settings"), q("settings")}};
}

JellyPlace* make(const QString& id, JellyfinClient& c, Settings& s, JellyActions& a)
{
    if (id == QLatin1String("dashboard")) return new DashboardPlace(c, s, a);
    if (id == QLatin1String("statistics")) return new StatsPlace(c, s, a);
    if (id == QLatin1String("users")) return new UsersPlace(c, s, a);
    if (id == QLatin1String("libraries")) return new LibrariesPlace(c, s, a);
    if (id == QLatin1String("playback")) return new PlaybackPlace(c, s, a);
    if (id == QLatin1String("devices")) return new DevicesPlace(c, s, a);
    if (id == QLatin1String("activity")) return new ActivityPlace(c, s, a);
    if (id == QLatin1String("tasks")) return new TasksPlace(c, s, a);
    if (id == QLatin1String("plugins")) return new PluginsPlace(c, s, a);
    if (id == QLatin1String("network")) return new NetworkPlace(c, s, a);
    if (id == QLatin1String("keys")) return new KeysPlace(c, s, a);
    if (id == QLatin1String("backups")) return new BackupsPlace(c, s, a);
    if (id == QLatin1String("logs")) return new LogsPlace(c, s, a);
    if (id == QLatin1String("settings")) return new SettingsPlace(c, s, a);
    return nullptr;
}

}  // namespace jellyadmin
