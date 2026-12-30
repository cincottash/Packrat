#include "ConsolePage.h"

#include "AppData.h"
#include "FileIcons.h"
#include "ReadOnly.h"
#include "Asks.h"
#include "FilesChrome.h"
#include "MenuHelp.h"
#include "PathCombo.h"
#include "ServerDialog.h"
#include "Net.h"
#include "Notice.h"
#include "ShellSession.h"
#include "SshConnection.h"
#include "TerminalWidget.h"
#include "Themes.h"
#include "core/Format.h"

#include <QComboBox>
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

ConsolePage::ConsolePage(Settings& s, QWidget* parent) : Page(parent), m_s(s)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(10);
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
        showLock();
    });
    m_tabs = new QStackedWidget;
    m_tabs->setObjectName(QStringLiteral("terminals"));
    m_tabs->setContentsMargins(8, 6, 8, 6);
    sl->addWidget(m_tabs, 1);
    m_empty = new Notice;
    fl->addWidget(sessions);
    fl->addWidget(m_empty);
    v->addWidget(frame, 1);
    auto* hint = new QLabel(QStringLiteral("Ctrl+Shift+C copies what's selected, Ctrl+Shift+V pastes, Shift+Page Up scrolls back, Ctrl and the wheel changes the text's size. "
                                           "Every other key goes to the server."));
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    v->addWidget(hint);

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
    });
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
}

void ConsolePage::takeKeyboard()
{
    if (QWidget* w = m_tabs->currentWidget()) w->setFocus(Qt::OtherFocusReason);
    else if (m_openBtn->isEnabled()) m_openBtn->setFocus(Qt::OtherFocusReason);
}

void ConsolePage::log(const QString& text, bool) { m_note->setText(text); }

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
        connect(quiet, &QTimer::timeout, this, [this, session, quiet, text = first.typed] {
            quiet->deleteLater();
            session->write(text.toUtf8());
            log(QStringLiteral("The command is typed in. Press Enter to run it."));
        });
    }
    connect(session, &ShellSession::opened, this, [this, t, p, secret, keep, round] {
        if (round > 0 && !secret.isEmpty()) serverSecretWorked(p, secret, keep);   // typed now, and it has worked
        if (t) {
            t->setProperty("open", true);
            t->setFocus();
        }
        log(QString());
    });
    connect(session, &ShellSession::closed, this, [this, session, t, p, secret, first] {
        if (t) ended(t, session->wasCut() ? QStringLiteral("The connection broke off.") : QStringLiteral("The session has ended."), p, secret, true, first);
    });
    connect(session, &ShellSession::failed, this, [this, t, p, secret, first, round, keep](const QString& error, int hostKey, const QString& fp) {
        if (!t) return;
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
        m_bar->setFaint(m_tabs->indexOf(term), over);
        showLock();
        emit badgeChanged();
        emit statusChanged();
    };
    show(true);
    term->feed(QStringLiteral("\r\n[%1 Press Enter to connect again.]\r\n").arg(why).toUtf8());
    first.typed.clear();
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
