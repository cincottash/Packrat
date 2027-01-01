#include "ConsolePage.h"

#include "CardSnap.h"
#include "AppData.h"
#include "FileIcons.h"
#include "Jobs.h"
#include "ReadOnly.h"
#include "Asks.h"
#include "CardBoard.h"
#include "CommandDialogs.h"
#include "CommandHost.h"
#include "CommandSample.h"
#include "CommandsCard.h"
#include "FilesChrome.h"
#include "MenuHelp.h"
#include "PathCombo.h"
#include "ServerDialog.h"
#include "Net.h"
#include "NewKey.h"
#include "Notice.h"
#include "ShellSession.h"
#include "SshConnection.h"
#include "TerminalWidget.h"
#include "Themes.h"
#include "core/Format.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QStackedLayout>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

ConsolePage::ConsolePage(Settings& s, QWidget* parent) : Page(parent), m_s(s)
{
    auto* v = new QVBoxLayout(this);
    gaps::page(v);
    auto* bar = new QHBoxLayout;
    bar->addWidget(new QLabel(QStringLiteral("Server")));
    m_servers = new PathCombo(24);
    m_servers->setMinimumWidth(260);
    bar->addWidget(m_servers);
    m_openBtn = new QPushButton(QStringLiteral("Open Session"));
    m_openBtn->setObjectName(QStringLiteral("primary"));
    bar->addWidget(m_openBtn);
    m_note = new QLabel;
    m_note->setObjectName(QStringLiteral("muted"));
    m_note->setWordWrap(true);
    bar->addWidget(m_note, 1);
    m_found = new QLabel;
    m_found->setObjectName(QStringLiteral("muted"));
    bar->addWidget(m_found);
    m_find = new SearchBox;
    m_find->setPlaceholderText(QStringLiteral("Search This Session"));
    m_find->setFixedWidth(200);
    m_find->installEventFilter(this);
    bar->addWidget(m_find);
    connect(m_find, &QLineEdit::textChanged, this, [this] { find(0); });
    v->addLayout(bar);

    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("card"));
    auto* fl = new QStackedLayout(frame);
    auto* sessions = new QWidget;
    auto* sl = new QVBoxLayout(sessions);
    sl->setContentsMargins(1, 6, 1, 1);
    sl->setSpacing(0);
    m_bar = new FileTabs;
    m_bar->layout()->setContentsMargins(8, 0, 8, 0);
    m_bar->setCloseTip(QStringLiteral("Close Session (Ctrl+Shift+W)"));
    m_bar->setAlwaysClosable(true);
    m_bar->bar()->setProperty("over", "terminal");           // the chosen tab has the terminal's color
    m_bar->plus()->setToolTip(QStringLiteral("Open Session on the server chosen above (Ctrl+Shift+T)"));
    // Beside the tabs, in a row that is there anyway: the terminal under it doesn't move when the line comes or goes.
    m_lock = new QWidget;
    auto* lk = new QHBoxLayout(m_lock);
    lk->setContentsMargins(8, 0, 14, 2);
    lk->setSpacing(6);
    m_padlock = new QLabel;
    m_padlock->setFixedWidth(15);
    auto* words = new ElideLabel;
    words->setObjectName(QStringLiteral("muted"));
    words->setText(QStringLiteral("Read Only doesn't cover what you type here."));
    lk->addWidget(m_padlock);
    lk->addWidget(words);
    auto* tabRow = new QHBoxLayout;
    tabRow->setSpacing(0);
    tabRow->addWidget(m_bar, 1);
    tabRow->addWidget(m_lock);
    sl->addLayout(tabRow);
    m_lock->hide();
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &ConsolePage::showLock);
    connect(&ReadOnly::all(), &ReadOnly::renamed, this, [this](const QString& from, const QString& to) {
        for (int i = 0; i < m_tabs->count(); ++i)
            if (m_tabs->widget(i)->property("server").toString() == from) m_tabs->widget(i)->setProperty("server", to);
        for (core::commands::Command& c : m_s.savedCommands.commands)
            if (c.plan && c.plan->server == from) c.plan->server = to;
        showLock();
    });
    m_tabs = new QStackedWidget;
    m_tabs->setObjectName(QStringLiteral("terminals"));
    m_tabs->setContentsMargins(8, 6, 8, 6);
    sl->addWidget(m_tabs, 1);
    m_empty = new Notice;
    fl->addWidget(sessions);
    fl->addWidget(m_empty);
    m_board = new CardBoard(m_s, QStringLiteral("console"));
    QVBoxLayout* body = nullptr;
    m_board->addPlain(CardBoard::Left, QStringLiteral("SESSIONS"), &body);
    body->addWidget(frame, 1);
    auto* hint = new QLabel(QStringLiteral("Ctrl+Shift+C copies what's selected, Ctrl+Shift+V pastes, Shift+Page Up scrolls back, Ctrl and the wheel changes the text's size. "
                                           "Every other key goes to the server."));
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_typed = new QLabel;
    m_typed->setObjectName(QStringLiteral("muted"));
    m_typed->setWordWrap(true);
    m_typed->setTextFormat(Qt::PlainText);
    m_typed->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto* foot = new QWidget;                                // one in place of the other: the terminal keeps its height
    m_foot = new QStackedLayout(foot);
    m_foot->addWidget(hint);
    m_foot->addWidget(m_typed);
    foot->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    body->addWidget(foot);
    QFrame* card = m_board->add(CardBoard::Right, QStringLiteral("SAVED COMMANDS"), &body);
    m_commands = new CommandsCard(m_s);
    body->addWidget(m_commands, 1);
    // Its list is wider than what stands around it, by as much as its chosen row reaches out.
    card->layout()->setContentsMargins(4, 10, 4, 12);
    card->layout()->itemAt(0)->widget()->layout()->setContentsMargins(10, 0, 10, 0);
    m_board->finish({QStringLiteral("SESSIONS"), QStringLiteral("SAVED COMMANDS")});
    connect(m_board, &CardBoard::changed, this, [this] { m_saveTimer.start(); });
    v->addWidget(m_board, 1);
    m_host = new CommandHost(m_s, this);
    connect(m_commands, &CommandsCard::changed, this, &ConsolePage::commandsChanged);
    connect(m_commands, &CommandsCard::said, this, [this](const QString& text, const QString& tone, const QString& action, const std::function<void()>& run) { tell(text, tone, action, run); });
    connect(m_commands, &CommandsCard::runWanted, this, [this](const QString& id) { runSaved(id); });
    connect(m_commands, &CommandsCard::typeWanted, this, [this](const QString& id) { runSaved(id, true); });
    connect(m_commands, &CommandsCard::scheduleWanted, this, &ConsolePage::schedule);
    connect(m_commands, &CommandsCard::switchWanted, this, [this](const QString& id, bool on) {
        if (on) schedule(id);
        else takeOff(id, false);
    });
    connect(m_commands, &CommandsCard::outputWanted, this, &ConsolePage::showOutput);
    connect(m_commands, &CommandsCard::removeWanted, this, [this](const QString& id) { takeOff(id, true); });
    connect(m_commands, &CommandsCard::edited, this, &ConsolePage::showSigns);
    connect(m_host, &CommandHost::changed, this, [this](const QString& server) {
        showSigns();
        tellRuns(server);
    });
    m_lookTimer.setInterval(5 * 60 * 1000);
    connect(&m_lookTimer, &QTimer::timeout, this, [this] {
        if (m_host->sample()) return;
        // Not looked at: only for what is to be told.
        const auto& all = m_s.savedCommands.commands;
        if (isVisible() || std::any_of(all.cbegin(), all.cend(), [](const core::commands::Command& c) { return c.plan && c.plan->on && c.plan->tell != QLatin1String("never"); })) m_host->lookAll();
    });
    m_lookTimer.start();

    connect(m_openBtn, &QPushButton::clicked, this, [this] {
        const QString name = m_servers->currentData().toString();
        for (const core::SshProfile& p : m_s.servers)
            if (p.name == name) openSession(p);
    });
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    connect(m_bar, &FileTabs::closeWanted, this, [this](int i) { closeTab(i); });
    connect(m_bar, &FileTabs::newWanted, m_openBtn, &QPushButton::click);
    connect(m_bar, &FileTabs::menuWanted, this, &ConsolePage::tabMenu);
    connect(m_bar, &FileTabs::currentChanged, this, &ConsolePage::showTab);
    connect(m_bar, &FileTabs::moved, this, [this](int from, int to) {
        QWidget* w = m_tabs->widget(from);
        m_tabs->removeWidget(w);
        m_tabs->insertWidget(to, w);
        showTab(m_bar->current());
    });

    m_menu = new QMenu(QStringLiteral("&Console"), this);
    m_menu->addAction(QStringLiteral("&Open Session"), this, [this] { m_openBtn->click(); })->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
    m_menu->addAction(QStringLiteral("&Close Session"), this, [this] {
        if (m_tabs->count() > 0) closeTab(m_tabs->currentIndex());
    })->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+W")));
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&Find in This Session"), this, &ConsolePage::focusSearch)->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
    m_menu->addSeparator();
    QAction* larger = m_menu->addAction(QStringLiteral("&Larger Text"), this, [this] { setTextSize(m_s.consoleTextSize + 1); });
    larger->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Plus), QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    m_menu->addAction(QStringLiteral("&Smaller Text"), this, [this] { setTextSize(m_s.consoleTextSize - 1); })->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    m_menu->addAction(QStringLiteral("&Usual Text Size"), this, [this] { setTextSize(Settings().consoleTextSize); })->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    // Greyed-out commands say why (hovered); they work again when the menu closes.
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        menus::setAvailable(a.at(0), m_openBtn->isEnabled(), QStringLiteral("Add a server first."));
        menus::setAvailable(a.at(1), m_tabs->count() > 0, QStringLiteral("No session is open."));
        menus::setAvailable(a.at(3), m_tabs->count() > 0, QStringLiteral("No session is open."));
        menus::setAvailable(a.at(5), m_s.consoleTextSize < 28, QStringLiteral("The text can't be larger."));
        menus::setAvailable(a.at(6), m_s.consoleTextSize > 7, QStringLiteral("The text can't be smaller."));
        menus::setAvailable(a.at(7), m_s.consoleTextSize != Settings().consoleTextSize, QStringLiteral("The text has its usual size."));
        menus::setAvailable(a.last(), core::commands::missingStarters(m_s.savedCommands) > 0, QStringLiteral("All of them are here."));
    });
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&New Saved Command…"), this, [this] { m_commands->newCommand(); });
    m_menu->addAction(QStringLiteral("New Command F&older…"), this, [this] { m_commands->newFolder(); });
    m_menu->addAction(QStringLiteral("&Bring Back Packrat's Commands"), this, [this] { m_commands->bringBack(); });
    serversChanged();
    applyLook();
}

ConsolePage::~ConsolePage()
{
    for (ShellSession* s : findChildren<ShellSession*>()) s->stop();
}

void ConsolePage::serversChanged()
{
    m_servers->clear();
    for (const core::SshProfile& p : m_s.servers) m_servers->addItem(QStringLiteral("%1 (%2@%3)").arg(p.name, p.user, p.address()), p.name);
    ReadOnly::mark(m_servers);
    const bool any = !m_s.servers.isEmpty();
    m_openBtn->setEnabled(any);
    m_openBtn->setToolTip(any ? QString() : QStringLiteral("Add a server first."));
    m_servers->setEnabled(any);
    if (!any) m_servers->addItem(QStringLiteral("No Server Yet"));
    m_note->clear();
    showEmpty();
    emit statusChanged();
    const int i = m_servers->findData(m_s.currentServer);
    if (i >= 0) m_servers->setCurrentIndex(i);
    showLock();
    showSigns();
}

// No session: what to do instead of an empty frame.
void ConsolePage::showEmpty()
{
    static_cast<QStackedLayout*>(m_empty->parentWidget()->layout())->setCurrentIndex(m_tabs->count() ? 0 : 1);
    showFind();
    if (m_tabs->count()) return;
    if (!m_s.servers.isEmpty()) {
        m_empty->say(QStringLiteral("No Session Open"), QStringLiteral("A session is a terminal on your server. Open several at once, each in its own tab."),
                     {{QStringLiteral("Open Session"), [this] { m_openBtn->click(); }}});
        return;
    }
    Notice::Server s;
    s.what = QStringLiteral("A terminal on your server: what's typed here runs there.");
    s.add = [this] { emit serversWanted(); };
    s.guide = [this] { emit guideWanted(QStringLiteral("server")); };
    m_empty->sayServer(s);
}

// Those still connected: a tab stays after "exit", to read what it says.
int ConsolePage::sessionCount() const { return running(); }

int ConsolePage::running() const
{
    int n = 0;
    for (int i = 0; i < m_tabs->count(); ++i) n += m_tabs->widget(i)->property("ended").toBool() ? 0 : 1;
    return n;
}

QString ConsolePage::badge() const { return running() > 0 ? core::fmt::count(running()) : QString(); }
QString ConsolePage::statusText() const
{
    return running() > 0 ? QStringLiteral("● %1 Open").arg(core::fmt::countOf(running(), QStringLiteral("Session"), QStringLiteral("Sessions")))
                               : m_s.servers.isEmpty() ? QStringLiteral("● No Server") : QStringLiteral("● Ready");
}
QString ConsolePage::statusTone() const { return m_s.servers.isEmpty() ? QStringLiteral("idle") : QStringLiteral("ok"); }

void ConsolePage::applyLook()
{
    const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(m_s.theme);   // (the one pointed at, in a preview)
    QColor sel(t.c(QStringLiteral("accent")));
    sel.setAlpha(120);
    for (TerminalWidget* term : findChildren<TerminalWidget*>())
        term->setColors(QColor(t.c(QStringLiteral("text"))), QColor(t.c(QStringLiteral("log_bg"))), sel);
    showLock();                                              // (the padlock's color)
    m_commands->applyLook();
    for (int i = 0; i < m_tabs->count(); ++i)
        if (m_tabs->widget(i)->property("ended").toBool()) {   // its grey is the theme's
            m_bar->setFaint(i, false);
            m_bar->setFaint(i, true);
        }
}

void ConsolePage::showTab(int index)
{
    if (index < 0 || index >= m_tabs->count()) return;
    if (m_tabs->currentIndex() != index) {
        m_find->clear();                                     // it was about the other one
        m_tabs->setCurrentIndex(index);
    }
    m_tabs->currentWidget()->setFocus();
    showLock();
}

void ConsolePage::showLock()
{
    const QWidget* w = m_tabs->currentWidget();
    m_lock->setVisible(w && !w->property("ended").toBool() && !ReadOnly::why(w->property("server").toString()).isEmpty());
    m_padlock->setPixmap(icons::pixmap(QStringLiteral("lock"), ReadOnly::color(), 14, devicePixelRatioF()));
    if (m_commands) m_commands->setHeld(ReadOnly::why(serverNow()));
    typedShown();
}

void ConsolePage::takeKeyboard()
{
    if (QWidget* w = m_tabs->currentWidget()) w->setFocus(Qt::OtherFocusReason);
    else if (m_openBtn->isEnabled()) m_openBtn->setFocus(Qt::OtherFocusReason);
}

static QString typedIn() { return QStringLiteral("The command is typed in. Press Enter to run it."); }

void ConsolePage::log(const QString& text, bool)
{
    m_note->setText(text);
    if (takeTone() != QLatin1String("err")) return;
    QTimer::singleShot(10000, m_note, [this, text] {                 // what went wrong is said for a moment, as in the bubble
        if (m_note->text() == text) m_note->clear();
    });
}

void ConsolePage::focusSearch()
{
    if (!m_find->isEnabled()) return;
    m_find->setFocus(Qt::ShortcutFocusReason);
    m_find->selectAll();
}

void ConsolePage::showFind()
{
    const bool any = m_tabs->count() > 0;
    if (!any) m_find->clear();
    m_find->setEnabled(any);
    m_find->setToolTip(any ? QStringLiteral("Everything this session has shown. Enter goes to the next one further up, Shift+Enter further down.") : QStringLiteral("Open a session first."));
}

void ConsolePage::find(int step)
{
    auto* term = qobject_cast<TerminalWidget*>(m_tabs->currentWidget());
    if (!term) return;
    const TerminalScreen::Found f = term->screen().find(m_find->text(), step);
    m_found->setText(m_find->text().isEmpty() ? QString() : f.of ? QStringLiteral("%1 of %2").arg(core::fmt::count(f.at), core::fmt::count(f.of)) : QStringLiteral("Not found"));
}

bool ConsolePage::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_find && e->type() == QEvent::KeyPress) {
        const auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) return find(k->modifiers() & Qt::ShiftModifier ? -1 : 1), true;
        if (k->key() == Qt::Key_Up || k->key() == Qt::Key_Down) return find(k->key() == Qt::Key_Up ? 1 : -1), true;
        if (k->key() == Qt::Key_Escape) {
            m_find->clear();
            takeKeyboard();
            return true;
        }
    }
    return Page::eventFilter(o, e);
}

void ConsolePage::setTextSize(int points)
{
    const int now = qBound(7, points, 28);
    if (now == m_s.consoleTextSize) return;
    m_s.consoleTextSize = now;
    for (TerminalWidget* t : findChildren<TerminalWidget*>()) t->setTextSize(now);
    m_saveTimer.start();
}

void ConsolePage::tabMenu(int index, const QPoint& at)
{
    QWidget* w = m_tabs->widget(index);
    if (!w) return;
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    QPointer<QWidget> tab(w);
    const QString server = w->property("server").toString();
    m->add(QStringLiteral("plus"), QStringLiteral("Open Another on This Server"), [this, server] {
        for (const core::SshProfile& p : m_s.servers)
            if (p.name == server) return openSession(p);
        log(QStringLiteral("%1 isn't in the list of servers any more.").arg(server));
    });
    m->addSeparator();
    m->add(QStringLiteral("close"), QStringLiteral("Close Session"), [this, tab] {
        if (tab) closeTab(m_tabs->indexOf(tab));
    });
    QAction* others = m->add(QString(), QStringLiteral("Close the Others"), [this, tab] {
        for (int i = m_tabs->count(); tab && i-- > 0;)
            if (m_tabs->widget(i) != tab) closeTab(i);
    });
    menus::setAvailable(others, m_tabs->count() > 1, QStringLiteral("There is no other one."));
    m->popup(at);
}

void ConsolePage::openSession(const core::SshProfile& p, const QString& folder)
{
    openTab(p, p.name + (folder.isEmpty() ? QString() : QStringLiteral(": ") + folder), {folder, QString(), QString()});
}

void ConsolePage::openTyped(const core::SshProfile& p, const QString& text) { openTab(p, p.name, {QString(), QString(), text}); }

void ConsolePage::openCommand(const core::SshProfile& p, const QString& title, const QString& command) { openTab(p, title, {QString(), command, QString()}); }

void ConsolePage::openTab(const core::SshProfile& p, const QString& title, const First& first)
{
    auto* term = new TerminalWidget;
    QStringList taken;                // several on one server: "Media Server", "Media Server (2)"
    for (int t = 0; t < m_tabs->count(); ++t) taken << m_tabs->widget(t)->property("title").toString();
    QString name = title;
    for (int n = 2; taken.contains(name); ++n) name = QStringLiteral("%1 (%2)").arg(title).arg(n);
    term->setProperty("title", name);
    term->setProperty("server", p.name);
    term->setTextSize(m_s.consoleTextSize);
    watchTyped(term);
    connect(term, &TerminalWidget::textSizeWanted, this, [this](int steps) { setTextSize(m_s.consoleTextSize + steps); });
    m_tabs->addWidget(term);
    const int i = m_bar->add(name, name);
    m_bar->setText(i, name, name, QStringLiteral("console"));
    m_bar->setCurrent(i);
    showTab(i);
    showEmpty();
    term->setFocus();   // what is typed while it connects isn't lost: the session keeps it
    applyLook();
    term->feed(QStringLiteral("Connecting to %1 (%2@%3)…\r\n").arg(p.name, p.user, p.address()).toUtf8());
    start(term, p, serverSecret(p), false, first, 0);
    emit badgeChanged();
    emit statusChanged();
}

void ConsolePage::start(TerminalWidget* term, const core::SshProfile& p, const QString& secret, bool accept, const First& first, int round, bool keep)
{
    auto* session = new ShellSession(p, secret, accept, first.folder, term);
    session->setFirstCommand(first.command);
    session->resizeTerminal(term->columns(), term->rows());
    QPointer<TerminalWidget> t(term);
    connect(term, &TerminalWidget::send, session, &ShellSession::write, Qt::DirectConnection);
    connect(term, &TerminalWidget::sizeChanged, session, &ShellSession::resizeTerminal, Qt::DirectConnection);
    connect(term, &TerminalWidget::titleChanged, this, [this, t](const QString& title) {
        const int i = m_tabs->indexOf(t);
        if (i >= 0 && !title.isEmpty()) m_bar->bar()->setTabToolTip(i, title);
    });
    connect(session, &ShellSession::output, term, &TerminalWidget::feed);
    if (!first.typed.isEmpty()) {
        // Once the prompt is there: the server's greeting has been quiet for a moment.
        auto* quiet = new QTimer(session);
        quiet->setSingleShot(true);
        quiet->setInterval(500);
        connect(session, &ShellSession::output, quiet, qOverload<>(&QTimer::start));
        connect(quiet, &QTimer::timeout, this, [this, session, quiet, t, first, p, tries = 0, text = first.typed]() mutable {
            if (!first.saved.isEmpty() && t) {               // a saved command: at an empty prompt, and with nobody else's words before it
                const std::optional<QString> there = t->screen().typed();
                if (!there && ++tries < 16) return quiet->start();
                quiet->deleteLater();
                if (there) return put(p.name, first.saved, text, first.run);
                return type(t, first.saved, text, false);    // a prompt that isn't known as one: typed in, and Enter is the person's
            }
            quiet->deleteLater();
            session->write(text.toUtf8());
            log(typedIn());
        });
    }
    connect(session, &ShellSession::opened, this, [this, t, p, secret, keep, round] {
        if (round > 0 && !secret.isEmpty()) serverSecretWorked(p, secret, keep);   // typed now, and it has worked
        else if (round > 0) emit SignIns::all().worked(p.name);                    // trusted now
        if (t) {
            t->setProperty("open", true);
            t->setFocus();
        }
        const auto& all = m_s.savedCommands.commands;
        if (std::any_of(all.cbegin(), all.cend(), [&p](const core::commands::Command& c) { return c.plan && c.plan->server == p.name; }) && !m_host->looking(p.name)) m_host->look(p.name, false);
        log(QString());
    });
    connect(session, &ShellSession::closed, this, [this, session, t, p, secret, first] {
        if (t) ended(t, session->wasCut() ? QStringLiteral("The connection broke off.") : QStringLiteral("The session has ended."), p, secret, true, first);
    });
    connect(session, &ShellSession::failed, this, [this, session, t, p, secret, first, round, keep](const QString& error, int hostKey, const QString& fp) {
        if (!t) return;
        if (hostKey == int(core::SshSession::HostKey::Changed) && round < 3) {
            core::SshProfile anew = p;
            const core::SshRoute route = session->route();         // (it goes while the window is open)
            const QString before = session->keyBefore();
            const bool yes = askNewKey(this, &anew, route, before, fp);
            if (!t) return;
            if (yes) start(t, anew, secret, true, first, round + 1, keep);
            else ended(t, QStringLiteral("Not connected: the server shows another key than before."), p, secret, false, first);
            return;
        }
        if (hostKey == int(core::SshSession::HostKey::Unknown) && round < 3) {
            if (askTrust(this, p, fp)) {
                if (t) start(t, p, secret, true, first, round + 1, keep);
                return;
            }
            if (t) ended(t, QStringLiteral("Not connected."), p, secret, false, first);
            return;
        } else if (round < 4 && secretHelps(p, error, secret)) {
            if (!secret.isEmpty()) forgetTypedSecret(p);
            if (const auto typed = askSecret(this, p, secret, round > 0, keep)) {
                if (t) start(t, p, typed->text, true, first, round + 1, typed->keep);
                return;
            }
            if (t) ended(t, QStringLiteral("Not signed in."), p, secret, false, first);
            return;
        }
        ended(t, QStringLiteral("Couldn't connect: %1").arg(error), p, secret, false, first);
    });
    connect(session, &QThread::finished, session, &QObject::deleteLater);
    session->start();
}

void ConsolePage::ended(TerminalWidget* term, const QString& why, const core::SshProfile& p, const QString& secret, bool accept, First first)
{
    const auto show = [this, term](bool over) {
        term->setProperty("ended", over);
        term->setProperty("open", false);
        term->setProperty("typed", QString());
        m_bar->setFaint(m_tabs->indexOf(term), over);
        showLock();
        emit badgeChanged();
        emit statusChanged();
    };
    show(true);
    term->feed(QStringLiteral("\r\n[%1 Press Enter to connect again.]\r\n").arg(why).toUtf8());
    first.typed.clear();
    first.saved.clear();
    auto* once = new QObject(term);
    connect(term, &TerminalWidget::send, once, [this, term, once, show, p, secret, accept, first](const QByteArray& typed) {
        if (!typed.contains('\r')) return;
        once->deleteLater();
        QObject::disconnect(term, nullptr, once, nullptr);
        show(false);
        term->feed(QStringLiteral("Connecting to %1 (%2@%3)…\r\n").arg(p.name, p.user, p.address()).toUtf8());
        start(term, p, secret, accept, first, 0);
    });
}

void ConsolePage::closeTab(int index, bool ask)
{
    QWidget* w = m_tabs->widget(index);
    if (!w) return;
    auto* term = qobject_cast<TerminalWidget*>(w);
    if (ask && term && w->property("open").toBool() && !term->screen().atPrompt()) {
        m_bar->setCurrent(index);                           // what is asked about is seen
        QPointer<QWidget> still(w);
        if (!asks::sure(this, {QStringLiteral("Close “%1” while something runs in it?").arg(w->property("title").toString()),
                               QStringLiteral("What runs there is ended with it."), QStringLiteral("Close Session"), true, QStringLiteral("Close Session")}) || !still) return;
        index = m_tabs->indexOf(w);
    }
    for (ShellSession* s : w->findChildren<ShellSession*>()) s->stop();
    m_tabs->removeWidget(w);
    m_bar->remove(index);
    w->deleteLater();
    showTab(m_bar->current());
    showEmpty();
    emit badgeChanged();
    emit statusChanged();
}

// Two sessions that go on nowhere, and the schedule's last results.
void ConsolePage::showSampleForScreenshot()
{
    if (m_s.servers.isEmpty()) {
        for (const QString& name : {QStringLiteral("Media Server"), QStringLiteral("Backup Server")}) {
            core::SshProfile p;
            p.name = name;
            p.host = name == QLatin1String("Media Server") ? QStringLiteral("media.local") : QStringLiteral("backup.local");
            p.user = QStringLiteral("sam");
            p.mediaFolder = QStringLiteral("/srv/media");
            m_s.servers << p;
        }
        serversChanged();
    }
    sampleCommands(m_s, *m_host);
    m_commands->refresh();
    for (int i = 0; i < qMin<qsizetype>(2, m_s.servers.size()); ++i) {
        const QString& name = m_s.servers.at(i).name;
        auto* term = new TerminalWidget;
        term->setProperty("title", name);
        term->setProperty("server", name);
        term->setProperty("open", true);
        term->setTextSize(m_s.consoleTextSize);
        connect(term, &TerminalWidget::send, term, [term](const QByteArray& keys) { term->feed(keys); });
        watchTyped(term);
        m_tabs->addWidget(term);
        m_bar->setText(m_bar->add(name, name), name, name, QStringLiteral("console"));
        term->feed(sampleSession());
    }
    m_bar->setCurrent(0);
    showTab(0);
    showEmpty();
    applyLook();
    m_commands->choose(QStringLiteral("00000001"));
    runSaved(QStringLiteral("00000001"));
    emit badgeChanged();
    emit statusChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// The saved commands

QString ConsolePage::serverNow() const
{
    const QWidget* w = m_tabs->currentWidget();
    if (w && !w->property("ended").toBool()) return w->property("server").toString();
    return m_servers->currentData().toString();
}

TerminalWidget* ConsolePage::sessionNow(const QString& server) const
{
    QWidget* w = m_tabs->currentWidget();
    return w && !w->property("ended").toBool() && w->property("server").toString() == server ? qobject_cast<TerminalWidget*>(w) : nullptr;
}

void ConsolePage::runSaved(const QString& id, bool onlyType)
{
    const core::commands::Command* c = m_s.savedCommands.find(id);
    if (!c) return;
    const QString server = serverNow();
    if (server.isEmpty()) return tell(QStringLiteral("Add a server first: a saved command runs there."), QStringLiteral("warn"), QStringLiteral("Add a Server"), [this] { emit serversWanted(); });
    if (const QString why = c->asks ? ReadOnly::why(server) : QString(); !why.isEmpty()) return tell(why, QStringLiteral("warn"));
    if (const QString why = core::commands::lineProblem(c->line); !why.isEmpty()) return fail(why);   // (the settings' file can have anything)
    if (core::commands::blanks(c->line).isEmpty()) return put(server, c->name, c->line, !onlyType && !c->asks);
    auto* d = new FillDialog(*c, server, *m_host, this);
    connect(d, &FillDialog::ready, this, [this, server, name = c->name, onlyType](const QString& line, bool run) { put(server, name, line, run && !onlyType); });
    d->open();
}

void ConsolePage::put(const QString& server, const QString& name, const QString& line, bool run)
{
    if (const QString why = core::commands::lineProblem(line); !why.isEmpty()) return fail(why);
    if (const QString why = run || core::commands::onlyReads(line) ? QString() : ReadOnly::why(server); !why.isEmpty()) return tell(why, QStringLiteral("warn"));
    const auto another = [this, server, name, line, run] {
        for (const core::SshProfile& p : std::as_const(m_s.servers))
            if (p.name == server) return openTab(p, p.name, {QString(), QString(), line, name, run});
        fail(QStringLiteral("%1 isn't in the list of servers any more.").arg(server));
    };
    TerminalWidget* term = sessionNow(server);
    if (!term) return another();
    if (!term->property("open").toBool()) return tell(QStringLiteral("The session is still connecting. Try again in a moment."), QStringLiteral("warn"));
    const std::optional<QString> there = term->screen().typed();
    const QString own = term->property("typedLine").toString();
    if (!there)
        return tell(QStringLiteral("“%1” isn't waiting for a command now.").arg(term->property("title").toString()), QStringLiteral("warn"), QStringLiteral("Open Another Session"), another);
    if (there->isEmpty()) return type(term, name, line, run);
    // A line that was put there from here and is still as it was gives way to the next one; the person's own only when they say so.
    const auto instead = [this, t = QPointer<TerminalWidget>(term), name, line, run] {
        if (!t || !t->property("open").toBool() || !t->screen().typed()) return;
        emit t->send(QByteArrayLiteral("\x05\x15"));        // to its end, and out with it
        type(t, name, line, run);
    };
    if (*there == own.simplified() || *there == own) return instead();
    tell(QStringLiteral("Something is typed there already: %1").arg(there->size() > 60 ? there->left(60) + QStringLiteral("…") : *there), QStringLiteral("warn"), QStringLiteral("Replace It"), instead);
}

void ConsolePage::type(TerminalWidget* term, const QString& name, const QString& line, bool run)
{
    untell();
    emit term->send(line.toUtf8() + (run ? QByteArrayLiteral("\r") : QByteArray()));
    term->setProperty("typed", run ? QString() : name);
    term->setProperty("typedLine", run ? QString() : line);
    term->setFocus();
    typedShown();
}

// Enter, Ctrl+C, Ctrl+D and Ctrl+U: what was typed in isn't there any more.
void ConsolePage::watchTyped(TerminalWidget* term)
{
    connect(term, &TerminalWidget::send, this, [this, term](const QByteArray& keys) {
        const bool gone = std::any_of(keys.cbegin(), keys.cend(), [](char c) { return c == '\r' || c == '\x03' || c == '\x04' || c == '\x15'; });
        if (gone && m_note->text() == typedIn()) log({});
        if (!gone || term->property("typed").toString().isEmpty()) return;
        term->setProperty("typed", QString());
        term->setProperty("typedLine", QString());
        typedShown();
    });
}

void ConsolePage::typedShown()
{
    if (!m_foot) return;
    const QWidget* w = m_tabs->currentWidget();
    const QString name = w ? w->property("typed").toString() : QString();
    if (!name.isEmpty()) m_typed->setText(QStringLiteral("“%1” is typed in. It runs when Enter is pressed.").arg(name));
    m_foot->setCurrentIndex(name.isEmpty() ? 0 : 1);
}

void ConsolePage::commandsChanged()
{
    m_saveTimer.start();
    showSigns();
}

void ConsolePage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (now - m_looked < 60 || m_host->sample()) return;
    m_looked = now;
    m_host->lookAll();
}

void ConsolePage::schedule(const QString& id)
{
    if (!m_s.savedCommands.find(id)) return;
    if (m_s.servers.isEmpty()) return tell(QStringLiteral("Add a server first: it runs the command at its times."), QStringLiteral("warn"), QStringLiteral("Add a Server"), [this] { emit serversWanted(); });
    auto* d = new PlanDialog(m_s, *m_host, id, serverNow(), this);
    connect(d, &PlanDialog::saved, this, &ConsolePage::commandsChanged);
    connect(d, &PlanDialog::outputWanted, this, &ConsolePage::showOutput);
    connect(d, &QDialog::accepted, this, [this, id] {
        const core::commands::Command* c = m_s.savedCommands.find(id);
        if (c && c->plan) tell(QStringLiteral("“%1” is on the schedule of %2.").arg(c->name, c->plan->server), QStringLiteral("ok"));
    });
    // Its runs were seen in there; the others' are told now.
    connect(d, &QDialog::finished, this, [this, id] {
        core::commands::Command* c = m_s.savedCommands.find(id);
        if (!c || !c->plan) return;
        const CommandHost::State* st = m_host->state(c->plan->server);
        const QList<core::cron::Run> runs = st ? st->runs.value(id) : QList<core::cron::Run>();
        for (const core::cron::Run& r : runs)
            if (!r.now) c->plan->told = qMax(c->plan->told, r.start);
        m_saveTimer.start();
        QTimer::singleShot(0, this, [this, server = c->plan->server] { tellRuns(server); });
    });
    d->open();
}

void ConsolePage::showOutput(const QString& id)
{
    const core::commands::Command* c = m_s.savedCommands.find(id);
    if (!c || !c->plan) return;
    const CommandHost::State* st = m_host->state(c->plan->server);
    const QList<core::cron::Run> runs = st ? st->runs.value(id) : QList<core::cron::Run>();
    if (runs.isEmpty()) return tell(st && st->looked ? QStringLiteral("“%1” hasn't run on its schedule yet.").arg(c->name) : QStringLiteral("%1 hasn't been asked yet: open a session, or On a Schedule….").arg(c->plan->server));
    QWidget* over = QApplication::activeModalWidget();
    auto* d = new OutputDialog(c->name, c->plan->server, runs, core::cron::zoneOf(st->look), over ? over : this);
    d->open();
}

// Turn Off (it stays here), or Remove (it goes from the list as well): its lines go from the server's schedule first.
void ConsolePage::takeOff(const QString& id, bool remove)
{
    const core::commands::Command* c = m_s.savedCommands.find(id);
    if (!c || !c->plan) return;
    const QString server = c->plan->server, name = c->name;
    const bool on = c->plan->on;
    const auto gone = [this, id] {
        auto& all = m_s.savedCommands.commands;
        all.removeIf([&id](const core::commands::Command& one) { return one.id == id; });
        m_commands->refresh();
        commandsChanged();
    };
    const auto here = [this, id, name, server, gone, remove](const QString& problem) {
        if (!remove) return fail(QStringLiteral("“%1” is still on the schedule of %2: %3").arg(name, server, problem));
        if (asks::sure(this, {QStringLiteral("Remove “%1” only here?").arg(name),
                              QStringLiteral("It couldn't be taken off the schedule of %1: %2\n\nIts lines stay there, and the server goes on running it.").arg(server, problem),
                              QStringLiteral("Remove Only Here"), true, QStringLiteral("Remove Command")}))
            gone();
    };
    if (const QString why = ReadOnly::why(server); !why.isEmpty() && (on || remove)) return tell(why, QStringLiteral("warn"));
    if (remove) {
        const core::SshProfile* p = m_host->profile(server);
        if (!p) return here(QStringLiteral("It isn't in the list of servers any more."));
        // As they are there, when that is known: somebody may have changed them, or taken them out.
        const CommandHost::State* s = m_host->state(server);
        const bool known = s && s->looked && s->look.ok;
        QByteArrayList lines;
        if (!known) lines << core::cron::commentFor(id, name, c->plan->line) << core::cron::callFor(id, c->plan->when);
        else
            for (const core::cron::Entry& e : core::cron::entries(s->look.table))
                if (e.id == id) lines << e.comment << e.call;
        lines.removeAll(QByteArray());
        const auto go = [this, id, name, server, gone, here](bool yes) {
            if (!yes) return;
            m_host->takeOut(server, id, true, [this, name, server, gone, here](const QString& problem) {
                if (!problem.isEmpty()) return here(problem);
                gone();
                tell(QStringLiteral("Removed “%1”, and its lines on %2.").arg(name, server), QStringLiteral("ok"));
            });
        };
        if (!lines.isEmpty() && (on || known)) return commanddialogs::askLines(this, QStringLiteral("Remove Command"), QStringLiteral("“%1” goes from this list, and these lines go out of the schedule (crontab) of %2 on %3:").arg(name, p->user, server), lines.join('\n'),
                                                QStringLiteral("Its last results there go too. Every other line in the schedule stays as it is."), QStringLiteral("Remove"), go);
        return go(asks::sure(this, {QStringLiteral("Remove “%1”?").arg(name), QStringLiteral("It goes from this list, and its last results go from %1.").arg(server), QStringLiteral("Remove"), false, QStringLiteral("Remove Command")}));
    }
    m_host->takeOut(server, id, false, [this, id, name, server, here](const QString& problem) {
        if (!problem.isEmpty()) return here(problem);
        if (core::commands::Command* c = m_s.savedCommands.find(id); c && c->plan) c->plan->on = false;
        commandsChanged();
        tell(QStringLiteral("“%1” is off: %2 doesn't run it any more. It stays here.").arg(name, server), QStringLiteral("ok"));
    });
}

void ConsolePage::showSigns()
{
    if (!m_host) return;
    QHash<QString, CommandsCard::Sign> all;
    for (const core::commands::Command& c : std::as_const(m_s.savedCommands.commands)) {
        if (!c.plan) continue;
        CommandsCard::Sign s;
        const QString& server = c.plan->server;
        const CommandHost::State* st = m_host->state(server);
        const auto there = m_host->there(c);
        const QString when = core::cron::words(core::cron::parse(c.plan->when));
        const core::commands::Filled now = core::commands::fill(c.line, c.plan->values);
        const QList<core::cron::Run> runs = st ? st->runs.value(c.id) : QList<core::cron::Run>();
        const auto warn = [&s](const QString& text) { s = {QStringLiteral("warn"), text}; };
        if (!m_host->profile(server)) warn(QStringLiteral("On the schedule of %1, which isn't in the list of servers any more.").arg(server));
        else if (there == CommandHost::There::Gone) warn(QStringLiteral("Its line isn't in the schedule of %1 any more: somebody took it out there, and it doesn't run.").arg(server));
        else if (there == CommandHost::There::Changed) warn(QStringLiteral("Its line in the schedule of %1 was changed there.").arg(server));
        else if (there == CommandHost::There::StillThere) warn(QStringLiteral("It is turned off here, but its line is still in the schedule of %1.").arg(server));
        else if (!c.plan->on) s = {QStringLiteral("off"), QStringLiteral("Its schedule is turned off.")};
        else if (now.line != c.plan->line) warn(QStringLiteral("%1 still runs it as it was before it was edited. On a Schedule… gives it the new line.").arg(server));
        else {
            s.tip = QStringLiteral("On a schedule: %1, on %2.").arg(when.left(1).toLower() + when.mid(1), server);
            if (!runs.isEmpty()) {
                const core::cron::Result r = core::cron::resultOf(runs.first());
                s.tip += QStringLiteral("\nLast run: %1. %2.").arg(core::cron::dayAndTime(QDateTime::fromSecsSinceEpoch(runs.first().start, core::cron::zoneOf(st->look))), r.text);
                if (r.tone == QLatin1String("warn")) s.tone = r.tone;
            }
        }
        all.insert(c.id, s);
    }
    m_commands->setSigns(all);
}

// What ran since the last look, as the schedule's window says it is to be told.
void ConsolePage::tellRuns(const QString& server)
{
    const CommandHost::State* st = m_host->state(server);
    if (!st || !st->looked || m_host->sample() || QApplication::activeModalWidget()) return;   // (under a window nobody reads it)
    QString text, tone, id;
    int more = 0;
    bool kept = false;
    for (core::commands::Command& c : m_s.savedCommands.commands) {
        if (!c.plan || c.plan->server != server) continue;
        for (const core::cron::Run& r : st->runs.value(c.id)) {
            if (r.now || r.start <= c.plan->told) continue;
            const core::cron::Result res = core::cron::resultOf(r);
            const bool bad = res.tone == QLatin1String("warn"), say = c.plan->tell == QLatin1String("always") || (bad && c.plan->tell == QLatin1String("fail"));
            if (!say) continue;
            if (!isVisible()) {                               // another page is open, or none: into the list of jobs, and told from there
                Jobs::Job j;
                j.id = QStringLiteral("schedule/%1/%2").arg(c.id).arg(r.start);
                j.page = this->key();
                j.icon = QStringLiteral("clock");
                j.title = c.name;
                Jobs::it()->set(this, j);
                const QString said = QStringLiteral("%1, %2: %3").arg(server, core::cron::dayAndTime(QDateTime::fromSecsSinceEpoch(r.start)), res.text);
                if (bad) Jobs::it()->failed(j.id, said, QStringLiteral("“%1” failed on its schedule").arg(c.name));
                else Jobs::it()->done(j.id, said, QStringLiteral("“%1” ran on its schedule").arg(c.name));
                break;                                        // (the newest is enough)
            }
            if (text.isEmpty() || (bad && tone == QLatin1String("ok"))) {
                text = QStringLiteral("“%1” ran on %2, %3: %4.").arg(c.name, server, core::cron::dayAndTime(QDateTime::fromSecsSinceEpoch(r.start)), res.text);
                tone = res.tone;
                id = c.id;
            }
            ++more;
        }
        for (const core::cron::Run& r : st->runs.value(c.id))
            if (!r.now && r.start > c.plan->told) {
                c.plan->told = r.start;
                kept = true;
            }
    }
    if (kept) m_saveTimer.start();
    if (text.isEmpty()) return;
    if (more > 1) text += QStringLiteral(" And %1.").arg(more == 2 ? QStringLiteral("one more run") : QStringLiteral("%1 more runs").arg(more - 1));
    tell(text, tone, QStringLiteral("Show Output…"), [this, id] { showOutput(id); });
}
