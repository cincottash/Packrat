#include "ConsolePage.h"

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
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QStackedLayout>
#include <QTabBar>
#include <QTabWidget>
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
    v->addLayout(bar);

    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("card"));
    auto* fl = new QStackedLayout(frame);
    m_tabs = new QTabWidget;
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->setDrawBase(false);   // (a line across the whole card)
    m_empty = new Notice;
    fl->addWidget(m_tabs);
    fl->addWidget(m_empty);
    v->addWidget(frame, 1);
    auto* hint = new QLabel(QStringLiteral("Ctrl+Shift+C copies what's selected, Ctrl+Shift+V pastes, Shift+Page Up scrolls back. "
                                           "Every other key goes to the server."));
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    v->addWidget(hint);

    connect(m_openBtn, &QPushButton::clicked, this, [this] {
        const QString name = m_servers->currentData().toString();
        for (const core::SshProfile& p : m_s.servers)
            if (p.name == name) openSession(p);
    });
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &ConsolePage::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this] {
        if (QWidget* w = m_tabs->currentWidget()) w->setFocus();
    });

    m_menu = new QMenu(QStringLiteral("&Console"), this);
    m_menu->addAction(QStringLiteral("&Open Session"), this, [this] { m_openBtn->click(); })->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
    m_menu->addAction(QStringLiteral("&Close Session"), this, [this] {
        if (m_tabs->count() > 0) closeTab(m_tabs->currentIndex());
    })->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+W")));
    // Greyed-out commands say why (hovered); they work again when the menu closes.
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        menus::setAvailable(a.at(0), m_openBtn->isEnabled(), QStringLiteral("Add a server first."));
        menus::setAvailable(a.at(1), m_tabs->count() > 0, QStringLiteral("No session is open."));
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
    static_cast<QStackedLayout*>(m_empty->parentWidget()->layout())->setCurrentWidget(m_tabs->count() ? static_cast<QWidget*>(m_tabs) : m_empty);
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
    const themes::Theme& t = themes::forChoice(m_s.theme);
    QColor sel(t.c(QStringLiteral("accent")));
    sel.setAlpha(120);
    for (TerminalWidget* term : findChildren<TerminalWidget*>())
        term->setColors(QColor(t.c(QStringLiteral("text"))), QColor(t.c(QStringLiteral("log_bg"))), sel);
}

void ConsolePage::takeKeyboard()
{
    if (QWidget* w = m_tabs->currentWidget()) w->setFocus(Qt::OtherFocusReason);
    else if (m_openBtn->isEnabled()) m_openBtn->setFocus(Qt::OtherFocusReason);
}

void ConsolePage::log(const QString& text, bool) { m_note->setText(text); }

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
    const int i = m_tabs->addTab(term, name.replace(QLatin1Char('&'), QLatin1String("&&")));   // a name's & is no shortcut
    m_tabs->setCurrentIndex(i);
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
        if (i >= 0 && !title.isEmpty()) m_tabs->setTabToolTip(i, title);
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
        if (t) t->setFocus();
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
        m_tabs->tabBar()->setTabTextColor(m_tabs->indexOf(term), over ? m_tabs->palette().color(QPalette::PlaceholderText) : QColor());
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

void ConsolePage::closeTab(int index)
{
    QWidget* w = m_tabs->widget(index);
    if (!w) return;
    for (ShellSession* s : w->findChildren<ShellSession*>()) s->stop();
    m_tabs->removeTab(index);
    w->deleteLater();
    showEmpty();
    emit badgeChanged();
    emit statusChanged();
}
