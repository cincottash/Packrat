#include "TailscaleStart.h"

#include "NetworkPage.h"
#include "RunTool.h"

#include <QCoreApplication>
#include <QHostAddress>

namespace {
#ifdef Q_OS_WIN
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif
}  // namespace

TailscaleStart* TailscaleStart::it()
{
    static auto* one = new TailscaleStart(qApp);
    return one;
}

TailscaleStart::TailscaleStart(QObject* parent) : QObject(parent)
{
    connect(&m_start, &QuietStart::ended, this, [this](QuietStart::End end) {
        emit changed();
        if (end == QuietStart::End::Ready) emit ended(m_why.isEmpty(), m_why);
        else if (end == QuietStart::End::TooLong) emit ended(false, QStringLiteral("Tailscale was started, but it isn't connected after %1 seconds. Its own window may say why.").arg(QuietStart::seconds()));
        else emit ended(false, {});
    });
}

TailscaleStart::State TailscaleStart::of(const core::TailscaleStatus& s)
{
    if (!s.ok) {
        if (s.error.contains(QLatin1String("isn't running"))) return State::NoService;
        return NetworkPage::tailscaleTool().isEmpty() ? State::NotInstalled : State::Unknown;
    }
    if (s.state == QLatin1String("Running")) return State::On;
    if (s.state == QLatin1String("Stopped")) return State::Off;
    if (s.state == QLatin1String("NeedsLogin")) return State::SignIn;
    if (s.state == QLatin1String("NeedsMachineAuth")) return State::Approval;
    if (s.state == QLatin1String("InUseOtherUser")) return State::OtherUser;
    if (s.state == QLatin1String("NoState") && kWindows && !QuietStart::runs(QuietStart::tailscale())) return State::NoApp;
    return s.state == QLatin1String("NoState") || s.state == QLatin1String("Starting") ? State::Starting : State::Unknown;
}

QString TailscaleStart::words(State s)
{
    switch (s) {
    case State::On: return QStringLiteral("Connected");
    case State::Off: return QStringLiteral("Not Connected");
    case State::SignIn: return QStringLiteral("Not Signed In");
    case State::NoApp:
    case State::NoService: return QStringLiteral("Not Started");
    case State::Starting: return QStringLiteral("Starting…");
    case State::Approval: return QStringLiteral("Waiting for Approval");
    case State::OtherUser: return QStringLiteral("In Use by Another User");
    case State::NotInstalled: return QStringLiteral("Not Installed");
    case State::Unknown: break;
    }
    return QStringLiteral("Not Connected");
}

QString TailscaleStart::more(State s)
{
    switch (s) {
    case State::SignIn: return QStringLiteral("Open the Tailscale app and sign in.");
    case State::NoApp: return QStringLiteral("Tailscale isn't running on this computer.");
    case State::NoService:
        return kWindows ? QStringLiteral("Tailscale's service isn't running on this computer.")
                        : QStringLiteral("Tailscale's service isn't running on this computer. This starts it: sudo systemctl start tailscaled");
    case State::Approval: return QStringLiteral("An admin of the Tailscale network has to let this computer in first.");
    case State::OtherUser: return QStringLiteral("Somebody else who is signed in to this computer uses Tailscale right now.");
    default: return {};
    }
}

bool TailscaleStart::canStart(State s) { return kWindows && (s == State::NoApp || s == State::NoService); }

QString TailscaleStart::tip(State s)
{
    return s == State::NoService ? QStringLiteral("Starts Tailscale's service and its app in the background, and connects. Windows asks for permission.")
                                 : QStringLiteral("Starts Tailscale in the background and connects. Only its icon beside the clock shows it.");
}

QString TailscaleStart::waitingText() { return QStringLiteral("Tailscale starts in the background. That can take up to %1 seconds.").arg(QuietStart::seconds()); }

bool TailscaleStart::isAddress(const QString& host)
{
    const QHostAddress a(host.trimmed());
    return a.isNull() ? host.trimmed().endsWith(QLatin1String(".ts.net"), Qt::CaseInsensitive) : a.isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10);
}

void TailscaleStart::saw(const core::TailscaleStatus& s)
{
    const State now = of(s);
    if (std::exchange(m_state, now) != now) emit changed();
}

void TailscaleStart::ask(std::function<void(const core::TailscaleStatus&)> then)
{
    const QString tool = NetworkPage::tailscaleTool();
    if (tool.isEmpty()) return then({});
    runTool(this, tool, {QStringLiteral("status"), QStringLiteral("--json")}, 10000, [then](int, const QString& out, const QString& err) {
        then(core::parseTailscaleStatus((out.isEmpty() ? err : out).toUtf8()));
    });
}

void TailscaleStart::look()
{
    if (isWaiting() || (m_looked.isValid() && m_looked.elapsed() < 4000)) return;
    m_looked.start();
    ask([this](const core::TailscaleStatus& s) { saw(s); });
}

void TailscaleStart::start()
{
    if (isWaiting()) return;
    m_serviceAsked = m_appStarted = m_upAsked = false;
    m_why.clear();
    m_looked.invalidate();
    m_start.wait([this](const QuietStart::Answer& answer) { step(answer); });
    emit changed();
}

void TailscaleStart::stop(const QString& why) { m_why = why; }

// One look, and the next thing that is missing.
void TailscaleStart::step(const QuietStart::Answer& answer)
{
    ask([this, answer](const core::TailscaleStatus& s) {
        if (!isWaiting()) return;
        saw(s);
        const auto over = [&](const QString& why) {
            stop(why);
            answer(true);
        };
        switch (m_state) {
        case State::On: return answer(true);
        case State::NotInstalled: return over(QStringLiteral("Tailscale isn't installed on this computer."));
        case State::SignIn: return over(QStringLiteral("Tailscale runs now, but nobody is signed in. Open the Tailscale app and sign in."));
        case State::Approval:
        case State::OtherUser: return over(more(m_state));
        case State::NoService:
            if (!kWindows) return over(more(m_state));
            if (std::exchange(m_serviceAsked, true)) break;
            if (!QuietStart::elevated(QStringLiteral("C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"),
                                      {QStringLiteral("-NoProfile"), QStringLiteral("-Command"), QStringLiteral("Set-Service Tailscale -StartupType Automatic; Start-Service Tailscale")}))
                return over(QStringLiteral("Tailscale's service wasn't started: Windows' permission is needed for it."));
            m_start.startClockAgain();
            break;
        case State::NoApp:
            if (QString why; !std::exchange(m_appStarted, true) && !QuietStart::launch(QuietStart::tailscale(), &why))
                return over(QStringLiteral("Tailscale couldn't be started. %1").arg(why).trimmed());
            break;
        case State::Off:                                     // disconnected the last time it ran
            if (!std::exchange(m_upAsked, true)) runTool(this, NetworkPage::tailscaleTool(), {QStringLiteral("up")}, 30000, [](int, const QString&, const QString&) {});
            break;
        default: break;
        }
        answer(false);
    });
}
