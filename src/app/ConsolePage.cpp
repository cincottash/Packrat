#include "ConsolePage.h"

#include "MenuHelp.h"
#include "PathCombo.h"
#include "Net.h"
#include "ShellSession.h"
#include "SshConnection.h"
#include "TerminalWidget.h"
#include "Themes.h"
#include "core/Format.h"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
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
    fl->setStackingMode(QStackedLayout::StackAll);
    m_tabs = new QTabWidget;
    m_tabs->setTabsClosable(true);
    m_tabs->setDocumentMode(true);
    m_empty = new QLabel(QStringLiteral("No Sessions Open"));
    m_empty->setObjectName(QStringLiteral("emptyText"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setAttribute(Qt::WA_TransparentForMouseEvents);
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
        menus::setAvailable(a.at(0), m_openBtn->isEnabled(), QStringLiteral("Add a server on the Files page first."));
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
    m_openBtn->setEnabled(!m_s.servers.isEmpty());
    m_note->setText(m_s.servers.isEmpty() ? QStringLiteral("Add a server on the Files page first.") : QString());
    const int i = m_servers->findData(m_s.currentServer);
    if (i >= 0) m_servers->setCurrentIndex(i);
}

int ConsolePage::sessionCount() const { return m_tabs->count(); }
QString ConsolePage::badge() const { return m_tabs->count() > 0 ? core::fmt::count(m_tabs->count()) : QString(); }
QString ConsolePage::statusText() const
{
    return m_tabs->count() > 0 ? QStringLiteral("● %1 Open").arg(core::fmt::countOf(m_tabs->count(), QStringLiteral("Session"), QStringLiteral("Sessions")))
                               : QStringLiteral("● Ready");
}

void ConsolePage::applyLook()
{
    const themes::Theme& t = themes::forChoice(m_s.theme);
    QColor sel(t.c(QStringLiteral("accent")));
    sel.setAlpha(120);
    for (TerminalWidget* term : findChildren<TerminalWidget*>())
        term->setColors(QColor(t.c(QStringLiteral("text"))), QColor(t.c(QStringLiteral("log_bg"))), sel);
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
    const int i = m_tabs->addTab(term, title);
    m_tabs->setCurrentIndex(i);
    m_empty->hide();
    applyLook();
    term->feed(QStringLiteral("Connecting to %1 (%2@%3)…\r\n").arg(p.name, p.user, p.address()).toUtf8());
    start(term, p, secrets::load(serverSecretName(p)), false, first, 0);
    emit badgeChanged();
    emit statusChanged();
}

void ConsolePage::start(TerminalWidget* term, const core::SshProfile& p, const QString& secret, bool accept, const First& first, int round)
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
    connect(session, &ShellSession::opened, this, [this, t] {
        if (t) t->setFocus();
        log(QString());
    });
    connect(session, &ShellSession::closed, this, [t] {
        if (t) t->feed(QByteArrayLiteral("\r\n[The session has ended. Close the tab, or open a new one.]\r\n"));
    });
    connect(session, &ShellSession::failed, this, [this, t, p, secret, first, round](const QString& error, int hostKey, const QString& fp) {
        if (!t) return;
        if (hostKey == int(core::SshSession::HostKey::Unknown) && round < 3) {
            QMessageBox box(QMessageBox::Question, QStringLiteral("Trust This Server?"), QStringLiteral("First connection to %1 (%2).").arg(p.name, p.address()),
                            QMessageBox::NoButton, this);
            box.setInformativeText(QStringLiteral("Its key is %1. Trust it from now on? If the key ever changes, the app warns and "
                                                  "won't connect.").arg(fp));
            QPushButton* yes = box.addButton(QStringLiteral("Trust and Connect"), QMessageBox::AcceptRole);
            box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
            box.exec();
            if (box.clickedButton() == yes) {
                start(t, p, secret, true, first, round + 1);
                return;
            }
        } else if (round < 3 && ((p.auth == QLatin1String("password") && error.contains(QLatin1String("password"))) ||
                                 (p.auth == QLatin1String("key") && error.contains(QLatin1String("didn't accept the key")) && secret.isEmpty()))) {
            bool ok = false;
            const QString what = p.auth == QLatin1String("password") ? QStringLiteral("Password") : QStringLiteral("Key Passphrase");
            const QString typed = QInputDialog::getText(this, what, QStringLiteral("%1 for %2@%3:").arg(what, p.user, p.address()), QLineEdit::Password, QString(), &ok);
            if (ok && !typed.isEmpty()) {
                if (QMessageBox::question(this, QStringLiteral("Keep It?"), QStringLiteral("Keep the %1 in %2 for next time?").arg(what.toLower(), secrets::where()))
                    == QMessageBox::Yes)
                    secrets::save(serverSecretName(p), typed);
                start(t, p, typed, true, first, round + 1);
                return;
            }
        }
        t->feed((QStringLiteral("Couldn't connect: %1\r\n").arg(error)).toUtf8());
    });
    connect(session, &QThread::finished, session, &QObject::deleteLater);
    session->start();
}

void ConsolePage::closeTab(int index)
{
    QWidget* w = m_tabs->widget(index);
    if (!w) return;
    for (ShellSession* s : w->findChildren<ShellSession*>()) s->stop();
    m_tabs->removeTab(index);
    w->deleteLater();
    m_empty->setVisible(m_tabs->count() == 0);
    emit badgeChanged();
    emit statusChanged();
}
