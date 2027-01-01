#include "Notice.h"

#include "TailscaleStart.h"
#include "Fixes.h"
#include "core/Ssh.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

Notice::Notice(QWidget* parent) : QWidget(parent)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 24, 24, 24);
    v->setSpacing(10);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("folderTitle"));
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("emptyText"));
    m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);   // (an error can be copied)
    m_text->setMaximumWidth(720);
    v->addStretch(2);
    for (QLabel* l : {m_title, m_text}) {
        l->setAlignment(Qt::AlignCenter);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
    }
    v->addWidget(m_title);
    auto* middle = new QHBoxLayout;   // the text's lines aren't as long as a wide window
    middle->addStretch(1);
    middle->addWidget(m_text, 20);
    middle->addStretch(1);
    v->addLayout(middle);
    m_row = new QHBoxLayout;
    m_row->setContentsMargins(0, 8, 0, 0);
    m_row->setSpacing(8);
    m_row->addStretch(1);
    m_row->addStretch(1);
    v->addLayout(m_row);
    v->addStretch(3);
    connect(TailscaleStart::it(), &TailscaleStart::changed, this, [this] {
        if (m_aboutServer) sayServer(Server(m_said));
    });
    connect(TailscaleStart::it(), &TailscaleStart::ended, this, [this](bool ok, const QString& why) {
        if (!std::exchange(m_startedHere, false) || !m_aboutServer) return;
        if (ok && m_said.connectNow) return std::function<void()>(m_said.connectNow)();
        if (!why.isEmpty()) m_said.error = why;
        sayServer(Server(m_said));
    });
}

bool Notice::sayTailscale(const Server& s, const Button& edit)
{
    const QString name = s.server->name;
    // Only when it's the Tailscale address that nothing answered at (not a refused password, or another machine's key).
    QString tail;
    bool only = true;
    for (const core::SshRoute& r : s.server->routes()) {
        if (r.tailscale || TailscaleStart::isAddress(r.host)) tail = r.host;
        else only = false;
    }
    if (tail.isEmpty() || s.error.startsWith(QLatin1String("Another machine"))) return false;
    if (!s.error.contains(tail + QLatin1String(" doesn't answer")) && !s.error.contains(tail + QLatin1String(" can't be found"))) return false;
    TailscaleStart* t = TailscaleStart::it();
    if (t->isWaiting() && m_startedHere) {
        say(QStringLiteral("Starting Tailscale…"), TailscaleStart::waitingText() + QStringLiteral("\n%1 is connected as soon as it's ready.").arg(name),
            {{QStringLiteral("Stop Waiting"), [t] { t->stopWaiting(); }, QStringLiteral("Tailscale goes on starting; %1 isn't connected.").arg(name)}});
        return true;
    }
    t->look();
    const bool off = t->state() == TailscaleStart::State::Off;
    if (!off && !TailscaleStart::canStart(t->state())) return false;
    const QString reached = only ? QStringLiteral("%1 is reached through Tailscale, and Tailscale %2 on this computer.")
                                 : QStringLiteral("%1 didn't answer at its home address. Away from home it's reached through Tailscale, and Tailscale %2 on this computer.");
    say(QStringLiteral("Couldn't Connect to %1").arg(name), reached.arg(name, off ? QStringLiteral("isn't connected") : QStringLiteral("isn't started")),
        {{off ? QStringLiteral("Connect Tailscale") : QStringLiteral("Start Tailscale"),
          [this, t] {
              m_startedHere = true;
              t->start();
          },
          off ? QStringLiteral("Connects Tailscale, then %1.").arg(name) : TailscaleStart::tip(t->state())},
         {QStringLiteral("Try Again"), s.connectNow},
         edit});
    return true;
}

void Notice::sayServer(const Server& s)
{
    if (s.server && s.server != &m_profile) m_profile = *s.server;   // (the page's own may be gone when Tailscale answers)
    m_said = s;
    m_said.server = s.server ? &m_profile : nullptr;
    sayIt(m_said);
    m_aboutServer = true;
}

void Notice::sayIt(const Server& s)
{
    const Button guide{QStringLiteral("Show Me How"), s.guide, QStringLiteral("The guide: connecting a server step by step")};
    if (!s.server) {
        say(QStringLiteral("No Server Yet"), s.what + QStringLiteral("\n\nAdd the server your media is on: its address, your user name, and a password or key."),
            {{QStringLiteral("Add a Server…"), s.add}, guide});
        return;
    }
    const QString name = s.server->name;
    // What was wrong names a field of it: that one has the keyboard.
    const fixes::Place wrong = fixes::find(s.error);
    const auto there = [wrong, name, this] {
        fixes::Place p = wrong;
        p.server = name;
        fixes::go(p, this);
    };
    const Button edit{QStringLiteral("Edit Server…"), fixes::isServers(wrong.at) ? std::function<void()>(there) : s.edit, QStringLiteral("Its address, user name, password or key")};
    if (s.connecting)
        say(QStringLiteral("Connecting to %1…").arg(name), QStringLiteral("%1@%2").arg(s.server->user, s.server->address()));
    else if (s.firstTime)
        say(QStringLiteral("First Connection to %1").arg(name),
            QStringLiteral(APP_NAME " hasn't been connected to it before. It shows you the server's key once and asks whether to trust it."),
            {{QStringLiteral("Connect…"), s.connectNow}, edit});
    else if (s.asksSecret)
        say(QStringLiteral("Sign In to %1").arg(name),
            !s.error.isEmpty() ? s.error
            : s.server->auth == QLatin1String("password") ? QStringLiteral("%1 asks for %2's password.").arg(name, s.server->user)
                                                          : QStringLiteral("The SSH key for %1 asks for its passphrase, or it isn't set up yet.").arg(name),
            {{QStringLiteral("Sign In…"), s.connectNow}, edit, guide}, !s.error.isEmpty());
    else if (!s.error.isEmpty() && sayTailscale(s, edit))
        return;
    else if (!s.error.isEmpty())
        say(QStringLiteral("Couldn't Connect to %1").arg(name), s.error, {{QStringLiteral("Try Again"), s.connectNow}, edit, guide}, true);
    else
        say(name, s.what.isEmpty() ? QStringLiteral("%1@%2, not connected").arg(s.server->user, s.server->address()) : s.what,
            {{QStringLiteral("Connect"), s.connectNow}, edit, guide});
}

QString Notice::title() const { return m_title->text(); }
QString Notice::text() const { return m_text->text(); }

void Notice::say(const QString& title, const QString& text, const QList<Button>& given, bool bad)
{
    m_aboutServer = false;
    QList<Button> buttons = given;
    if (buttons.isEmpty())
        if (const fixes::Place p = fixes::find(text)) buttons << Button{fixes::words(p.at), [this, p] { fixes::go(p, this); }, {}};
    m_title->setText(title);
    m_title->setVisible(!title.isEmpty());
    m_text->setText(text);
    m_text->setVisible(!text.isEmpty());
    const QString tone = bad ? QStringLiteral("err") : QString();
    if (m_text->property("tone").toString() != tone) {
        m_text->setProperty("tone", tone);
        m_text->style()->unpolish(m_text);
        m_text->style()->polish(m_text);
    }
    // The buttons stay the same widgets while their number does: one that is being pressed or has the focus isn't
    // taken away by the page's next look.
    while (m_buttons.size() > buttons.size()) {
        QPushButton* b = m_buttons.takeLast();
        m_row->removeWidget(b);
        b->hide();
        b->setParent(nullptr);
        b->deleteLater();
    }
    while (m_buttons.size() < buttons.size()) {
        auto* b = new QPushButton;
        const int i = int(m_buttons.size());
        if (i == 0) b->setObjectName(QStringLiteral("primary"));
        connect(b, &QPushButton::clicked, this, [this, i] {
            if (i < m_does.size() && m_does.at(i).run) std::function<void()>(m_does.at(i).run)();   // (it may say something else)
        });
        m_row->insertWidget(m_row->count() - 1, b);
        m_buttons << b;
        b->show();
    }
    m_does = buttons;
    for (int i = 0; i < buttons.size(); ++i) {
        m_buttons.at(i)->setText(buttons.at(i).text);
        m_buttons.at(i)->setToolTip(buttons.at(i).tip);
        m_buttons.at(i)->setEnabled(buttons.at(i).on);
    }
}
