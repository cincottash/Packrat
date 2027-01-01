#include "QuietStart.h"

#include "RunTool.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace {

QuietStart::Os g_os;
QHash<QString, std::function<bool()>> g_runs;
int g_askMs = 1000, g_waitMs = 40000;

#ifdef Q_OS_WIN
constexpr int kWatchMs = 20000, kLookMs = 20, kAfterMs = 3000;

// Minimizes the windows of one process, each as it comes up and only the first time: one that is opened again was wanted.
// Windows tells of each window that is shown; the looks in between are for one that it doesn't tell about.
class Watch : public QObject {
public:
    static QList<Watch*>& all()
    {
        static QList<Watch*> l;
        return l;
    }
    static void endSoon()                                  // the program answers: what it opens from now on was asked for
    {
        for (Watch* w : std::as_const(all())) QTimer::singleShot(kAfterMs, w, [w] { w->end(); });
    }

    Watch(DWORD id, HWND before) : QObject(qApp), m_id(id), m_before(before), m_process(OpenProcess(SYNCHRONIZE, FALSE, id))
    {
        // (Without the handle its number could go to another program once it has ended.)
        if (!m_process) {
            deleteLater();
            return;
        }
        all() << this;
        m_hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, [](HWINEVENTHOOK hook, DWORD, HWND w, LONG object, LONG, DWORD, DWORD) {
            if (object != OBJID_WINDOW) return;
            for (Watch* one : std::as_const(all()))
                if (one->m_hook == hook) return one->shown(w);
        }, id, 0, WINEVENT_OUTOFCONTEXT);
        m_since.start();
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this] { look(); });
        m_timer.start(kLookMs);
        look();
    }
    ~Watch() override
    {
        end();
        if (m_process) CloseHandle(m_process);
    }

private:
    void end()
    {
        all().removeOne(this);
        m_timer.stop();
        if (m_hook) UnhookWinEvent(std::exchange(m_hook, nullptr));
        deleteLater();
    }

    void look()
    {
        if (m_since.elapsed() > kWatchMs || WaitForSingleObject(m_process, 0) != WAIT_TIMEOUT) return end();
        EnumWindows([](HWND w, LPARAM self) -> BOOL {
            if (IsWindowVisible(w)) reinterpret_cast<Watch*>(self)->shown(w);
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));
    }

    void shown(HWND w)
    {
        DWORD id = 0;
        GetWindowThreadProcessId(w, &id);
        if (id != m_id || GetAncestor(w, GA_ROOT) != w || GetWindow(w, GW_OWNER) || (GetWindowLongPtrW(w, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))) return;
        if (!IsWindowVisible(w)) {                         // shown, and hidden by the program itself meanwhile
            m_seen.insert(w);
            return;
        }
        const bool active = GetForegroundWindow() == w;
        if (IsIconic(w)) {
            m_seen.insert(w);
            // It asked for the keyboard although it is minimized: back to where the click was.
            if (active && m_before) SetForegroundWindow(std::exchange(m_before, nullptr));
            return;
        }
        if (m_seen.contains(w)) return;
        m_seen.insert(w);
        ShowWindowAsync(w, active ? SW_MINIMIZE : SW_SHOWMINNOACTIVE);   // (SW_MINIMIZE: the window before is active again)
    }

    DWORD m_id;
    HWND m_before;
    HANDLE m_process;
    HWINEVENTHOOK m_hook = nullptr;
    QSet<HWND> m_seen;
    QTimer m_timer;
    QElapsedTimer m_since;
};
#endif

bool launchIt(const QuietStart::Program& p, bool quiet, QString* error)
{
    QProcess process;
    process.setProgram(p.path);
    process.setWorkingDirectory(QFileInfo(p.path).absolutePath());
    if (quiet) process.setArguments(p.args);
#ifdef Q_OS_WIN
    HWND before = GetForegroundWindow();
    DWORD owner = 0;
    if (before) GetWindowThreadProcessId(before, &owner);
    if (owner != GetCurrentProcessId()) before = nullptr;
    if (quiet && p.way == QuietStart::Way::Minimized)
        process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) {
            a->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
            a->startupInfo->wShowWindow = SW_SHOWMINNOACTIVE;
        });
#endif
    qint64 id = 0;
    if (!process.startDetached(&id)) {
        if (error) *error = process.errorString();
        return false;
    }
#ifdef Q_OS_WIN
    if (quiet && p.way != QuietStart::Way::Switch && id > 0) new Watch(DWORD(id), before);
#endif
    return true;
}

bool processRuns(const QString& file)
{
#ifdef Q_OS_WIN
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) return true;
    bool found = false;
    PROCESSENTRY32W one{};
    one.dwSize = sizeof one;
    for (BOOL ok = Process32FirstW(all, &one); ok && !found; ok = Process32NextW(all, &one))
        found = QString::fromWCharArray(one.szExeFile).compare(file, Qt::CaseInsensitive) == 0;
    CloseHandle(all);
    return found;
#else
    const QByteArray name = file.toUtf8().left(15);        // (the system keeps no more of it)
    for (const QString& id : QDir(QStringLiteral("/proc")).entryList({QStringLiteral("[0-9]*")}, QDir::Dirs)) {
        QFile f(QStringLiteral("/proc/%1/comm").arg(id));
        if (f.open(QIODevice::ReadOnly) && f.readAll().trimmed().compare(name, Qt::CaseInsensitive) == 0) return true;
    }
    return false;
#endif
}

QString findIt(const QString& name)
{
#ifdef Q_OS_WIN
    QStringList at;
    if (name == QLatin1String("qBittorrent")) {
        for (const char* key : {"HKEY_LOCAL_MACHINE\\SOFTWARE\\qBittorrent", "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\qBittorrent", "HKEY_CURRENT_USER\\SOFTWARE\\qBittorrent"}) {
            const QString folder = QSettings(QLatin1String(key), QSettings::NativeFormat).value(QStringLiteral("InstallLocation")).toString();   // (only read)
            if (!folder.isEmpty()) at << QDir::fromNativeSeparators(folder) + QStringLiteral("/qbittorrent.exe");
        }
        at << QStringLiteral("C:/Program Files/qBittorrent/qbittorrent.exe") << QStringLiteral("C:/Program Files (x86)/qBittorrent/qbittorrent.exe");
    } else if (name == QLatin1String("Tailscale")) {
        at << QStringLiteral("C:/Program Files/Tailscale/tailscale-ipn.exe") << QStringLiteral("C:/Program Files (x86)/Tailscale/tailscale-ipn.exe");
    }
    for (const QString& p : std::as_const(at))
        if (QFileInfo::exists(p)) return p;
    return {};
#else
    return name == QLatin1String("qBittorrent") ? QStandardPaths::findExecutable(QStringLiteral("qbittorrent")) : QString();
#endif
}

QString find(const QString& name) { return g_os.find ? g_os.find(name) : findIt(name); }

}  // namespace

QString QuietStart::Program::file() const { return QFileInfo(path).fileName(); }

// Its window has no switch (only its settings do); without the splash screen Windows' word reaches the window itself.
QuietStart::Program QuietStart::qBittorrent()
{
    return {QStringLiteral("qBittorrent"), find(QStringLiteral("qBittorrent")), {QStringLiteral("--no-splash")}, Way::Minimized};
}

QuietStart::Program QuietStart::tailscale()
{
    // "Start the Tailscale client minimized to the system tray". The versions before it had a window were only an icon there.
    Program p{QStringLiteral("Tailscale"), find(QStringLiteral("Tailscale")), {}, Way::Switch};
    if (QFileInfo::exists(QFileInfo(p.path).absolutePath() + QStringLiteral("/tsgui.dll"))) p.args << QStringLiteral("--minimized");
    return p;
}

QuietStart::Program QuietStart::expressVpn(const QString& path) { return {QStringLiteral("ExpressVPN"), path, {QStringLiteral("--quiet")}, Way::Switch}; }

QuietStart::Program QuietStart::windscribe(const QString& path) { return {QStringLiteral("Windscribe"), path, {}, Way::Watched}; }

bool QuietStart::runs(const Program& p)
{
    if (const auto it = g_runs.constFind(p.name); it != g_runs.constEnd() && *it) return (*it)();
    if (g_os.runs) return g_os.runs(p);
    return !p.path.isEmpty() && processRuns(p.file());
}

bool QuietStart::isQuiet(const Program& p)
{
#ifdef Q_OS_WIN
    Q_UNUSED(p)
    return true;
#else
    return p.way == Way::Switch;
#endif
}

bool QuietStart::launch(const Program& p, QString* error) { return g_os.launch ? g_os.launch(p, true, error) : launchIt(p, true, error); }

bool QuietStart::show(const Program& p)
{
    if (p.path.isEmpty()) return false;
    return g_os.launch ? g_os.launch(p, false, nullptr) : launchIt(p, false, nullptr);
}

bool QuietStart::elevated(const QString& program, const QStringList& args) { return g_os.elevated ? g_os.elevated(program, args) : runElevated(program, args); }

void QuietStart::setOsForTests(const Os& os) { g_os = os; }

void QuietStart::setRunsForTests(const QString& name, std::function<bool()> runs) { g_runs.insert(name, std::move(runs)); }

void QuietStart::setTimesForTests(int askMs, int waitMs)
{
    g_askMs = askMs;
    g_waitMs = waitMs;
}

int QuietStart::seconds() { return g_waitMs / 1000; }

QuietStart::QuietStart(QObject* parent) : QObject(parent)
{
    connect(&m_timer, &QTimer::timeout, this, &QuietStart::ask);
}

void QuietStart::start(const Program& p, Ask ask)
{
    if (m_waiting) return;
    QString error;
    const bool ok = runs(p) || launch(p, &error);
    wait(std::move(ask));
    m_program = p;
    if (!ok)
        QTimer::singleShot(0, this, [this, error, round = m_round] {   // (said after this call, like every other end)
            if (m_waiting && round == m_round) finish(End::NotStarted, error);
        });
}

void QuietStart::wait(Ask ask)
{
    if (m_waiting) return;
    m_program = {};
    m_ask = std::move(ask);
    m_waiting = true;
    m_asking = false;
    m_missing = 0;
    ++m_round;
    m_since.start();
    m_timer.start(g_askMs);
}

void QuietStart::ask()
{
    // (Three looks: one that hands over to another process of its own is away for a moment.)
    if (!m_program.path.isEmpty()) {
        m_missing = runs(m_program) ? 0 : m_missing + 1;
        if (m_missing >= 3) return finish(End::Gone);
    }
    if (m_since.elapsed() > g_waitMs) return finish(End::TooLong);
    if (m_asking) return;
    m_asking = true;
    const Ask question = m_ask;
    question([self = QPointer<QuietStart>(this), round = m_round](bool there) {
        if (!self || !self->m_waiting || round != self->m_round) return;
        self->m_asking = false;
        if (there) self->finish(End::Ready);
    });
}

void QuietStart::stopWaiting()
{
    if (m_waiting) finish(End::Stopped);
}

void QuietStart::finish(End end, const QString& why)
{
    m_timer.stop();
    m_waiting = false;
    m_ask = {};
#ifdef Q_OS_WIN
    if (end == End::Ready) Watch::endSoon();
#endif
    emit ended(end, why);
}
