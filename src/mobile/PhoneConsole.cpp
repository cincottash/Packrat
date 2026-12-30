#include "PhoneConsole.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QTimer>

namespace {
constexpr int kAgainMs = 1500;          // the phone's network needs a moment after a pause
constexpr int kStableMs = 5000;         // a session that broke sooner than this isn't begun again by itself
}

PhoneConsole::PhoneConsole(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_ask(std::move(ask))
{
    m_term.changed = [this] {
        if (m_term.hasSelection() != m_hadSelection) {
            m_hadSelection = !m_hadSelection;
            emit selectionChanged();
        }
        emit screenChanged();
    };
    m_term.send = [this](const QByteArray& d) {
        if (m_session) m_session->write(d);
    };
    m_quiet.setSingleShot(true);
    m_quiet.setInterval(500);
    connect(&m_quiet, &QTimer::timeout, this, [this] {
        if (m_state == QLatin1String("open") && !m_later.isEmpty()) m_term.paste(m_later);
        m_later.clear();
    });
    connect(&store, &PhoneStore::commandsChanged, this, &PhoneConsole::commandsChanged);
    connect(&store, &PhoneStore::currentChanged, this, &PhoneConsole::end);   // another server: another console
    connect(&server, &PhoneServer::disconnected, this, &PhoneConsole::hangUp);
    // The connection was found broken: this one, over the same network, is too.
    connect(&server, &PhoneServer::changed, this, [this] {
        if (m_server.state() == PhoneServer::State::Connecting && m_state == QLatin1String("open") && m_session) m_session->stop();
    });
}

PhoneConsole::~PhoneConsole()
{
    if (m_session) {
        m_session->disconnect(this);
        m_session->stop();
        m_session->wait(5000);
        delete m_session;
    }
}

void PhoneConsole::setState(const QString& s)
{
    if (s == m_state) return;
    m_state = s;
    emit stateChanged();
}

void PhoneConsole::start()
{
    if (m_state == QLatin1String("open") || m_state == QLatin1String("connecting")) return;
    startAt(QString());
}

void PhoneConsole::startAt(const QString& folder)
{
    if (!m_server.isOn()) {
        emit said(QStringLiteral("Not connected."));
        return;
    }
    if (m_state == QLatin1String("open")) {   // the session there goes to the folder
        if (!folder.isEmpty()) runLine(QStringLiteral("cd %1").arg(core::shellQuote(folder)));
        return;
    }
    if (m_state != QLatin1String("connecting")) begin(folder, QString());
}

// A line run in the session that's open. Something typed there and not run yet goes first (Ctrl+E, Ctrl+U: to its end,
// then all of it), else the two would run as one. Enter is a key of its own: in a paste, a shell only shows it.
void PhoneConsole::runLine(const QString& line)
{
    m_term.scrollToBottom();
    if (m_term.usesWholeScreen()) {
        emit said(QStringLiteral("A program is open in the console: close it first."));
        return;
    }
    if (m_session) m_session->write(QByteArrayLiteral("\x05\x15"));
    m_term.paste(line);
    m_term.key(Qt::Key_Return, {}, {});
}

void PhoneConsole::startInside(const QString& command)
{
    if (!m_server.isOn()) emit said(QStringLiteral("Not connected."));
    else if (m_state == QLatin1String("open")) runLine(command);
    else if (m_state != QLatin1String("connecting")) begin(QString(), command);
}

void PhoneConsole::begin(const QString& folder, const QString& command)
{
    core::SshProfile p = m_server.signInProfile();
    if (m_server.throughTailscale()) p.host.clear();   // the way that works now
    m_term.feed(m_state == QLatin1String("closed") ? QByteArrayLiteral("\x1b[3J\x1b[2J\x1b[H") : QByteArrayLiteral("\r\n"));
    m_term.feed(QStringLiteral("Connecting to %1…\r\n").arg(p.name).toUtf8());
    m_term.scrollToBottom();
    m_cut = false;
    m_openSince = 0;
    m_command = command;
    auto* s = new ShellSession(p, QString(), false, folder);
    if (!command.isEmpty()) s->setFirstCommand(command);
    m_session = s;
    s->setResting(m_resting);
    s->resizeTerminal(m_term.columns(), m_term.rows());
    setState(QStringLiteral("connecting"));
    connect(s, &ShellSession::output, this, [this, s](const QByteArray& d) {
        if (s != m_session) return;
        m_term.feed(d);
        if (!m_later.isEmpty()) m_quiet.start();
    });
    connect(s, &ShellSession::opened, this, [this, s] {
        if (s != m_session) return;
        m_openSince = QDateTime::currentMSecsSinceEpoch();
        setState(QStringLiteral("open"));
    });
    auto over = [this, s](const QString& why) {
        if (s != m_session) return;
        m_session.clear();
        m_term.feed(QStringLiteral("\x1b[?1049l\r\n%1\r\n").arg(why).toUtf8());   // out of a full-screen program's screen
        setState(m_cut ? QStringLiteral("connecting") : QStringLiteral("ended"));
    };
    connect(s, &ShellSession::closed, this, [this, s, over] {
        if (!s->wasCut()) return over(QStringLiteral("[The session has ended.]"));
        // From Android 15 on, the phone cuts an app's connections 5 seconds after another app came in front of it.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const bool away = m_resting || (m_backAt && now - m_backAt < 15000);
        m_cut = m_openSince && now - m_openSince > kStableMs;
        over(away ? QStringLiteral("[Cut while " APP_NAME " was in the background.]") : QStringLiteral("[The connection was cut.]"));
        if (m_cut && !m_resting) QTimer::singleShot(kAgainMs, this, &PhoneConsole::beginAgain);
    });
    connect(s, &ShellSession::failed, this, [over](const QString& error) { over(QStringLiteral("[Couldn't connect: %1]").arg(error)); });
    connect(s, &QThread::finished, s, &QObject::deleteLater);
    s->start();
}

void PhoneConsole::end()
{
    if (m_session) {
        ShellSession* s = m_session;
        m_session.clear();
        s->disconnect(this);
        s->stop();   // it deletes itself when it has finished
    }
    m_cut = false;
    m_later.clear();
    m_term.selectNothing();
    m_term.feed(QByteArrayLiteral("\x1b[?1049l\x1b[3J\x1b[2J\x1b[H"));
    m_term.forgetScrollback();
    setCtrl(false);
    setState(QStringLiteral("closed"));
}

void PhoneConsole::hangUp()
{
    if (m_state != QLatin1String("open") && m_state != QLatin1String("connecting")) return;
    if (m_session) {
        ShellSession* s = m_session;
        m_session.clear();
        s->disconnect(this);
        s->stop();
    }
    m_cut = false;
    m_later.clear();
    m_term.feed(QByteArrayLiteral("\x1b[?1049l\r\n[Disconnected.]\r\n"));
    setState(QStringLiteral("ended"));
}

void PhoneConsole::beginAgain()
{
    if (m_cut && !m_session && !m_resting) begin(QString(), m_command);
}

void PhoneConsole::setResting(bool on)
{
    if (m_resting && !on) {
        m_backAt = QDateTime::currentMSecsSinceEpoch();
        if (m_cut) QTimer::singleShot(kAgainMs, this, &PhoneConsole::beginAgain);
    }
    m_resting = on;
    if (m_session) m_session->setResting(on);
}

void PhoneConsole::resized()
{
    if (m_session) m_session->resizeTerminal(m_term.columns(), m_term.rows());
}

void PhoneConsole::setCtrl(bool on)
{
    if (on == m_ctrl) return;
    m_ctrl = on;
    emit ctrlChanged();
}

void PhoneConsole::pressed(int k, Qt::KeyboardModifiers m, const QString& text)
{
    if (m_state != QLatin1String("open")) return;
    if (m_ctrl) m |= Qt::ControlModifier;
    if (m_term.key(k, m, text)) setCtrl(false);
}

void PhoneConsole::typed(const QString& text)
{
    for (const char32_t c : text.toUcs4()) {
        const char32_t upper = c >= U'a' && c <= U'z' ? c - 32 : c;
        if (c == U'\n' || c == U'\r') {
            pressed(Qt::Key_Return, {}, {});
        } else if (c == U'\t') {
            pressed(Qt::Key_Tab, {}, {});
        } else if (m_ctrl && upper >= U'A' && upper <= U'Z') {
            pressed(Qt::Key_A + int(upper - U'A'), {}, {});
        } else {
            setCtrl(false);
            if (m_state == QLatin1String("open")) m_term.key(0, {}, QString::fromUcs4(&c, 1));
        }
    }
}

void PhoneConsole::key(const QString& name)
{
    static const QHash<QString, int> keys{
        {QStringLiteral("esc"), Qt::Key_Escape}, {QStringLiteral("tab"), Qt::Key_Tab},   {QStringLiteral("up"), Qt::Key_Up},
        {QStringLiteral("down"), Qt::Key_Down},  {QStringLiteral("left"), Qt::Key_Left}, {QStringLiteral("right"), Qt::Key_Right},
        {QStringLiteral("home"), Qt::Key_Home},  {QStringLiteral("end"), Qt::Key_End},   {QStringLiteral("pageup"), Qt::Key_PageUp},
        {QStringLiteral("pagedown"), Qt::Key_PageDown}, {QStringLiteral("enter"), Qt::Key_Return}, {QStringLiteral("backspace"), Qt::Key_Backspace}};
    if (name == QLatin1String("ctrl")) return setCtrl(!m_ctrl);
    if (keys.contains(name)) return pressed(keys.value(name), {}, {});
    typed(name);
}

void PhoneConsole::paste()
{
    const QString t = QGuiApplication::clipboard()->text();
    if (m_state == QLatin1String("open") && !t.isEmpty()) m_term.paste(t);
}

void PhoneConsole::copySelection()
{
    const QString t = m_term.selectedText();
    if (t.isEmpty()) return;
    QGuiApplication::clipboard()->setText(t);
    m_term.selectNothing();
    emit said(QStringLiteral("Copied."));
}

void PhoneConsole::copyAll()
{
    QGuiApplication::clipboard()->setText(m_term.allText());
    m_term.selectNothing();
    emit said(QStringLiteral("Everything in the console was copied."));
}

QVariantList PhoneConsole::commands() const
{
    QVariantList l;
    for (const SavedCommand& c : m_store.commands()) l << QVariantMap{{QStringLiteral("name"), c.name}, {QStringLiteral("command"), c.command}};
    return l;
}

void PhoneConsole::useCommand(int index)
{
    const QList<SavedCommand> l = m_store.commands();
    if (index < 0 || index >= l.size()) return;
    if (m_state != QLatin1String("open")) {
        emit said(QStringLiteral("The console isn't connected."));
        return;
    }
    m_term.scrollToBottom();
    m_term.paste(l.at(index).command);
}

void PhoneConsole::typeLater(const QString& command)
{
    if (m_state != QLatin1String("open")) {
        m_later = command;
        return;
    }
    m_term.scrollToBottom();
    m_term.paste(command);
}

void PhoneConsole::addCommand()
{
    m_ask(Question{QStringLiteral("Save a Command"), QStringLiteral("Tapping it later types it in; it runs when you press Enter."), QStringLiteral("text"), {},
                   {QStringLiteral("Save"), QStringLiteral("Cancel")}, false,
                   [](const QString& typed) { return typed.trimmed().isEmpty() ? QStringLiteral("Type a command.") : QString(); }, {}},
          [this](int button, const QString& typed) {
              const QString c = typed.trimmed();
              if (button != 0 || c.isEmpty()) return;
              QList<SavedCommand> l = m_store.commands();
              l << SavedCommand{QString(), c};
              m_store.setCommands(l);
          });
}

void PhoneConsole::removeCommand(int index)
{
    QList<SavedCommand> l = m_store.commands();
    if (index < 0 || index >= l.size()) return;
    l.removeAt(index);
    m_store.setCommands(l);
}
