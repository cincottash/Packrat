#include "LibraryCheckPage.h"

#include "CardSnap.h"
#include "AppData.h"
#include "ConvertJobs.h"
#include "Dashboard.h"
#include "DashParts.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "LibraryCheckConvert.h"
#include "LibraryCheckParts.h"
#include "LibraryCheckSample.h"
#include "LibraryCheckSubtitles.h"
#include "MenuHelp.h"
#include "Notice.h"
#include "PathCombo.h"
#include "Player.h"
#include "ReadOnly.h"
#include "RepeatDialog.h"
#include "ScrollArea.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "WrapRow.h"
#include "core/Duplicates.h"
#include "core/Format.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QKeySequence>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPalette>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <utility>

using namespace core::check;
using namespace librarycheck;

namespace {
// “Season 5” or “1 episode”: one thing stays, several stay.
bool isOne(const QString& left)
{
    static const QRegularExpression one(QStringLiteral("^(Season \\d+|1 episode)$"));
    return one.match(left).hasMatch();
}


QString q(const char* s) { return QString::fromUtf8(s); }

void setTone(QWidget* l, const QString& tone, const QString& name)
{
    if (l->property("tone").toString() == tone && l->objectName() == name) return;
    l->setProperty("tone", tone);
    l->setObjectName(name);
    l->style()->unpolish(l);
    l->style()->polish(l);
}

constexpr int kUsualLanguages = 10;            // the other ones are in a menu of their own

// "today at 9:14 AM", "yesterday at 9:14 AM", "on Dec 6"
QString checkedWhen(const QDateTime& t)
{
    const QDate today = QDate::currentDate();
    const QString time = QLocale().toString(t.time(), QLocale::ShortFormat);
    if (t.date() == today) return QStringLiteral("today at %1").arg(time);
    if (t.date() == today.addDays(-1)) return QStringLiteral("yesterday at %1").arg(time);
    return QStringLiteral("on %1").arg(core::fmt::when(t));
}

// "2 films": movies, shows, episodes or a mix of them.
QString whatOf(const QList<Finding>& l, const QString& otherwise)
{
    const auto all = [&l](const char* type) { return !l.isEmpty() && std::all_of(l.cbegin(), l.cend(), [type](const Finding& f) { return f.itemType == QLatin1String(type); }); };
    const bool one = l.size() == 1;
    if (all("Movie")) return one ? q("film") : q("films");
    if (all("Series")) return one ? q("show") : q("shows");
    if (all("Episode")) return one ? q("episode") : q("episodes");
    return otherwise;
}

constexpr qsizetype kNames = 200;                                        // more never fit on a card

QString more(qsizetype n, const QString& one, const QString& many) { return n == 1 ? QStringLiteral("and 1 more%1").arg(one) : QStringLiteral("and %1 more%2").arg(core::fmt::count(n), many); }

// "6 half downloads, 11 samples / and 6 empty folders": how many of each sort, the way the sorts are named in the list.
QList<CardText::Row> counted(const QList<QPair<QString, int>>& sorts, const std::function<QString(const QString&, int)>& say)
{
    QStringList l;
    for (const auto& [name, n] : sorts)
        if (n > 0) l << say(name, n);
    if (l.isEmpty()) return {};
    if (l.size() == 1) return {{l.first(), {}}};
    const QString last = q("and ") + l.takeLast();
    if (l.size() <= 2) return {{l.join(q(", ")), {}}, {last, {}}};
    return {{l.mid(0, 2).join(q(", ")) + QLatin1Char(','), {}}, {l.mid(2).join(q(", ")), QLatin1Char(' ') + last}};
}

const char* mainWords(Kind k)
{
    switch (k) {
    case Kind::Names: return "Rename…";
    case Kind::Facts: return "Look Up Again…";
    case Kind::Twice: return "Compare…";
    case Kind::LeftOver: return "Move to Trash…";
    case Kind::Episodes: return "Search Torrents…";
    case Kind::Subtitles: return "Find Subtitles…";
    case Kind::Heavy: return "Convert…";
    }
    return nullptr;
}

// Converting doesn't help there: pictures don't become text.
bool onlyPictures(const Finding& f) { return f.kind == Kind::Heavy && f.what.startsWith(QLatin1String("Subtitles")); }

QString torrentsNote(const Finding& f)
{
    const QList<int> gone = numbersIn(f.missing);
    return gone.size() == 1 ? QStringLiteral("Opens the Torrents page with “%1” filled in. Nothing is downloaded automatically.").arg(searchWords(f, gone.first()))
                            : q("Opens the Torrents page with the name of the chosen episode filled in. Nothing is downloaded automatically.");
}

// Nothing of a kind was found: said as something good.
QString fineText(Kind k)
{
    switch (k) {
    case Kind::Names: return q("Every name says which film or episode it is.");
    case Kind::Facts: return q("Everything has its picture and its text.");
    case Kind::Episodes: return q("No season has a gap.");
    case Kind::Twice: return q("Every film and show is here once.");
    case Kind::LeftOver: return q("Nothing was left behind.");
    case Kind::Subtitles: return q("Everything has the subtitles that were looked for.");
    case Kind::Heavy: return q("Most devices can play everything as it is.");
    }
    return {};
}

}  // namespace

LibraryCheckPage::LibraryCheckPage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_conn(new SshConnection(this)), m_checker(new LibraryChecker(s, m_conn, this)), m_converts(new ConvertJobs(m_conn, this))
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* body = new QWidget;
    auto* b = new QVBoxLayout(body);
    gaps::page(b);
    v->addWidget(body, 1);

    // The server, and the last check
    m_top = new QFrame;
    m_top->setObjectName(q("card"));
    m_topRow = new QHBoxLayout(m_top);
    m_topRow->setContentsMargins(14, 9, 10, 9);
    m_topRow->setSpacing(8);
    m_dot = new QLabel(QStringLiteral("●"));
    m_state = new QLabel;
    m_state->setObjectName(q("value"));
    m_facts = new PartsLine;
    m_done = new QPushButton(q("Done"));
    m_done->setObjectName(q("primary"));
    m_done->setToolTip(q("Puts the list of cards away. The cards stay as they are now."));
    m_done->hide();
    m_servers = new PathCombo(18);
    m_servers->setAccessibleName(q("Server"));
    m_topRow->addWidget(m_dot);
    m_topRow->addWidget(m_state);
    m_topRow->addWidget(m_facts, 1);
    m_topRow->addWidget(m_done);
    m_topRow->addWidget(m_servers);
    b->addWidget(m_top);
    connect(m_done, &QPushButton::clicked, this, [this] { m_cards->setCustomizing(false); });
    connect(m_servers, &QComboBox::activated, this, [this] {
        useServer(m_servers->currentData().toString());
    });

    // Back, and where in the page this is
    m_way = new QWidget;
    m_wayRow = new QHBoxLayout(m_way);
    m_wayRow->setContentsMargins(0, 0, 0, 0);
    m_wayRow->setSpacing(4);
    m_back = new QToolButton;                                    // (as on the Jellyfin page and in the player)
    m_back->setObjectName(q("crumb"));
    m_back->setText(q("Back"));
    m_back->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_back->setIconSize(QSize(16, 16));
    m_back->setCursor(Qt::PointingHandCursor);
    m_wayHome = new QToolButton;
    m_wayHome->setObjectName(q("crumb"));
    m_wayHome->setProperty("arrow", true);                       // (muted: only the last one is where this is)
    m_wayHome->setText(title());
    m_wayHome->setToolTip(q("Back to the cards."));
    m_wayArrow = new QLabel(QStringLiteral("›"));
    m_wayArrow->setObjectName(q("muted"));
    m_wayText = new QLabel;
    m_wayText->setObjectName(q("value"));
    m_wayRow->addWidget(m_back);
    m_wayRow->addSpacing(8);
    m_wayRow->addWidget(m_wayHome);
    m_wayRow->addWidget(m_wayArrow);
    m_wayRow->addSpacing(4);
    m_wayRow->addWidget(m_wayText);
    m_wayRow->addStretch(1);
    b->addWidget(m_way);
    connect(m_back, &QToolButton::clicked, this, [this] {
        if (m_place == Compare && !m_fromCards) openList(int(Kind::Twice));
        else openCards();
    });
    connect(m_wayHome, &QToolButton::clicked, this, &LibraryCheckPage::openCards);

    // What the last check couldn't look at, and what helps
    m_banner = new QFrame;
    m_banner->setObjectName(q("card"));
    auto* bh = new QHBoxLayout(m_banner);
    bh->setContentsMargins(14, 9, 10, 9);
    bh->setSpacing(12);
    m_bannerText = new QLabel;
    m_bannerText->setWordWrap(true);
    m_bannerText->setTextFormat(Qt::PlainText);
    m_bannerButton = new QPushButton;
    bh->addWidget(m_bannerText, 1);
    bh->addWidget(m_bannerButton);
    b->addWidget(m_banner);
    connect(m_bannerButton, &QPushButton::clicked, this, [this] {
        if (m_bannerDoes == QLatin1String("connect")) connectNow(false);
        else emit pageWanted(m_bannerDoes);
    });

    m_strip = new ConvertStrip(*m_converts);
    b->addWidget(m_strip);
    LineUp::with(this, {m_top, m_banner, m_strip});
    connect(m_strip, &ConvertStrip::wentAway, this, &LibraryCheckPage::showBanner);
    connect(m_strip, &ConvertStrip::problem, this, [this](const QString& text) { fail(text); });
    connect(m_strip, &ConvertStrip::stopWanted, this, &LibraryCheckPage::askStop);
    connect(m_strip, &ConvertStrip::whyWanted, this, [this](const QList<core::convert::State>& l) {
        QList<Line> lines;
        for (const core::convert::State& x : l) lines << Line{x.job.title, {}, {}, core::convert::failText(x), {}, x.job.path + QLatin1Char('\n') + core::convert::failText(x)};
        (new ListDialog(ListDialog::Stayed, q("Not Converted"), q("Close"), q("These files are as they were."), lines, {}, m_s, this))->open();
    });

    m_notice = new Notice;
    b->addWidget(m_notice, 1);

    m_stack = new QStackedWidget;
    b->addWidget(m_stack, 1);

    // The cards: three beside each other, as in the drawing
    m_cards = new Dashboard(s, q("library_check"));
    m_cards->grid()->setRowHeights(94, 126);
    m_cards->grid()->setWidens(true);
    int at = 0;
    for (const Kind k : kinds()) {
        addCard(int(k), QRect(at % 3 * 4, at / 3 * 2, 4, 2));
        ++at;
    }
    addCard(kIgnored, QRect(at % 3 * 4, at / 3 * 2, 4, 2));
    ++at;
    addChoices(QRect(at % 3 * 4, at / 3 * 2, 4, 2));
    m_cards->start();
    m_stack->addWidget(m_cards);
    connect(m_cards, &Dashboard::changed, this, &LibraryCheckPage::saveSettingsSoon);
    connect(m_cards, &Dashboard::customizingChanged, this, [this](bool on) { m_done->setVisible(on); });

    // One kind's list
    m_listBoard = new Dashboard(s, q("library_check_list"));
    m_listBoard->grid()->setRowHeights(34, 160);
    m_listBoard->add({.id = q("list"), .name = q("Files"), .usual = QRect(0, 0, 12, 8), .least = QSize(5, 4), .fill = [this](QVBoxLayout* l) {
        m_listStack = new QStackedWidget;
        l->addWidget(m_listStack, 1);
    }});
    m_listBoard->start();
    m_stack->addWidget(m_listBoard);
    connect(m_listBoard, &Dashboard::changed, this, &LibraryCheckPage::saveSettingsSoon);

    m_compare = new CompareView(s);
    m_stack->addWidget(m_compare);
    connect(m_compare, &CompareView::changed, this, &LibraryCheckPage::showBottom);
    connect(m_compare, &CompareView::settingsChanged, this, &LibraryCheckPage::saveSettingsSoon);
    connect(m_compare, &CompareView::playWanted, this, [this](const Finding& f, int version) {
        core::jelly::Item i;
        i.id = f.versions.value(version).item;
        i.type = q("Movie");
        i.name = f.name;
        i.year = f.year;
        emit playWanted(i);
    });

    auto* bar = new QFrame;
    bar->setObjectName(q("bottomBar"));
    auto* bb = new QHBoxLayout(bar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(10);
    m_bottom = new ElideLabel;
    m_bottom->setObjectName(q("muted"));
    m_progress = new QProgressBar;
    m_progress->setTextVisible(false);
    m_progress->setFixedWidth(180);
    m_progress->setAccessibleName(q("Progress"));
    m_stop = new QPushButton(q("Stop"));
    m_files = new QPushButton(q("Show in Files"));
    m_second = new QPushButton(q("Ignore"));
    m_main = new QPushButton(q("Check Now"));
    m_main->setObjectName(q("primary"));
    bb->addWidget(m_bottom, 1);
    bb->addWidget(m_progress);
    bb->addWidget(m_stop);
    bb->addWidget(m_files);
    bb->addWidget(m_second);
    bb->addWidget(m_main);
    v->addWidget(bar);
    connect(m_stop, &QPushButton::clicked, m_checker, &LibraryChecker::stop);
    connect(m_files, &QPushButton::clicked, this, [this] {
        const Findings l = chosen();
        if (m_list == int(Kind::Twice)) openCompare(l.isEmpty() ? QString() : l.first().id);
        else if (!l.isEmpty()) emit fileWanted(m_checker->server(), l.first().path);
    });
    connect(m_second, &QPushButton::clicked, this, [this] {
        if (m_place == Compare) {
            if (const Finding* f = m_compare->film()) ignore({*f});
        } else if (m_place == List && m_list == kIgnored) {
            stopIgnoring(chosen());
        } else {
            ignore(chosen());
        }
    });
    connect(m_main, &QPushButton::clicked, this, &LibraryCheckPage::doMain);

    m_menu = new QMenu(q("Library &Check"), this);
    m_menu->addAction(q("&Check Now"), this, &LibraryCheckPage::checkNow)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addAction(q("&Stop"), m_checker, &LibraryChecker::stop);
    QAction* undoing = m_menu->addAction(q("&Undo"), this, &LibraryCheckPage::undo);
    undoing->setShortcut(QKeySequence::Undo);
    undoing->setProperty("undo", true);                       // (Edit > Undo is this one)
    m_menu->addSeparator();
    m_menu->addAction(q("&Back"), m_back, &QToolButton::click)->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    m_menu->addAction(q("C&ustomize Cards"), this, [this] {
        openCards();
        m_cards->setCustomizing(!m_cards->customizing());
    });
    m_menu->addSeparator();
    m_menu->addAction(q("C&onnect"), this, [this] { connectNow(false); });
    m_menu->addAction(q("&Disconnect"), this, &LibraryCheckPage::disconnectNow);
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        const bool busy = m_checker->isBusy() || m_connecting;
        menus::setAvailable(a.at(0), !busy && m_place == Cards && m_main->isEnabled(), busy ? q("Something is still being done.") : m_place != Cards ? q("Go back to the cards first.") : m_main->toolTip());
        menus::setAvailable(a.at(1), m_checker->isBusy(), q("Nothing is being done now."));
        a.at(2)->setText(m_undo ? QStringLiteral("&Undo %1").arg(m_undoWhat) : q("&Undo"));
        menus::setAvailable(a.at(2), m_undo && !busy, busy ? q("Something is still being done.") : q("Nothing to undo."));
        menus::setAvailable(a.at(4), m_place != Cards, q("The cards are shown already."));
        a.at(5)->setText(m_cards->customizing() ? q("Done C&ustomizing") : q("C&ustomize Cards"));
        menus::setAvailable(a.at(7), server() && !m_connectedHere && !m_connecting, !server() ? q("Add a server on the Files page first.") : q("Already connected."));
        menus::setAvailable(a.at(8), m_connectedHere && !busy, busy ? q("Something is still being done.") : q("Not connected."));
    });
    connect(m_menu, &QMenu::aboutToHide, this, [this] { m_menu->actions().at(2)->setText(q("&Undo")); });
    menus::releaseOnHide(m_menu);

    connect(m_checker, &LibraryChecker::changed, this, [this] {
        fillLibraries();
        fillList();
        m_compare->setFilms(m_checker->found(Kind::Twice));
        showAll();
        emit badgeChanged();
        emit statusChanged();
    });
    connect(m_checker, &LibraryChecker::progress, this, [this] {
        showTop();
        showBottom();
        emit statusChanged();
        if (m_checker->work() != LibraryChecker::Checking) return;
        Jobs::Job j;
        j.id = q("check/") + m_checker->server();
        j.page = key();
        j.icon = q("check");
        j.title = title();
        j.detail = m_checker->doing();
        if (j.detail.endsWith(QChar(0x2026))) j.detail.chop(1);
        j.share = m_checker->share();
        j.stop = [this] { m_checker->stop(); };
        j.stopTip = q("Stop. What the last check found stays.");
        j.again = [this, name = m_checker->server()] {
            emit Jobs::it()->wanted(key(), QString(), QString());
            if (server() && server()->name == name) checkNow();      // (another one is chosen now: the page is there to choose)
        };
        Jobs::it()->set(this, j);
    });
    connect(m_checker, &LibraryChecker::checked, this, [this](bool ok, const QString& text) {
        const QString job = q("check/") + m_checker->server();
        const int found = m_checker->attention();
        if (ok) Jobs::it()->done(job, found == 0 ? q("Nothing needs attention") : found == 1 ? q("1 thing needs attention") : QStringLiteral("%1 things need attention").arg(core::fmt::count(found)), q("The library is checked"));
        else if (text.isEmpty()) Jobs::it()->drop(job);
        else Jobs::it()->failed(job, text, q("The library couldn't be checked"));
        sayWrong(text);
        noteLost(text);
        if (ok) {
            m_asChecked = true;
            m_undo = {};                                                 // (what is in the Trash can be put back on the Files page)
        }
        if (ok && !m_quiet) {
            const int n = m_checker->attention();
            tell(n == 0 ? q("Checked. Nothing needs attention.") : QStringLiteral("Checked. %1").arg(n == 1 ? q("1 thing needs attention.") : QStringLiteral("%1 things need attention.").arg(core::fmt::count(n))), q("ok"));
        } else if (!text.isEmpty() && !m_quiet) {
            fail(text);
        } else if (!ok && text.isEmpty()) {
            tell(m_checker->isChecked() ? q("The check was stopped. What the last one found is still shown.") : q("The check was stopped."));
        }
        m_quiet = false;
        showAll();
    });
    connect(m_converts, &ConvertJobs::changed, this, [this] {
        QStringList taken;
        const core::convert::State* now = m_converts->current();
        for (const core::convert::State& x : m_converts->jobs())
            if (!x.over()) taken << (x.step == core::convert::Step::Ready ? QStringLiteral("=") : &x == now ? QStringLiteral("+") : QStringLiteral("-")) + x.job.path;
        if (taken != m_taken) {                                          // (not at every look: the list is filled anew)
            m_taken = taken;
            fillList();
            showCard(int(Kind::Heavy));
            showBottom();
        }
        tellConverts();
        emit statusChanged();
    });
    connect(m_converts, &ConvertJobs::ended, this, &LibraryCheckPage::convertsEnded);
    m_wrongGoes.setSingleShot(true);
    connect(&m_wrongGoes, &QTimer::timeout, this, [this] {
        if (!isVisible()) return m_wrongGoes.start(2000);                // (nobody has seen it yet)
        m_wrong.clear();
        showBottom();
    });
    m_checker->setConverting([this](const QStringList& paths) { return m_converts->whyHeld(paths); });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] {
        m_strip->refresh();
        showAll();
    });
    ReadOnly::all().addWork(this, [this](const QString& name) {
        const LibraryChecker::Work w = m_checker->work();
        const bool changes = w == LibraryChecker::Trashing || w == LibraryChecker::Restoring || w == LibraryChecker::Renaming || w == LibraryChecker::RenamingBack || w == LibraryChecker::Fetching;
        if (changes && m_checker->server() == name) return m_checker->doing();
        const core::convert::State* x = m_converts->server() == name ? m_converts->current() : nullptr;
        return x ? QStringLiteral("Converting %1").arg(x->job.title) : QString();
    });
    connect(&SignIns::all(), &SignIns::worked, this, [this](const QString& name) {
        if (!server() || server()->name != name || !m_asksSecret || m_connecting || m_sample) return;
        m_asksSecret = false;
        m_error.clear();
        if (isVisible()) connectNow(true);
        else showAll();
    });
    // Every day, every week, on a custom schedule: looked at now and then while the app is open.
    m_dueTimer.setInterval(2 * 60 * 1000);
    connect(&m_dueTimer, &QTimer::timeout, this, &LibraryCheckPage::checkIfDue);
    m_dueTimer.start();
    applyLook();
    serversChanged();
    showPlace();
}

LibraryCheckPage::~LibraryCheckPage()
{
    m_checker->disconnect(this);
    m_converts->disconnect(this);
    m_converts->disconnect(m_strip);
    m_converts->close();
    m_checker->stop();
    m_conn->stop();
    m_conn->cut();
}

void LibraryCheckPage::setJellyfin(JellyfinClient* c)
{
    m_jelly = c;
    m_checker->setJellyfin(c);
    m_converts->setJellyfin(c);
    m_compare->setJellyfin(c);
    if (!c) return;
    connect(c, &JellyfinClient::stateChanged, this, [this] {
        fillLibraries();
        showAll();
    });
    showAll();
}

// ---------------------------------------------------------------------------------------------------------------
// The cards

void LibraryCheckPage::addCard(int list, const QRect& usual)
{
    m_cards->add({.id = listKey(list), .name = listTitle(list), .usual = usual, .least = QSize(3, 2), .fill = [this, list](QVBoxLayout* l) {
        Card c;
        c.number = new dash::Number;
        c.number->setFixedHeight(38);
        c.text = new CardText;
        l->addWidget(c.number);
        l->addSpacing(2);
        if (list == int(Kind::Episodes)) {
            c.one = new QWidget;
            auto* h = new QHBoxLayout(c.one);
            h->setContentsMargins(0, 0, 0, 4);
            h->setSpacing(10);
            c.icon = new QLabel;
            c.name = new ElideLabel;
            c.name->setObjectName(q("value"));
            c.about = new ElideLabel;
            c.about->setObjectName(q("muted"));
            auto* two = new QVBoxLayout;
            two->setSpacing(1);
            two->addWidget(c.name);
            two->addWidget(c.about);
            h->addWidget(c.icon);
            h->addLayout(two, 1);
            l->addWidget(c.one);
        }
        l->addWidget(c.text, 1);
        auto* row = new WrapRow(8);
        const char* words = list == kIgnored ? nullptr : mainWords(Kind(list));
        if (words) {
            c.main = new QPushButton(QString::fromUtf8(words));
            row->addWidget(c.main);
            connect(c.main, &QPushButton::clicked, this, [this, list] { cardMain(list); });
        }
        c.show = new QPushButton(q("Show"));
        c.show->setAccessibleName(QStringLiteral("Show %1").arg(listTitle(list)));
        row->addWidget(c.show);
        connect(c.show, &QPushButton::clicked, this, [this, list] { openList(list); });
        l->addLayout(row);
        m_card.insert(list, c);
        showCard(list);
    }, .tip = list == kIgnored ? q("What was ignored. It is neither counted nor offered any more.") : cardAbout(Kind(list))});
}

void LibraryCheckPage::addChoices(const QRect& usual)
{
    m_cards->add({.id = q("choices"), .name = q("What to Check"), .usual = usual, .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
        auto* g = new QGridLayout;
        g->setContentsMargins(0, 2, 0, 0);
        g->setHorizontalSpacing(12);
        g->setVerticalSpacing(8);
        g->setColumnStretch(1, 1);
        const auto row = [g](int at, const QString& name, QWidget* field, const QString& tip) {
            auto* label = new QLabel(name);
            label->setBuddy(field);
            field->setAccessibleName(name);
            field->setToolTip(tip);
            field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            g->addWidget(label, at, 0);
            g->addWidget(field, at, 1);
        };
        m_lookIn = new PathCombo(10);
        row(0, q("Look In"), m_lookIn, q("All of Jellyfin's libraries of films and shows, or one of them."));
        connect(m_lookIn, &QComboBox::activated, this, [this] {
            m_s.checkLookIn = m_lookIn->currentData().toString();
            saveSettingsSoon();
            showBottom();
        });
        auto* menu = new menus::StayOpenMenu;
        auto* others = new menus::StayOpenMenu(menu);
        others->setTitle(q("More Languages"));
        for (const QString& name : core::subtitles::languages()) {
            const bool ticked = m_s.checkLanguages.contains(name);
            QAction* a = (ticked || m_languageTicks.size() < kUsualLanguages ? menu : others)->addAction(name);
            a->setCheckable(true);
            a->setChecked(ticked);
            m_languageTicks << a;
        }
        menu->addMenu(others);
        menu->addSeparator();
        m_foreign = menu->addAction(q("Only Where the Sound Is in Another Language"));
        m_foreign->setCheckable(true);
        m_foreign->setChecked(m_s.checkForeignOnly);
        for (QAction* a : m_languageTicks + QList<QAction*>{m_foreign})
            connect(a, &QAction::toggled, this, [this] {
                m_s.checkLanguages.clear();
                for (const QAction* x : std::as_const(m_languageTicks))
                    if (x->isChecked()) m_s.checkLanguages << x->text();
                m_s.checkForeignOnly = m_foreign->isChecked();
                fillLanguages();
                saveSettingsSoon();
                showBottom();
            });
        m_languages = new TicksCombo(menu);
        row(1, q("Subtitles"), m_languages, q("The languages that every film and episode should have subtitles in. With none ticked, they aren't looked for."));
        m_when = new QComboBox;
        m_when->addItem(q("Manually"), q("hand"));
        m_when->addItem(q("Every Day"), q("day"));
        m_when->addItem(q("Every Week"), q("week"));
        row(2, q("When"), m_when, q("Automatically, a check runs only while Packrat is open. It only reads: nothing is ever changed automatically."));
        auto* custom = new CustomWhen(m_when, q("Packrat checks while it's open; a check that was missed runs at the next start."));
        custom->show(m_s.checkWhen, m_s.checkRepeat);
        connect(custom, &CustomWhen::picked, this, [this](const QString& when, const core::Repeat& r) {
            m_s.checkWhen = when;
            m_s.checkRepeat = r;
            saveSettingsSoon();
        });
        l->addLayout(g);
        l->addStretch(1);
        fillLanguages();
        fillLibraries();
    }, .tip = q("Which library, which subtitles, and when.")});
}

void LibraryCheckPage::fillLanguages()
{
    if (!m_languages) return;
    m_languages->setShown(m_s.checkLanguages.isEmpty() ? q("Not Looked For") : m_s.checkLanguages.size() > 3 ? QStringLiteral("%1 and %2 More").arg(m_s.checkLanguages.first()).arg(m_s.checkLanguages.size() - 1) : m_s.checkLanguages.join(q(", ")));
}

void LibraryCheckPage::fillLibraries()
{
    if (!m_lookIn) return;
    const QSignalBlocker quiet(m_lookIn);
    m_lookIn->clear();
    m_lookIn->addItem(q("All Libraries"), QString());
    for (const Folder& f : m_checker->folders())
        if (m_lookIn->findData(f.name) < 0) m_lookIn->addItem(f.name, f.name);
    if (!m_s.checkLookIn.isEmpty() && m_lookIn->findData(m_s.checkLookIn) < 0) m_lookIn->addItem(m_s.checkLookIn, m_s.checkLookIn);
    m_lookIn->setCurrentIndex(qMax(0, m_lookIn->findData(m_s.checkLookIn)));
}

void LibraryCheckPage::showCard(int list)
{
    const Card c = m_card.value(list);
    if (!c.number) return;
    using Row = CardText::Row;
    const auto set = [&](const QString& big, const QString& small, const QString& tone = {}) { c.number->setNumber(big, small, tone); };
    if (list == kIgnored) {
        const QList<Ignored>& l = m_checker->ignored();
        const bool files = std::all_of(l.cbegin(), l.cend(), [](const Ignored& i) { return i.kind != Kind::Episodes && i.kind != Kind::Facts && i.kind != Kind::Twice; });
        set(core::fmt::count(l.size()), l.isEmpty() ? q("nothing is ignored") : QStringLiteral("%1, not counted any more").arg(files ? (l.size() == 1 ? q("file") : q("files")) : things(list, int(l.size()))));
        if (l.isEmpty()) c.text->setSentence(q("What is ignored in a list is neither counted nor offered any more."));
        else if (l.size() < 3) c.text->setRows({{l.size() == 1 ? l.first().name : l.at(0).name + q(", ") + l.at(1).name, {}}});
        else c.text->setRows({{l.at(0).name + q(", ") + l.at(1).name, {}}, {more(l.size() - 2, {}, {}), {}}});
        QStringList names;
        for (const Ignored& i : l.first(qMin(l.size(), kNames))) names << i.name;
        if (!l.isEmpty()) c.text->setNames(names, l.size(), false);
        c.show->setEnabled(!l.isEmpty());
        c.show->setToolTip(l.isEmpty() ? q("Nothing is ignored.") : QString());
        return;
    }
    const Kind k = Kind(list);
    const Report& r = m_checker->report();
    const bool checked = m_checker->isChecked(), looked = checked && couldLook(k, r);
    const Findings l = m_checker->found(k);
    const int n = m_checker->count(k);
    QString why;                                                         // the buttons are grey
    if (!checked) why = q("Nothing has been checked yet.");
    else if (!looked) why = notLooked(k, r);
    else if (l.isEmpty()) why = q("Nothing was found.");
    c.show->setEnabled(!l.isEmpty());
    c.show->setToolTip(l.isEmpty() ? why : QString());
    if (c.main) {
        const QString no = !l.isEmpty() && k != Kind::Twice && k != Kind::Episodes ? whyNot() : why;     // (copies can be compared everywhere)
        c.main->setEnabled(no.isEmpty());
        c.main->setToolTip(no);
    }
    if (c.one) c.one->setVisible(looked && !l.isEmpty());
    if (!checked) {
        set(QStringLiteral("–"), q("not checked yet"));
        return c.text->setSentence(cardAbout(k));
    }
    if (!looked) {
        set(QStringLiteral("–"), q("not checked"));
        return c.text->setSentence(why);
    }
    if (l.isEmpty()) {
        set(q("0"), things(list, 0));
        return c.text->setSentence(fineText(k));
    }
    const auto two = [&](const QString& a, const QString& b) {           // two names, and how many more there are
        if (l.size() == 1) return QList<Row>{{a, {}}};
        if (l.size() == 2) return QList<Row>{{a, {}}, {b, {}}};
        return QList<Row>{{a, {}}, {b, QLatin1Char(' ') + more(l.size() - 2, {}, {})}};
    };
    QStringList names;                                                   // a show once, however many of its episodes there are
    QSet<QString> shows;
    for (const Finding& f : l) {
        const bool episode = f.itemType == QLatin1String("Episode");
        const QString name = k == Kind::Episodes ? QStringLiteral("%1, %2: %3").arg(f.name, f.what, f.missing) : episode ? f.name.section(q(", Season "), 0, 0) : f.name;
        if (episode && shows.contains(name)) continue;
        if (episode) shows.insert(name);
        names << name;
    }
    const auto pairs = [&] {
        if (names.size() < 3) return QList<Row>{{names.join(q(", ")), {}}};
        if (names.size() <= 4 && k == Kind::Twice) return QList<Row>{{names.mid(0, 2).join(q(", ")), {}}, {names.mid(2).join(q(", ")), {}}};
        // (counted as titles above: the episodes of a show are one name here)
        const bool fewer = names.size() < l.size();
        return QList<Row>{{names.mid(0, 2).join(q(", ")), {}}, {more(names.size() - 2, fewer ? q(" film or show") : QString(), fewer ? q(" films and shows") : QString()), {}}};
    };
    const QString big = core::fmt::count(n);
    // The names below are fewer: "29 titles of 19 films and shows".
    const QString of = shows.isEmpty() || names.size() >= l.size() ? QString() : QStringLiteral(" of ") + core::fmt::countOf(names.size(), q("film or show"), q("films and shows"));
    qint64 size = 0;
    for (const Finding& f : l) size += qMax(qint64(0), f.size);
    switch (k) {
    case Kind::Names:
        set(big, things(list, n));
        c.text->setRows(two(l.first().name, l.value(1).name));
        break;
    case Kind::Facts:
        set(big, whatOf(l, things(list, n)) + of);
        c.text->setRows(pairs());
        break;
    case Kind::Episodes: {
        set(big, QStringLiteral("%1 in %2").arg(things(list, n), core::fmt::countOf(l.size(), q("season"), q("seasons"))));
        c.icon->setPixmap(icons::pixmap(q("tv"), dash::tone(QApplication::palette(), q("muted")), 24, devicePixelRatioF()));
        c.name->setText(gapText(l.first()));
        c.about->setText(aroundText(l.first()));
        c.main->setToolTip(torrentsNote(l.first()));
        c.text->setNote(torrentsNote(l.first()));
        break;
    }
    case Kind::Twice:
        size = 0;
        for (const Finding& f : l) size += couldGo(f.versions, Keep(qBound(0, m_s.checkKeep, 3)));
        set(big, size > 0 ? QStringLiteral("%1, %2 could go").arg(things(list, n), core::fmt::size(size)) : things(list, n));
        c.text->setRows(pairs());
        break;
    case Kind::LeftOver: {
        const bool folders = std::any_of(l.cbegin(), l.cend(), [](const Finding& f) { return f.isDir; });
        const QString what = folders ? (n == 1 ? q("item") : q("items")) : things(list, n);
        set(big, size > 0 ? QStringLiteral("%1, %2").arg(what, core::fmt::size(size)) : what);
        QList<QPair<QString, int>> sorts{{q("Half Download"), 0}, {q("Sample"), 0}, {q("Stray File"), 0}, {q("No Film in It"), 0}, {q("Empty Folder"), 0}};
        for (const Finding& f : l)
            for (auto& [name, count] : sorts) count += f.what == name;
        c.text->setRows(counted(sorts, [](const QString& name, int count) {
            const QString word = name == QLatin1String("No Film in It") ? (count == 1 ? q("folder without a film") : q("folders without a film")) : name.toLower() + (count == 1 ? QString() : q("s"));
            return QStringLiteral("%1 %2").arg(core::fmt::count(count), word);
        }));
        break;
    }
    case Kind::Subtitles: {
        const QStringList none = m_s.checkLanguages;
        set(big, whatOf(l, things(list, n)) + of + (none.size() == 1 ? QStringLiteral(", nothing in %1").arg(none.first()) : QString()));
        c.text->setRows(pairs());
        break;
    }
    case Kind::Heavy: {
        set(big, QStringLiteral("%1, hard work for the server").arg(whatOf(l, things(list, n))));
        QList<QPair<QString, int>> sorts{{q("Video"), 0}, {q("Sound"), 0}, {q("Subtitles"), 0}, {q("Container"), 0}};
        for (const Finding& f : l)
            for (auto& [name, count] : sorts) count += f.what.startsWith(name);
        bool first = true;
        c.text->setRows(counted(sorts, [&first](const QString& name, int count) {
            first = false;
            return QStringLiteral("%1 for the %2").arg(core::fmt::count(count), name.toLower());
        }));
        break;
    }
    }
    c.text->setNames(names.first(qMin(names.size(), kNames)), names.size(), k == Kind::LeftOver || k == Kind::Heavy);
}

void LibraryCheckPage::cardMain(int list)
{
    if (Kind(list) == Kind::Twice) return openCompare();
    if (Kind(list) == Kind::Episodes) {
        const Findings l = m_checker->found(Kind::Episodes);
        if (!l.isEmpty()) searchTorrents(l.first(), m_card.value(list).main);
        return;
    }
    openList(list);
    // What the button says is asked about all of them. What goes to the Trash is ticked by hand.
    FindingsList* l = m_lists.value(list);
    if (l && l->ticked().isEmpty()) {
        if (Kind(list) == Kind::LeftOver) return tell(q("Tick what should go to the Trash."));
        l->allBox()->click();
    }
    doMain();
}

// ---------------------------------------------------------------------------------------------------------------
// Where in the page

void LibraryCheckPage::openCards()
{
    m_place = Cards;
    showPlace();
}

void LibraryCheckPage::openList(int list)
{
    if (m_cards->customizing()) m_cards->setCustomizing(false);
    m_place = List;
    m_list = list;
    if (!m_lists.contains(list)) {
        auto* one = new FindingsList(list, m_s);
        connect(one, &FindingsList::ticksChanged, this, &LibraryCheckPage::showBottom);
        connect(one, &FindingsList::settingsChanged, this, &LibraryCheckPage::saveSettingsSoon);
        connect(one, &FindingsList::menuWanted, this, &LibraryCheckPage::listMenu);
        connect(one, &FindingsList::opened, this, &LibraryCheckPage::openMain);
        connect(one, &FindingsList::deleteWanted, this, [this, one] {
            if (m_list == kIgnored) stopIgnoring(one->selected());
            else if (Kind(m_list) == Kind::LeftOver && whyNot().isEmpty()) trash(one->selected());
            else if (Kind(m_list) == Kind::Twice && whyNot().isEmpty()) copiesAway(copiesOf(one->selected()));
        });
        connect(one->table()->selectionModel(), &QItemSelectionModel::selectionChanged, this, &LibraryCheckPage::showBottom);
        m_lists.insert(list, one);
        m_listStack->addWidget(one);
    }
    m_listStack->setCurrentWidget(m_lists.value(list));
    static const QHash<int, QString> titles{{int(Kind::Facts), q("Titles")}, {int(Kind::Episodes), q("Seasons")}, {int(Kind::Twice), q("Films and Shows")}, {int(Kind::Subtitles), q("Titles")}, {kIgnored, q("Ignored")}};
    m_listBoard->grid()->setTitle(q("list"), titles.value(list, q("Files")));
    fillList();
    m_lists.value(list)->table()->clearSelection();                      // only ticks last: a row marked long ago isn't meant any more
    showPlace();
    m_lists.value(list)->table()->setFocus();
}

void LibraryCheckPage::openCompare(QString id)
{
    if (m_cards->customizing()) m_cards->setCustomizing(false);
    m_fromCards = m_place != List;
    m_place = Compare;
    m_compare->setFilms(m_checker->found(Kind::Twice));
    if (!id.isEmpty()) m_compare->choose(id.section(QLatin1Char('\n'), 0, 0));        // (a row of the list is one of its copies)
    else m_compare->choose(m_compare->film() ? m_compare->film()->id : QString());
    showPlace();
}

void LibraryCheckPage::fillList()
{
    FindingsList* l = m_lists.value(m_list);
    if (!l || m_place != List) return;
    Findings rows;
    QString none;
    if (m_list == kIgnored) {
        for (const Ignored& i : m_checker->ignored()) rows << asFinding(i);
        none = q("Nothing Is Ignored\nIgnore in a list puts something here.");
    } else {
        rows = m_checker->found(Kind(m_list));
        for (Finding& f : rows) {
            if (f.kind == Kind::Twice) {
                QStringList paths;
                for (const Version& v : std::as_const(f.versions)) paths += v.paths;
                if (std::any_of(paths.cbegin(), paths.cend(), [this](const QString& p) { return m_converts->isTaken(p); })) f.cannot = m_converts->whyHeld(paths);
                continue;
            }
            if (f.path.isEmpty() || !m_converts->isTaken(f.path)) continue;
            f.cannot = m_converts->whyHeld({f.path});
            f.what = m_taken.contains(QLatin1Char('+') + f.path) ? q("Is Being Converted") : m_taken.contains(QLatin1Char('=') + f.path) ? q("Waits to Be Exchanged") : q("Waits to Be Converted");
        }
        none = !m_checker->isChecked() ? q("Nothing Has Been Checked Yet\nGo back and press Check Now.") : q("Nothing Left Here\n") + fineText(Kind(m_list));
    }
    l->setRows(rows, none);
}

void LibraryCheckPage::showPlace()
{
    m_stack->setCurrentIndex(m_place == Cards ? 0 : m_place == List ? 1 : 2);
    m_way->setVisible(m_place != Cards);
    m_top->setVisible(m_place == Cards);              // (the lists and Compare have one head, and the room)
    m_strip->setShown(m_place != Compare);
    if (m_place != Cards && m_servers->parentWidget() != m_way) m_wayRow->addWidget(m_servers);
    if (m_place == Cards && m_servers->parentWidget() != m_top) m_topRow->addWidget(m_servers);
    if (m_place != Cards) m_wayText->setText(listTitle(m_place == Compare ? int(Kind::Twice) : m_list));
    showAll();
}

void LibraryCheckPage::focusSearch()
{
    if (FindingsList* l = list()) {
        l->search()->setFocus();
        l->search()->selectAll();
    }
}

void LibraryCheckPage::selectAll()
{
    if (FindingsList* l = list()) l->selectAll();
}

void LibraryCheckPage::openedAgain()
{
    if (m_place != Cards) openCards();
}

void LibraryCheckPage::takeKeyboard()
{
    if (FindingsList* l = list()) l->table()->setFocus();
    else m_main->setFocus();
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

QString LibraryCheckPage::whyNot() const
{
    if (m_checker->isBusy()) return q("Something is still being done.");
    if (m_connecting) return q("The server is still being connected.");
    return ReadOnly::why(m_checker->server());
}

QList<Finding> LibraryCheckPage::chosen() const
{
    const FindingsList* l = list();
    if (!l) return {};
    const Findings ticked = l->ticked();
    return ticked.isEmpty() ? l->selected() : ticked;
}

void LibraryCheckPage::showAll()
{
    const bool nothing = !server() && !m_checker->isChecked() && !(m_jelly && m_jelly->isSignedIn()) && !m_sample;
    m_notice->setVisible(nothing);
    m_stack->setVisible(!nothing);
    if (nothing) {
        Notice::Server s;
        s.what = q("Finds what needs attention in the media folders of a server: names Jellyfin can't match, gaps in a season, films and shows that are there twice, left-over files and more. A check only reads.");
        s.add = [this] { emit serversWanted(); };
        s.guide = [this] { emit guideWanted(q("library-check")); };
        m_notice->sayServer(s);
    }
    for (auto it = m_card.cbegin(); it != m_card.cend(); ++it) showCard(it.key());
    m_compare->setLocked(ReadOnly::why(m_checker->server()));
    for (FindingsList* l : std::as_const(m_lists)) l->model()->setWhyOff(l->list() == int(Kind::Names) || l->list() == int(Kind::LeftOver) || l->list() == int(Kind::Twice) ? ReadOnly::why(m_checker->server()) : QString());
    showTop();
    showBanner();
    showBottom();
}

void LibraryCheckPage::showTop()
{
    const bool on = m_connectedHere || m_sample, checking = m_checker->work() == LibraryChecker::Checking;
    m_state->setText(m_connecting ? q("Connecting…") : checking ? q("Checking…") : on ? q("Connected") : server() ? q("Not Connected") : q("No Server"));
    setTone(m_dot, m_connecting ? q("warn") : checking ? q("accent") : on ? q("ok") : QString(), {});
    QStringList parts, extra;
    const Report& r = m_checker->report();
    if (m_checker->isChecked()) {
        if (r.media) parts << QStringLiteral("%1, %2").arg(core::fmt::countOf(r.films, q("film"), q("films")), core::fmt::countOf(r.shows, q("show"), q("shows")));
        else parts << core::fmt::countOf(r.fileCount, q("file"), q("files"));
        parts << QStringLiteral("checked %1%2").arg(checkedWhen(r.at), m_asChecked ? q(", nothing was changed") : QString());
        if (!r.where.isEmpty()) parts << QStringLiteral("only %1").arg(r.where);
        if (r.files && r.media) extra << core::fmt::countOf(r.fileCount, q("file"), q("files"));
        extra += r.notes;
    } else if (server()) {
        parts << (checking ? q("nothing is changed") : m_error.isEmpty() ? q("not checked yet") : m_error);
    }
    if (m_checker->isChecked() && !on && !m_error.isEmpty()) extra << m_error;
    m_facts->setParts(parts, extra);
    m_servers->setVisible(m_servers->count() > 0);
    m_servers->setEnabled(!m_connecting && !m_checker->isBusy());
    m_servers->setToolTip(m_servers->isEnabled() ? q("Which of your servers.") : q("Something is still being done on this server."));
}

void LibraryCheckPage::showBanner()
{
    const Report& r = m_checker->report();
    QString text, button;
    // (In a list only what is about that list: a look into its folder needs no Jellyfin.)
    const bool ofFiles = m_place == List && (m_list == int(Kind::Names) || m_list == int(Kind::LeftOver)), ofMedia = m_place == List && !ofFiles && m_list != kIgnored;
    if (m_checker->isChecked() && !m_checker->isBusy() && m_place != Compare && !(ofFiles && r.files && !r.media) && !(ofMedia && r.media && !r.files)) {
        if (!r.media) {
            text = r.noMedia + q(" Posters, subtitles and what has to be converted weren't looked at.");
            button = q("Open the Jellyfin Page");
            m_bannerDoes = q("jellyfin");
        } else if (!r.files) {
            text = r.noFiles + q(" Names and left-over files weren't looked at.");
            if (server()) button = q("Connect");
            m_bannerDoes = q("connect");
            if (m_connectedHere) button.clear();
        } else if (!r.notes.isEmpty()) {
            text = r.notes.join(QLatin1Char(' '));
        }
    }
    m_banner->setVisible(!text.isEmpty());
    m_bannerText->setText(text);
    setTone(m_bannerText, q("warn"), {});
    m_bannerButton->setText(button);
    m_bannerButton->setVisible(!button.isEmpty());
}

void LibraryCheckPage::showBottom()
{
    const bool busy = m_checker->isBusy();
    const QString locked = whyNot();
    QString text, tone;
    // The keyboard stays with its button, or goes to the list when that went grey or away (Qt would give it to the drop-down
    // above the list).
    QWidget* had = window()->focusWidget();
    if (had != m_stop && had != m_files && had != m_second && had != m_main) had = nullptr;
    const auto keyboard = qScopeGuard([this, had] {
        const auto can = [](const QWidget* w) { return !w->isHidden() && w->isEnabled(); };
        if (!had) return;
        if (can(had)) had->setFocus();
        else if (list()) list()->table()->setFocus();
        else if (can(m_main)) m_main->setFocus();
        else if (can(m_stop)) m_stop->setFocus();
    });
    m_stop->setVisible(busy);
    m_stop->setEnabled(m_checker->doing() != QStringLiteral("Stopping…") && m_checker->work() != LibraryChecker::Restoring && m_checker->work() != LibraryChecker::RenamingBack);
    m_stop->setToolTip(m_stop->isEnabled() ? q("Stops after what is being done right now. What is done stays done.") : q("It ends automatically in a moment."));
    m_progress->setVisible(busy);
    m_progress->setRange(0, m_checker->share() < 0 ? 0 : 1000);
    if (m_checker->share() >= 0) m_progress->setValue(int(m_checker->share() * 1000));
    m_files->hide();
    m_second->hide();
    m_main->show();
    const auto button = [](QPushButton* b, const QString& words, const QString& no, const QString& tip = {}) {
        b->setText(words);
        b->setEnabled(no.isEmpty());
        b->setToolTip(no.isEmpty() ? tip : no);
        b->show();
    };
    if (m_place == Cards) {
        m_main->setVisible(!busy);
        const bool jelly = m_jelly && m_jelly->state() == JellyfinClient::Ready;
        button(m_main, m_checker->isChecked() ? q("Check Again") : q("Check Now"), busy ? q("Something is still being done.") : m_connecting ? q("The server is still being connected.") : !server() && !jelly ? q("Add a server on the Files page first.") : QString(),
               q("Reads the list of files and asks Jellyfin (F5). Nothing is changed."));
        m_main->setVisible(!busy);
        if (!m_wrong.isEmpty()) {
            text = m_wrong;
            tone = q("err");
        } else {
            text = q("Nothing changes before a preview is confirmed.");
        }
    } else if (m_place == List) {
        const Findings l = chosen();
        const int n = int(l.size()), all = int(list() ? list()->model()->rows().size() : 0);
        const QString none = all == 0 ? q("There is nothing in the list.") : n == 0 ? q("Tick what it should be done with first.") : QString();
        const QString count = core::fmt::count(n);
        qint64 size = 0;
        bool changing = false, left = false;
        for (const Finding& f : l) size += qMax(qint64(0), f.size);
        if (list())
            for (const Finding& f : list()->model()->rows()) {
                changing = changing || f.busy;
                left = left || (!f.busy && !f.cannot.isEmpty());
            }
        text = all == 0 ? QString() : QStringLiteral("%1 of %2 chosen").arg(count, core::fmt::count(all));
        const bool sizes = m_list != kIgnored && Kind(m_list) == Kind::LeftOver;
        if (sizes && size > 0) text += QStringLiteral(", %1").arg(core::fmt::size(size));
        if (sizes && changing) text += q(". A file that is still changing can't be chosen.");
        else if (sizes && left) text += q(". The tip of a pale box says why it can't be ticked.");
        if (m_list == kIgnored) {
            m_main->hide();
            button(m_second, n > 0 ? QStringLiteral("Stop Ignoring %1").arg(count) : q("Stop Ignoring"), none, q("They are in their lists again, and counted."));
        } else {
            const QString change = !none.isEmpty() ? none : locked;
            button(m_second, q("Ignore"), none.isEmpty() && busy ? locked : none, n == 1 ? q("It is neither counted nor offered any more. Ignored has it.") : QStringLiteral("These %1 are neither counted nor offered any more. Ignored has them.").arg(count));
            if (Kind(m_list) != Kind::Twice)
                button(m_files, q("Show in Files"), n == 0 ? none : n > 1 ? q("Choose one of them alone.") : l.first().path.isEmpty() ? q("Only Jellyfin knows where it is.") : QString(), q("Opens its folder on the Files page."));
            switch (Kind(m_list)) {
            case Kind::Names: {
                const int can = int(std::count_if(l.cbegin(), l.cend(), [](const Finding& f) { return !newName(f).isEmpty(); }));
                if (can == 0 && n == 1) button(m_main, q("Choose Match…"), change, q("Its name doesn't say what it is: choose the film or episode, then it can be renamed."));
                else button(m_main, can > 0 ? QStringLiteral("Rename %1…").arg(core::fmt::count(can)) : q("Rename…"), !change.isEmpty() ? change : can == 0 ? q("These need a match first: a double-click opens Choose Match.") : QString(), q("Shows every new name first."));
                break;
            }
            case Kind::Facts: {
                const QString no = !none.isEmpty() ? none : !locked.isEmpty() ? locked : !noJellyfin().isEmpty() ? noJellyfin() : !m_jelly->isAdmin() ? q("Only an administrator of Jellyfin can do that.") : QString();
                button(m_main, n > 0 ? QStringLiteral("Look Up %1 Again…").arg(count) : q("Look Up Again…"), no, q("Asks Jellyfin what they are, and shows it first."));
                break;
            }
            case Kind::Twice: {
                const QList<LibraryChecker::Copies> these = copiesOf(l);
                qint64 go = 0;
                int stay = 0;
                QString only, whole, cannot;
                for (const LibraryChecker::Copies& c : these) {
                    if (c.away.size() >= c.of.versions.size()) whole = withYear(c.of);
                    if (!c.of.cannot.isEmpty()) cannot = c.of.cannot;
                    for (const int i : c.away) {
                        const Going g = goingOf(c.of, i, c.away);
                        go += g.size;
                        for (const Episode& e : g.only) stay += e.last - e.first + 1;
                        if (!g.only.isEmpty()) only = only.isEmpty() && these.size() == 1 && c.away.size() == 1 ? leftText(c.of, i, c.away) : QStringLiteral("-");
                    }
                }
                if (!whole.isEmpty()) {
                    text += q(". One copy of each title stays");
                } else if (n > 0) {
                    text += go > 0 ? QStringLiteral(", %1 would go").arg(core::fmt::size(go)) : q(", nothing would go");
                    if (stay > 0) text += only != QLatin1String("-") ? (isOne(only) ? QStringLiteral(", %1 stays") : QStringLiteral(", %1 stay")).arg(only) : QStringLiteral(", %1").arg(core::fmt::countOf(stay, q("episode stays"), q("episodes stay")));
                }
                button(m_files, q("Compare…"), all == 0 ? none : these.size() > 1 ? q("Choose the copies of one title.") : QString(), q("Shows the copies of a title beside each other."));
                button(m_second, q("Ignore"), none.isEmpty() && busy ? locked : none, these.size() == 1 ? q("All copies of it stay, and the title isn't listed any more. Ignored has it.") : q("All of their copies stay, and the titles aren't listed any more. Ignored has them."));
                button(m_main, q("Move to Trash…"), !change.isEmpty() ? change : !whole.isEmpty() ? QStringLiteral("One copy of each title stays. Take one copy of “%1” out of the choice.").arg(whole) : cannot,
                       q("Shows every file first. What is only in the copy that goes stays where it is. It can all be put back from the Trash."));
                break;
            }
            case Kind::LeftOver:
                button(m_main, n > 0 ? QStringLiteral("Move %1 to Trash…").arg(count) : q("Move to Trash…"), change, q("Shows every one of them first. They can be put back from the Trash."));
                break;
            case Kind::Episodes:
                button(m_main, q("Search Torrents…"), n == 0 ? none : n > 1 ? q("Choose one season alone.") : QString(), n == 1 ? torrentsNote(l.first()) : QString());
                if (n == 1) text = torrentsNote(l.first());
                break;
            case Kind::Heavy: {
                if (n > 0 && std::all_of(l.cbegin(), l.cend(), onlyPictures)) {
                    button(m_main, n > 1 ? QStringLiteral("Find Subtitles for %1…").arg(count) : q("Find Subtitles…"), !change.isEmpty() ? change : noSearch(), q("Their subtitles are pictures, which can't be converted. With others as text beside them, every device can show them."));
                    break;
                }
                const int can = int(std::count_if(l.cbegin(), l.cend(), [](const Finding& f) { return f.cannot.isEmpty() && !f.path.isEmpty(); }));
                button(m_main, can > 1 ? QStringLiteral("Convert %1…").arg(core::fmt::count(can)) : q("Convert…"), !change.isEmpty() ? change : can > 0 ? QString() : l.first().path.isEmpty() ? q("Only Jellyfin knows where it is.") : l.first().cannot,
                       q("Shows the file as it is now and as it will be, and how long it takes."));
                break;
            }
            case Kind::Subtitles:
                button(m_main, n > 1 ? QStringLiteral("Find Subtitles for %1…").arg(count) : q("Find Subtitles…"), !change.isEmpty() ? change : noSearch(), q("Shows what Jellyfin's search finds. Nothing is downloaded before you say so."));
                break;
            }
        }
    } else {
        const Finding* f = m_compare->film();
        const QString name = f ? versionNames(f->versions).value(m_compare->keep()) : QString();
        const QString none = f ? QString() : q("Nothing is here twice.");
        button(m_second, f && f->versions.size() > 2 ? q("Keep All") : q("Keep Both"), !none.isEmpty() ? none : busy ? locked : QString(), q("Nothing is moved, and this title isn't listed here any more. Ignored has it."));
        const QString one = f && !f->why.isEmpty() && f->size == 0 ? f->why : QString();
        button(m_main, name.isEmpty() ? q("Keep the Chosen One…") : QStringLiteral("Keep %1…").arg(name), !none.isEmpty() ? none : !locked.isEmpty() ? locked : one, q("Shows first what goes to the Trash."));
        text = f && f->versions.size() > 2 ? q("The other ones can be put back from the Trash.") : q("The other one can be put back from the Trash.");
        if (f && isShow(*f)) {
            const QSet<int> away = others(*f, m_compare->keep());
            if (away.size() == 1) {
                const QString goes = goingText(*f, *away.cbegin(), away), stays = leftText(*f, *away.cbegin(), away);
                text = goes.isEmpty() ? q("Nothing of the other copy is in this one, so all of it stays.") : goes == QLatin1String("Everything") ? q("The other copy goes to the Trash, and can be put back from there.") :
                                                                                                            QStringLiteral("To the Trash: %1. Only in that copy, so it stays: %2.").arg(goes, stays);
            } else {
                text = q("What is only in one of the other copies stays. The rest can be put back from the Trash.");
            }
        }
        if (!ReadOnly::why(m_checker->server()).isEmpty()) text = ReadOnly::why(m_checker->server());
    }
    if (busy) {
        text = m_checker->doing();
        tone.clear();
    } else if (m_connecting) {
        text = QStringLiteral("Connecting to %1…").arg(server() ? server()->name : QString());
        tone.clear();
    }
    setTone(m_bottom, tone, tone.isEmpty() ? q("muted") : QString());
    m_bottom->setText(text.replace(QLatin1Char('\n'), QLatin1Char(' ')));
}

QString LibraryCheckPage::badge() const
{
    const int n = m_checker->attention();
    return n ? core::fmt::count(n) : QString();
}

QString LibraryCheckPage::statusText() const
{
    if (m_connecting) return QStringLiteral("● Connecting");
    switch (m_checker->work()) {
    case LibraryChecker::Checking: return QStringLiteral("● Checking");
    case LibraryChecker::Trashing: return QStringLiteral("● Moving to Trash");
    case LibraryChecker::Restoring: return QStringLiteral("● Putting Back");
    case LibraryChecker::Renaming:
    case LibraryChecker::RenamingBack: return QStringLiteral("● Renaming");
    case LibraryChecker::Searching:
    case LibraryChecker::LookingUp: return QStringLiteral("● Looking Up");
    case LibraryChecker::Fetching: return QStringLiteral("● Getting Subtitles");
    case LibraryChecker::Idle: break;
    }
    if (const core::convert::State* s = m_converts->active() > 0 ? m_converts->current() : nullptr; s && !s->paused) return QStringLiteral("● Converting");   // (paused: Jobs beside it says so)
    if (!m_checker->isChecked()) return QStringLiteral("● Not Checked Yet");
    const int n = m_checker->attention();
    return n == 0 ? QStringLiteral("● All Fine") : n == 1 ? QStringLiteral("● 1 Needs Attention") : QStringLiteral("● %1 Need Attention").arg(core::fmt::count(n));
}

QString LibraryCheckPage::statusTone() const
{
    if (m_connecting || m_checker->isBusy() || m_converts->active() > 0) return q("busy");
    return !m_checker->isChecked() ? q("idle") : m_checker->attention() > 0 ? q("warn") : q("ok");
}

QList<Page::Doing> LibraryCheckPage::doing() const
{
    QList<Doing> l;
    if (m_checker->isBusy()) l << Doing{title(), m_checker->doing(), m_checker->share(), 0};
    if (const core::convert::State* x = m_converts->current()) l << Doing{q("Convert"), x->job.title, x->share(), 0};
    return l;
}

void LibraryCheckPage::log(const QString& text, bool detailed)
{
    // (The page has no Activity: what came of a click stands in the bubble, and what went wrong in the bottom bar too.)
    Q_UNUSED(detailed)
    takeTone();
    Q_UNUSED(text)
}

void LibraryCheckPage::applyLook()
{
    const QColor ink = QApplication::palette().color(QPalette::ButtonText);
    m_back->setIcon(icons::icon(q("back"), ink, 16));
    m_compare->refresh();
    showCard(int(Kind::Episodes));                                        // (its picture)
    m_strip->refresh();
    for (FindingsList* l : std::as_const(m_lists)) l->table()->viewport()->update();
}

void LibraryCheckPage::setCardsLocked(bool locked)
{
    for (Dashboard* d : {m_cards, m_listBoard, m_compare->board()}) d->setLocked(locked);
}

void LibraryCheckPage::resetView()
{
    for (Dashboard* d : {m_cards, m_listBoard, m_compare->board()}) d->resetView();
}

void LibraryCheckPage::unitsChanged()
{
    fillList();
    m_compare->refresh();
    showAll();
}

void LibraryCheckPage::saveState()
{
    for (FindingsList* l : std::as_const(m_lists)) l->keepState();
}

void LibraryCheckPage::saveSettingsSoon()
{
    if (!m_sample) m_saveTimer.start();
}

std::optional<Page::Unfinished> LibraryCheckPage::unfinished()
{
    switch (m_checker->work()) {
    case LibraryChecker::Trashing: return Unfinished{q("Stop moving files to the Trash and quit?"), q("What has been moved stays in the Trash. The other files stay where they are.")};
    case LibraryChecker::Restoring: return Unfinished{q("Quit while files are being put back?"), q("What isn't back yet stays in the Trash."), q("Quit Anyway")};
    case LibraryChecker::Renaming:
    case LibraryChecker::RenamingBack: return Unfinished{q("Stop renaming and quit?"), q("Files that have their new name keep it. The other ones stay as they are.")};
    case LibraryChecker::Fetching: return Unfinished{q("Stop getting subtitles and quit?"), q("What was saved stays beside the films.")};
    default: return std::nullopt;
    }
}

void LibraryCheckPage::stopForQuit() { m_checker->stop(); }

// ---------------------------------------------------------------------------------------------------------------
// The server

const core::SshProfile* LibraryCheckPage::server() const
{
    for (const QString& name : {m_s.checkServer, m_s.currentServer})
        for (const core::SshProfile& p : m_s.servers)
            if (!name.isEmpty() && p.name == name) return &p;
    return m_s.servers.isEmpty() ? nullptr : &m_s.servers.first();
}

void LibraryCheckPage::useServer(const QString& name)
{
    if (server() && server()->name == name) return;
    const bool was = m_connectedHere;
    disconnectNow();
    m_s.checkServer = name;
    m_wrong.clear();
    m_checker->setServer(server());
    if (const int i = m_servers->findData(name); i >= 0) m_servers->setCurrentIndex(i);
    openCards();
    saveSettingsSoon();
    emit connectionChanged();
    if (was) connectNow(true);
}

void LibraryCheckPage::showWay(Notice* n, const QString& what, std::function<void()> guide)
{
    Notice::Server s;
    s.server = server();
    s.connecting = m_connecting;
    s.firstTime = m_firstTime;
    s.asksSecret = m_asksSecret;
    s.error = m_error;
    s.what = what;
    s.connectNow = [this, n] { connectHere(false, n); };
    s.add = [this] { emit serversWanted(); };
    s.edit = [this] { if (server()) emit serverEditWanted(server()->name); };
    s.guide = std::move(guide);
    n->sayServer(s);
}

void LibraryCheckPage::serversChanged()
{
    const QSignalBlocker quiet(m_servers);
    m_servers->clear();
    for (const core::SshProfile& p : m_s.servers) m_servers->addItem(p.name, p.name);
    ReadOnly::mark(m_servers);
    const core::SshProfile* p = server();
    if (p) m_servers->setCurrentIndex(m_servers->findData(p->name));
    if (m_sample) return showAll();
    if (m_connectedHere && (!p || p->name != m_checker->server())) disconnectNow();
    const bool other = !p || p->name != m_checker->server();
    m_checker->setServer(p);
    if (other) m_undo = {};
    if (other && m_place != Cards) openCards();
    m_asksSecret = m_firstTime = false;
    fillLibraries();
    showAll();
    emit connectionChanged();
}

void LibraryCheckPage::connectNow(bool quiet, std::function<void(bool)> then)
{
    const core::SshProfile* chosen = server();
    if (m_connecting || m_sample) return;
    if (!chosen) {
        if (then) then(false);
        return;
    }
    const core::SshProfile p = *chosen;
    m_connecting = true;
    m_firstTime = m_asksSecret = false;
    m_error.clear();
    m_then = std::move(then);
    showAll();
    emit statusChanged();
    if (quiet) return connectQuietly(m_conn, p, [this, p](bool ok, const QString& error) { connected(ok, error, p); });
    connectServer(m_conn, p, m_askOn ? m_askOn.data() : this, [this, p](bool ok, const QString& error) { connected(ok, error, p); }, [this](const core::SshProfile& changed) {
        storeServer(m_s.servers, changed);
        saveSettingsSoon();
        emit serverEdited();
    }, true);
}

void LibraryCheckPage::connected(bool ok, const QString& error, const core::SshProfile& p)
{
    m_connecting = false;
    const auto then = std::exchange(m_then, {});
    const core::SshProfile* now = server();
    if (ok && (!now || now->name != p.name)) {            // another one was chosen meanwhile
        m_conn->close();
        ok = false;
    } else if (!ok) {
        m_firstTime = error == notTrusted();
        m_asksSecret = wantsSecret(p, error);
        m_error = wasCancelled(error) || m_asksSecret || m_firstTime ? QString() : error;
    }
    m_connectedHere = ok;
    if (ok) m_converts->open(p.name);                     // what goes on there since the last time
    if (ok && (!m_s.checkConnects || m_s.checkServer != p.name)) {
        m_s.checkConnects = true;
        m_s.checkServer = p.name;
        saveSettingsSoon();
    }
    showAll();
    emit statusChanged();
    if (then) then(ok);
    if (ok) QTimer::singleShot(0, this, &LibraryCheckPage::checkIfDue);
}

void LibraryCheckPage::disconnectNow()
{
    if (m_sample) return;
    m_firstTime = m_asksSecret = m_connectedHere = false;
    m_error.clear();
    m_checker->stop();
    m_converts->close();                                  // (it goes on there)
    m_conn->stop();
    m_conn->close();
    if (m_s.checkConnects) {
        m_s.checkConnects = false;                        // asked for by hand: the page doesn't connect by itself next time
        saveSettingsSoon();
    }
    showAll();
    emit statusChanged();
}

void LibraryCheckPage::whenConnected(std::function<void()> go)
{
    if (m_sample) return;
    if (m_connectedHere) return go();
    connectNow(false, [this, go](bool ok) {
        if (ok) go();
        else if (!m_error.isEmpty()) fail(m_error);
    });
}

// The network cable, a restart: the next thing that is asked for connects again.
void LibraryCheckPage::noteLost(const QString& error)
{
    if (!m_connectedHere || error != LibraryChecker::lost(m_checker->server())) return;
    m_connectedHere = false;
    m_error = error;
    m_conn->close();
    showAll();
    emit statusChanged();
}

void LibraryCheckPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    if (m_sample) return;
    if (m_jelly) m_jelly->wake();
    if (!m_connectedHere && !m_connecting && !m_asksSecret && !m_firstTime && m_error.isEmpty() && server() && (m_s.checkConnects || (m_inUse && m_inUse(server()->name)))) connectNow(true);
    checkIfDue();
}

// ---------------------------------------------------------------------------------------------------------------
// The check

// What went wrong, in the line at the bottom: as long as the bubble says it, not until the next check.
void LibraryCheckPage::sayWrong(const QString& text)
{
    m_wrong = text;
    if (text.isEmpty()) return m_wrongGoes.stop();
    m_wrongGoes.start(kWrongStays);
}

void LibraryCheckPage::startCheck()
{
    m_wrong.clear();
    untell();
    m_checker->check({m_s.checkLookIn, m_s.checkLanguages, m_s.checkForeignOnly});
}

void LibraryCheckPage::checkNow()
{
    if (m_checker->isBusy() || m_connecting || m_sample) return;
    if (m_jelly) m_jelly->wake();
    m_quiet = false;
    if (m_place != Cards) openCards();
    if (m_connectedHere || !server()) return startCheck();
    connectNow(false, [this](bool ok) {
        // Jellyfin alone knows a lot too; what the check couldn't look at is said on the cards.
        if (ok || (m_jelly && m_jelly->state() == JellyfinClient::Ready)) return startCheck();
        sayWrong(m_error);
        if (!m_error.isEmpty()) fail(m_error);
        showBottom();
    });
}

bool LibraryCheckPage::isDue(const Settings& s, const QDateTime& last, const QDateTime& now)
{
    if (s.checkWhen == CustomWhen::key()) {
        const QDateTime at = s.checkRepeat.due(last, now);              // in the past: one was missed
        return at.isValid() && at <= now;
    }
    const int hours = s.checkWhen == QLatin1String("day") ? 24 : s.checkWhen == QLatin1String("week") ? 7 * 24 : 0;
    return hours > 0 && (!last.isValid() || last.secsTo(now) >= hours * 3600);
}

void LibraryCheckPage::checkIfDue()
{
    if (!isDue(m_s, m_checker->isChecked() ? m_checker->report().at : QDateTime(), Jobs::it()->now())) return;
    if (m_sample || m_checker->isBusy() || m_connecting || !server() || !m_s.checkConnects || m_place != Cards) return;
    // Files on their way have the server's drives first; it's looked at again in a few minutes.
    const QList<core::jobs::Job> jobs = Jobs::it()->book().active();
    if (std::any_of(jobs.cbegin(), jobs.cend(), [](const core::jobs::Job& j) { return j.state == core::jobs::State::Running && (j.page == QLatin1String("transfer") || j.page == QLatin1String("staging")); })) return;
    const auto go = [this] {
        m_quiet = true;
        startCheck();
    };
    if (m_connectedHere) go();
    else if (m_error.isEmpty() && !m_asksSecret && !m_firstTime) connectNow(true, [go](bool ok) { if (ok) go(); });
}

void LibraryCheckPage::showSampleForScreenshot(const QString& place)
{
    m_sample = m_asChecked = true;
    m_checker->show(librarychecksample::report(), librarychecksample::ignored());
    if (place.isEmpty()) openCards();
    if (place == QLatin1String("compare")) openCompare();
    if (place == QLatin1String("compareshow"))
        for (const Finding& f : m_checker->found(Kind::Twice))
            if (isShow(f)) return openCompare(f.id);
    for (const Kind k : kinds())
        if (core::check::key(k) == place) openList(int(k));
    if (place == QLatin1String("ignored")) openList(kIgnored);
    if (place == QLatin1String("rename")) {
        openList(int(Kind::Names));
        showRenames(m_lists.value(int(Kind::Names))->model()->ticked(), librarychecksample::files());
    }
    m_converts->show(m_checker->server(), place == QLatin1String("converting") ? librarychecksample::conversions() : QList<core::convert::State>());
    if (place == QLatin1String("convert") || place == QLatin1String("convertall")) {
        openList(int(Kind::Heavy));
        Findings l;
        QList<core::convert::Probe> probes;
        for (const Finding& f : m_checker->found(Kind::Heavy))
            if (place == QLatin1String("convertall") || f.name == QLatin1String("House on Haunted Hill")) {
                l << f;
                probes << librarychecksample::probe(f);
            }
        auto* d = new ConvertDialog(*m_converts, nullptr, m_s, l, this);
        d->showSample(librarychecksample::host(), probes, 2.1);
        d->open();
    }
    if (place == QLatin1String("findsubtitles") || place == QLatin1String("findall")) {
        openList(int(Kind::Subtitles));
        const Findings all = m_checker->found(Kind::Subtitles);
        const Findings l = all.first(qMin(all.size(), place == QLatin1String("findall") ? qsizetype(4) : qsizetype(1)));
        auto* d = new SubtitlesDialog(*m_checker, m_s, l, this);
        QList<QJsonArray> hits;
        for (const Finding& f : l) hits << librarychecksample::subtitles(f);
        d->showSample(hits, 23.976);
        d->open();
    }
    if (place == QLatin1String("trash")) {
        openList(int(Kind::LeftOver));
        FindingsModel* m = m_lists.value(int(Kind::LeftOver))->model();
        QList<int> rows;
        for (int i = 0; i < m->rows().size(); ++i) rows << i;
        m->tick(rows, true);
        doMain();
    }
    showAll();
}
