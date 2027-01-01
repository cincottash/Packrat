#include "VpnClients.h"

#include "RunTool.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>

using namespace core::vpn;

namespace {

constexpr int kPollMs = 5000, kSoonMs = 1000;
constexpr int kTries = 35;                               // seconds a connection may take
constexpr int kOldTries = 8, kSameTries = 3;             // ... of them it may still name the location before (the same name: fewer)

bool isYes(const QString& v) { return v.trimmed().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0; }

QString oneLine(const QString& text, int most = 220)
{
    const QString s = text.simplified();
    return s.size() > most ? s.left(most) + QStringLiteral("…") : s;
}

// What a sign-in came to: the usual refusals in plain words, anything else as its tool said it.
QString refused(const QString& text, const QString& usual)
{
    for (const char* s : {"incorrect", "authentication failed", "invalid", "wrong"})
        if (text.contains(QLatin1String(s), Qt::CaseInsensitive)) return usual + QStringLiteral(" Check it and try again.");
    QString t = text.startsWith(QLatin1String("Error: ")) ? text.mid(7) : text;
    return t.isEmpty() ? QStringLiteral("Signing in didn't work.") : QStringLiteral("Signing in didn't work: %1").arg(t);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Both

VpnClient::VpnClient(QObject* parent) : QObject(parent)
{
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        if (m_want == Want::Nothing && m_jobs.isEmpty() && !m_running) tick();
    });
    m_soon.setSingleShot(true);
    connect(&m_soon, &QTimer::timeout, this, [this] { look(false); });
    connect(&m_start, &QuietStart::ended, this, &VpnClient::started);
}

void VpnClient::setWatched(bool on)
{
    m_watched = on;
    if (on && !m_sample) m_poll.start();
    else m_poll.stop();
}

void VpnClient::setSample(const State& s, const QList<Place>& places)
{
    m_sample = true;
    m_poll.stop();
    m_state = s;
    m_places = places;
    emit placesChanged();
    emit changed();
}

Place VpnClient::place(const QString& id) const
{
    const QString at = id == bestId() ? m_state.smart : id;
    for (const Place& p : m_places)
        if (p.id == at) return p;
    Place p;
    p.id = id;
    if (id == bestId()) p.country = bestName();
    else if (!id.isEmpty()) p.country = id;
    return p;
}

QString VpnClient::placeName(const QString& id) const { return id.isEmpty() ? QString() : place(id).name(); }

void VpnClient::set(const QString&, const QString&) {}

void VpnClient::run(const QStringList& args, int timeoutMs, Done done, const QByteArray& input)
{
    m_jobs << Job{args, timeoutMs, std::move(done), input};
    next();
}

void VpnClient::question(const QStringList& args, int timeoutMs, Done done)
{
    m_jobs << Job{args, timeoutMs, std::move(done), {}, true};
    next();
}

void VpnClient::changing()
{
    ++m_changes;
    const qsizetype waiting = m_jobs.removeIf([](const Job& j) { return j.question; });
    m_again = m_again || waiting > 0 || (m_running && m_asking);
}

void VpnClient::next()
{
    if (m_running || m_jobs.isEmpty()) return;
    const QString program = tool();
    if (program.isEmpty()) {
        m_jobs.clear();
        return;
    }
    const Job j = m_jobs.takeFirst();
    m_running = true;
    m_asking = j.question;
    runTool(this, program, j.args, j.timeoutMs, [this, done = j.done](int code, const QString& out, const QString& err) {
        m_running = false;
        if (done) done(code, out, err);
        next();
    }, j.input);
}

void VpnClient::setError(const QString& text)
{
    m_state.error = text;
    if (!text.isEmpty()) emit message(text, false, true);
    emit changed();
}

QString VpnClient::said(const QString& text) const
{
    const QString t = text.startsWith(QLatin1String("Error: ")) ? text.mid(7) : text;
    return t.isEmpty() ? QStringLiteral("%1's own window may say why.").arg(name()) : QStringLiteral("%1 says: %2").arg(name(), t);
}

QString VpnClient::noAnswer(const QString& text) const { return QStringLiteral("%1 didn't say whether it's connected.").arg(name()) + (text.isEmpty() ? QString() : QLatin1Char(' ') + said(text)); }

// Once may be chance: it was busy. Twice in a row: whether it is still connected isn't known any more.
void VpnClient::unanswered(const QString& text)
{
    if (++m_unanswered > 1) m_state.silent = true;
    setError(noAnswer(text));
}

void VpnClient::answered()
{
    if (std::exchange(m_unanswered, 0) > 0) m_state.error.clear();
    m_state.silent = false;
}

void VpnClient::nowhere()
{
    m_state.here.clear();
    m_state.hereName.clear();
    m_state.best = false;
}

void VpnClient::showPhase(Phase p)
{
    m_state.phase = p;
    if (p == Phase::Connecting || p == Phase::Off) nowhere();
    emit changed();
}

void VpnClient::settle(Want want)
{
    m_want = want;
    m_tries = kTries;
    m_soon.start(300);
}

void VpnClient::settled(Phase now)
{
    if (m_want == Want::Nothing) return;
    const bool up = m_want == Want::On;
    if (now == (up ? Phase::On : Phase::Off)) {
        m_want = Want::Nothing;
        if (!up) nowhere();
        emit message(up ? QStringLiteral("%1 is connected: %2.").arg(name(), m_state.hereName.isEmpty() ? placeName(m_going) : m_state.hereName) : QStringLiteral("%1 is disconnected.").arg(name()), false);
        if (up) emit connectedTo(m_going);
        return;
    }
    if (--m_tries > 0) {
        // Its tool returns before the connection stands (or is gone).
        m_state.phase = up ? Phase::Connecting : Phase::Disconnecting;
        m_soon.start(kSoonMs);
        return;
    }
    m_want = Want::Nothing;
    setError((up ? QStringLiteral("It hasn't connected yet. %1's own window may say why.") : QStringLiteral("It's still connected. %1's own window may say why.")).arg(name()));
}

void VpnClient::startApp()
{
    const QuietStart::Program p = program();
    if (m_sample || p.path.isEmpty() || m_start.isWaiting()) return;
    emit message(QStringLiteral("Starting %1 in the background…").arg(name()), true);
    m_state.error.clear();
    m_state.running = false;
    m_state.starting = true;
    m_start.start(p, [this](const QuietStart::Answer& answer) { appAnswers(answer); });
    emit changed();
}

void VpnClient::startAndConnect()
{
    if (m_after.isEmpty()) m_after = m_state.chosen.isEmpty() ? bestId() : m_state.chosen;
    startApp();
}

void VpnClient::started(QuietStart::End end, const QString& why)
{
    m_state.starting = false;
    m_state.running = QuietStart::runs(program());
    if (end == QuietStart::End::Ready) {
        m_state.running = true;
        m_starts = 12;                                     // its tool may say for a moment longer that the app isn't there
        emit changed();
        if (m_after.isEmpty()) look(true);
        else connectTo(std::exchange(m_after, QString()));
        return;
    }
    m_after.clear();
    if (end == QuietStart::End::NotStarted) setError(QStringLiteral("The %1 app couldn't be started. %2").arg(name(), why).trimmed());
    else if (end == QuietStart::End::Gone) setError(QStringLiteral("The %1 app closed again right after its start.").arg(name()));
    else if (end == QuietStart::End::TooLong) setError(QStringLiteral("%1 was started, but it hasn't answered for %2 seconds. Its own window may say why.").arg(name()).arg(QuietStart::seconds()));
    emit changed();
}

void VpnClient::openApp()
{
    if (m_sample || app().isEmpty()) return;
    if (!QuietStart::show(program())) return setError(QStringLiteral("%1's window couldn't be opened.").arg(name()));
    emit message(QStringLiteral("Opening %1's window…").arg(name()), false);
}

// ---------------------------------------------------------------------------------------------------------------
// ExpressVPN

static QString g_express;                                // tests: a stand-in; "-": as if it weren't installed

ExpressVpn::ExpressVpn(QObject* parent) : VpnClient(parent) { m_state.installed = !toolPath().isEmpty(); }

void ExpressVpn::setToolPath(const QString& path) { g_express = path; }

void ExpressVpn::appAnswers(const QuietStart::Answer& answer)
{
    runTool(this, tool(), {QStringLiteral("status")}, 15000, [answer](int, const QString& out, const QString&) { answer(expressStatus(out).known); });
}

QString ExpressVpn::toolPath()
{
    if (!g_express.isEmpty()) return g_express == QLatin1String("-") ? QString() : g_express;
    for (const QString& p : {QStringLiteral("C:/Program Files/ExpressVPN/expressvpnctl.exe"),
                             QStringLiteral("C:/Program Files (x86)/ExpressVPN/services/expressvpnctl.exe"),
                             QStringLiteral("C:/Program Files/ExpressVPN/services/expressvpnctl.exe")})
        if (QFileInfo::exists(p)) return p;
    return QStandardPaths::findExecutable(QStringLiteral("expressvpnctl"));
}

QString ExpressVpn::app() const
{
    const QString t = tool();
    if (t.isEmpty()) return {};
    const QDir d = QFileInfo(t).absoluteDir();
    for (const QString& n : {QStringLiteral("expressvpn-client.exe"), QStringLiteral("ExpressVPN.exe"), QStringLiteral("expressvpn-client")})
        if (d.exists(n)) return d.filePath(n);
    return {};
}

void ExpressVpn::ask(const QString& type, std::function<void(const QString&)> take)
{
    question({QStringLiteral("get"), type}, 15000, [this, type, take = std::move(take), from = m_changes](int code, const QString& out, const QString&) {
        if (code != 0 || from != m_changes) return;
        const QString v = out.trimmed();
        if (take) take(v);
        else m_state.values.insert(type, v);
        showProtocol();
        emit changed();
    });
}

// The one in use, else the one that is set.
void ExpressVpn::showProtocol()
{
    m_state.protocol = expressProtocol(m_state.phase == Phase::On && !m_inUse.isEmpty() ? m_inUse : m_state.values.value(QStringLiteral("protocol")));
}

void ExpressVpn::look(bool everything)
{
    if (m_sample) return;
    m_state.installed = !tool().isEmpty();
    if (!m_state.installed) {
        m_state.known = false;
        emit changed();
        return;
    }
    // While a connection is made or ended: only how that stands, and the rest when it's settled.
    const bool waiting = m_want != Want::Nothing;
    if (waiting) m_again = m_again || everything;
    else everything = std::exchange(m_again, false) || everything;
    question({QStringLiteral("status")}, 15000, [this, waiting, from = m_changes](int, const QString& out, const QString& err) {
        const ExpressStatus s = expressStatus(out);
        if (from != m_changes) return;
        if (!s.known) {
            if (m_want != Want::Nothing) settled(m_want == Want::On ? Phase::Off : Phase::On);
            else unanswered(oneLine(err + out));
            return;
        }
        answered();
        const bool wasOn = m_state.phase == Phase::On && m_want == Want::Nothing;
        m_state.known = true;
        m_state.signedIn = s.signedIn;
        m_state.expired = s.expired;
        m_state.phase = s.phase;
        // Its service answers without the app too, but doesn't connect then (unless it was told to do without).
        if (m_want == Want::Nothing && !app().isEmpty() && !m_start.isWaiting())
            m_state.running = s.phase != Phase::Off || isYes(m_state.values.value(backgroundKey())) || QuietStart::runs(program());
        // Once a location is only selected, its tool names that one as connected, but the connection is still the one before.
        // So another name in the middle of a connection counts only along with another address (asked for below).
        m_unsure.clear();
        if (s.phase == Phase::On && wasOn && !m_state.here.isEmpty() && !m_ip.isEmpty() && s.location != m_said) {
            m_unsure = s.location;
        } else if (s.phase == Phase::On) {
            takePlace(s.location);
        } else {
            m_ip.clear();
            if (m_want != Want::Off) nowhere();
            if (s.phase == Phase::Off && m_want == Want::Nothing && !m_later.isEmpty()) choose(std::exchange(m_later, QString()));
        }
        m_named = s.location;
        m_inUse = s.protocol;
        showProtocol();
        settled(m_want == Want::On && !m_leaving.isEmpty() && s.location == m_leaving && m_tries > kTries - m_lag ? Phase::Off : s.phase);
        emit changed();
        if (waiting && m_want == Want::Nothing) look(false);
    });
    if (waiting) return;
    ask(QStringLiteral("region"), [this](const QString& v) {
        if (m_later.isEmpty()) m_state.chosen = v;
    });
    ask(QStringLiteral("vpnip"), [this](const QString& v) {
        m_state.addressIsVpn = !v.isEmpty() && v.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) != 0;
        if (m_state.addressIsVpn) m_state.address = v;
        const QString now = m_state.addressIsVpn ? v : QString();
        if (now != m_ip && !m_unsure.isEmpty()) takePlace(std::exchange(m_unsure, QString()));   // connected anew by its own app
        m_ip = now;
    });
    ask(QStringLiteral("pubip"), [this](const QString& v) {
        if (!m_state.addressIsVpn) m_state.address = v.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) == 0 ? QString() : v;
    });
    const bool noList = m_places.isEmpty() && (!m_listAsked.isValid() || m_listAsked.elapsed() > 30000);
    if (!everything && !noList) return;
    m_listAsked.start();
    if (m_places.isEmpty())
        question({QStringLiteral("get"), QStringLiteral("regions")}, 20000, [this](int code, const QString& out, const QString& err) {
            if (code != 0) {
                emit message(QStringLiteral("ExpressVPN didn't list its locations: %1").arg(oneLine(err + out)), true, true);
                return;
            }
            m_places = expressPlaces(out);
            emit placesChanged();
            emit changed();
        });
    ask(QStringLiteral("smart"), [this](const QString& v) { m_state.smart = v; });
    ask(QStringLiteral("networklock"), [this](const QString& v) {
        m_state.values.insert(QStringLiteral("networklock"), v);
        m_state.lock = isYes(v);
    });
    for (const char* type : {"protocol", "allowlan", "blockAds", "blockTrackers", "blockMalicious", "blockAdult", "lightwayTurbo", "autoconnect", "splittunnel"}) ask(QString::fromLatin1(type), {});
    ask(QStringLiteral("split-app"), [this](const QString& v) {
        m_state.apps.clear();
        for (const QString& line : v.split(QLatin1Char('\n')))
            if (const QString l = line.trimmed(); l.startsWith(QLatin1String("bypass:"))) m_state.apps << l.mid(7);
    });
    if (m_state.version.isEmpty())
        question({QStringLiteral("--version")}, 8000, [this](int code, const QString& out, const QString&) {
            if (code == 0) m_state.version = out.trimmed().section(QLatin1Char('+'), 0, 0);
            emit changed();
        });
}

void ExpressVpn::takePlace(const QString& location)
{
    // "Smart (usa-washington-dc)": the place itself is in the brackets.
    m_said = location;
    QString at = location;
    m_state.best = at.startsWith(QLatin1String("Smart"), Qt::CaseInsensitive);
    if (at.endsWith(QLatin1Char(')')) && m_state.best) at = at.section(QLatin1Char('('), 1).chopped(1);
    m_state.here.clear();
    for (const Place& p : std::as_const(m_places))
        if (p.id == at || p.name().compare(at, Qt::CaseInsensitive) == 0) m_state.here = p.id;
    m_state.hereName = m_state.here.isEmpty() ? (at.contains(QLatin1Char(' ')) || at.isEmpty() ? at : expressPlace(at).name()) : placeName(m_state.here);
    if (m_state.here.isEmpty()) m_state.here = at;
}

void ExpressVpn::connectTo(const QString& wanted)
{
    const QString id = wanted.isEmpty() ? m_later : wanted;
    m_later.clear();
    if (m_sample) {
        if (!id.isEmpty()) m_state.chosen = id;
        m_state.best = m_state.chosen == bestId();
        m_state.here = m_state.best ? m_state.smart : m_state.chosen;
        m_state.hereName = placeName(m_state.here);
        m_state.phase = Phase::On;
        emit connectedTo(m_state.chosen);
        emit changed();
        return;
    }
    if (tool().isEmpty()) return;
    changing();
    m_state.error.clear();
    if (!id.isEmpty()) m_state.chosen = id;
    m_going = m_state.chosen;
    const bool there = m_state.chosen == bestId() ? m_state.best : !m_state.best && m_state.here == m_state.chosen;
    m_leaving = m_state.phase == Phase::On && !there ? m_named : QString();
    m_lag = m_named == m_said ? kOldTries : kSameTries;    // (else it may be the new one's name already)
    m_off = false;
    m_want = Want::On;
    m_tries = kTries;
    m_soon.stop();
    showPhase(Phase::Connecting);
    QStringList args{QStringLiteral("connect")};
    if (!id.isEmpty()) args << id;
    emit message(QStringLiteral("expressvpnctl %1").arg(args.join(QLatin1Char(' '))), true);
    // Beside the questions, not after them: Disconnect must be able to stop a connection that hangs.
    runTool(this, tool(), args, 60000, [this, id, mine = m_changes](int code, const QString& out, const QString& err) {
        if (mine != m_changes) {
            // Disconnect was pressed right after it, and this came through last: off again.
            if (code == 0 && m_off) runTool(this, tool(), {QStringLiteral("disconnect")}, 60000, [this](int, const QString&, const QString&) { look(false); });
            return;
        }
        if (code == 0) settle(Want::On);
        else failed(QStringLiteral("connect"), (out + QLatin1Char('\n') + err).trimmed(), id);
    });
}

void ExpressVpn::disconnectNow()
{
    if (m_sample) {
        showPhase(Phase::Off);
        return;
    }
    if (tool().isEmpty()) return;
    changing();
    m_state.error.clear();
    m_after.clear();
    m_starts = 0;
    m_off = true;
    m_want = Want::Off;
    m_tries = kTries;
    m_soon.stop();
    showPhase(Phase::Disconnecting);
    emit message(QStringLiteral("expressvpnctl disconnect"), true);
    runTool(this, tool(), {QStringLiteral("disconnect")}, 60000, [this, mine = m_changes](int code, const QString& out, const QString& err) {
        if (mine != m_changes) return;
        if (code == 0) settle(Want::Off);
        else failed(QStringLiteral("disconnect"), (out + QLatin1Char('\n') + err).trimmed(), {});
    });
}

void ExpressVpn::failed(const QString& what, const QString& text, const QString& location)
{
    const auto says = [&text](const char* s) { return text.contains(QLatin1String(s), Qt::CaseInsensitive); };
    if (says("GUI client") || says("background")) {
        m_after = location.isEmpty() ? m_state.chosen : location;
        if (m_starts > 0) {                               // it was just started: it takes a few seconds
            --m_starts;
            QTimer::singleShot(1500, this, [this] {
                if (!m_after.isEmpty()) connectTo(std::exchange(m_after, QString()));
            });
            return;
        }
        m_want = Want::Nothing;
        m_state.running = false;
        showPhase(Phase::Off);
        emit message(QStringLiteral("The ExpressVPN app isn't running, and it does the connecting."), false, true);
        return;
    }
    m_want = Want::Nothing;
    m_starts = 0;
    if (says("not logged in")) {
        m_state.signedIn = false;
        setError(QStringLiteral("Sign in to ExpressVPN first."));
    } else if (says("admin") || says("denied") || says("elevat")) {
        setError(QStringLiteral("Windows didn't allow it. Start " APP_NAME " as administrator for this, or use ExpressVPN's own window."));
    } else {
        setError((what == QLatin1String("connect") ? QStringLiteral("It didn't connect. ") : QStringLiteral("It didn't disconnect. ")) + said(oneLine(text)));
    }
    look(false);
}

void ExpressVpn::choose(const QString& id)
{
    if (id.isEmpty()) return;
    m_state.chosen = id;
    // Its tool would name it as the one it is connected to.
    const bool later = m_state.phase != Phase::Off || m_want != Want::Nothing;
    m_later = later && !m_sample ? id : QString();
    emit changed();
    if (m_sample || later) return;
    changing();
    run({QStringLiteral("set"), QStringLiteral("region"), id}, 15000, [this](int code, const QString& out, const QString& err) {
        if (code != 0) setError(QStringLiteral("The location wasn't changed: %1").arg(oneLine(err + out)));
        look(false);
    });
}

void ExpressVpn::setLock(bool on) { set(QStringLiteral("networklock"), on ? QStringLiteral("true") : QStringLiteral("false")); }

void ExpressVpn::set(const QString& setting, const QString& value)
{
    m_state.values.insert(setting, value);
    if (setting == QLatin1String("networklock")) m_state.lock = isYes(value);
    if (!m_sample) showProtocol();
    m_state.error.clear();
    emit changed();
    if (m_sample) return;
    changing();
    emit message(QStringLiteral("expressvpnctl set %1 %2").arg(setting, value), true);
    run({QStringLiteral("set"), setting, value}, 20000, [this](int code, const QString& out, const QString& err) {
        if (code != 0) setError(QStringLiteral("That wasn't changed: %1").arg(oneLine(err + out)));
        look(true);
    });
}

void ExpressVpn::setApp(const QString& path, bool around)
{
    const QString native = QDir::toNativeSeparators(path);
    if (around && !m_state.apps.contains(native)) m_state.apps << native;
    if (!around) m_state.apps.removeAll(path);
    emit changed();
    if (m_sample) return;
    changing();
    run({QStringLiteral("set"), QStringLiteral("split-app"), (around ? QStringLiteral("bypass:") + native : QStringLiteral("remove:") + path)}, 20000, [this](int code, const QString& out, const QString& err) {
        if (code != 0) setError(QStringLiteral("That wasn't changed: %1").arg(oneLine(err + out)));
        look(true);
    });
}

void ExpressVpn::setBackground(bool on)
{
    m_state.values.insert(backgroundKey(), on ? QStringLiteral("true") : QStringLiteral("false"));
    emit changed();
    if (m_sample) return;
    run({QStringLiteral("background"), on ? QStringLiteral("enable") : QStringLiteral("disable")}, 20000, [this, on](int code, const QString& out, const QString& err) {
        if (code != 0) {
            m_state.values.insert(backgroundKey(), on ? QStringLiteral("false") : QStringLiteral("true"));
            setError(QStringLiteral("That wasn't changed: %1").arg(oneLine(err + out)));
            return;
        }
        m_state.running = m_state.running || on;
        emit message(on ? QStringLiteral("ExpressVPN connects without its app now.") : QStringLiteral("ExpressVPN connects only while its app is open again."), false);
        look(false);
    });
}

void ExpressVpn::signIn(const QStringList& answers)
{
    if (m_sample || tool().isEmpty() || answers.isEmpty()) return;
    // Its tool reads them from a file, one answer to a line: written for this, and gone right after.
    auto* file = new QTemporaryFile(this);
    if (!file->open()) {
        delete file;
        setError(QStringLiteral("The file that ExpressVPN reads the code from couldn't be written."));
        return;
    }
    file->write(answers.join(QLatin1Char('\n')).toUtf8() + '\n');
    file->close();
    changing();
    m_state.error.clear();
    m_state.signingIn = true;
    emit changed();
    run({QStringLiteral("login"), QDir::toNativeSeparators(file->fileName())}, 120000, [this, file, answers](int code, const QString& out, const QString& err) {
        delete file;                                      // (and removes it)
        m_state.signingIn = false;
        if (code != 0) setError(refused(oneLine(err + out), answers.size() < 2 ? QStringLiteral("The activation code wasn't accepted.") : QStringLiteral("The email or the password wasn't accepted.")));
        else emit message(QStringLiteral("Signed in to ExpressVPN."), false);
        look(true);
    });
}

void ExpressVpn::signOut()
{
    if (m_sample) return;
    changing();
    run({QStringLiteral("logout")}, 60000, [this](int code, const QString& out, const QString& err) {
        if (code != 0) setError(QStringLiteral("Not signed out: %1").arg(oneLine(err + out)));
        else emit message(QStringLiteral("Signed out of ExpressVPN."), false);
        look(true);
    });
}

void ExpressVpn::testSpeed()
{
    if (m_test || m_sample || tool().isEmpty()) return;
    m_speed = {};
    m_speed.doing = QStringLiteral("Starting…");
    m_test = new QProcess(this);
    const auto take = [this] {
        while (m_test && m_test->canReadLine())
            if (m_speed.take(QString::fromUtf8(m_test->readLine()))) emit speedChanged();
    };
    m_test->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_test, &QProcess::readyRead, this, take);
    connect(m_test, &QProcess::finished, this, [this, take](int code) {
        take();
        const QString rest = QString::fromUtf8(m_test->readAll());
        for (const QString& l : rest.split(QLatin1Char('\n'))) m_speed.take(l);
        m_test->deleteLater();
        m_test = nullptr;
        m_speed.doing.clear();
        const bool whole = m_speed.down >= 0 && m_speed.up >= 0;
        if (!whole && m_speed.error.isEmpty()) m_speed.error = code == 0 ? QStringLiteral("The test ended without a result.") : QStringLiteral("The test was stopped.");
        emit speedChanged();
        if (whole) emit speedDone();
    });
    connect(m_test, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || !m_test) return;
        m_test->deleteLater();
        m_test = nullptr;
        m_speed.doing.clear();
        m_speed.error = QStringLiteral("The test couldn't be started.");
        emit speedChanged();
    });
    m_test->start(tool(), {QStringLiteral("speedtest")});
    emit speedChanged();
}

void ExpressVpn::setSampleSpeed(const Speed& s)
{
    m_speed = s;
    emit speedChanged();
}

void ExpressVpn::stopTest()
{
    if (m_test) m_test->kill();
}

// ---------------------------------------------------------------------------------------------------------------
// Windscribe

static QString g_windscribe;

Windscribe::Windscribe(QObject* parent) : VpnClient(parent)
{
    m_state.installed = !toolPath().isEmpty();
    m_state.chosen = bestId();
}

void Windscribe::setToolPath(const QString& path) { g_windscribe = path; }
void Windscribe::setAppRunsForTests(std::function<bool()> runs) { QuietStart::setRunsForTests(QStringLiteral("Windscribe"), std::move(runs)); }

QString Windscribe::toolPath()
{
    if (!g_windscribe.isEmpty()) return g_windscribe == QLatin1String("-") ? QString() : g_windscribe;
    for (const QString& p : {QStringLiteral("C:/Program Files/Windscribe/windscribe-cli.exe"), QStringLiteral("C:/Program Files (x86)/Windscribe/windscribe-cli.exe")})
        if (QFileInfo::exists(p)) return p;
    return QStandardPaths::findExecutable(QStringLiteral("windscribe-cli"));
}

QString Windscribe::app() const
{
    const QString t = tool();
    if (t.isEmpty()) return {};
    const QDir d = QFileInfo(t).absoluteDir();
    for (const QString& n : {QStringLiteral("Windscribe.exe"), QStringLiteral("Windscribe")})
        if (d.exists(n)) return d.filePath(n);
    return {};
}

void Windscribe::appAnswers(const QuietStart::Answer& answer)
{
    if (!appRuns()) return answer(false);                  // (its tool would start the app a second time, with its window)
    runTool(this, tool(), {QStringLiteral("status")}, 15000, [answer](int, const QString& out, const QString&) { answer(windscribeStatus(out).known); });
}

bool Windscribe::appRuns()
{
#ifdef Q_OS_WIN
    return QuietStart::runs(QuietStart::windscribe(QStringLiteral("Windscribe.exe")));
#else
    return QuietStart::runs(QuietStart::windscribe(QStringLiteral("Windscribe")));
#endif
}

void Windscribe::look(bool everything)
{
    if (m_sample) return;
    m_state.installed = !tool().isEmpty();
    m_state.running = m_state.installed && appRuns();
    if (!m_state.running) {
        m_state.known = false;
        m_state.phase = Phase::Off;
        m_want = Want::Nothing;
        emit changed();
        return;
    }
    const bool waiting = m_want != Want::Nothing;
    if (waiting) m_again = m_again || everything;
    else everything = std::exchange(m_again, false) || everything;
    if (m_state.version.isEmpty() && !waiting)
        question({QStringLiteral("--version")}, 8000, [this](int code, const QString& out, const QString&) {
            if (code == 0) m_state.version = out.trimmed().section(QLatin1Char(' '), -1);
        });
    question({QStringLiteral("status")}, 25000, [this, everything = everything && !waiting, waiting, from = m_changes](int, const QString& out, const QString& err) {
        if (from != m_changes) return;
        const WindscribeStatus s = windscribeStatus(out);
        if (!s.known) {
            if (m_want != Want::Nothing) settled(m_want == Want::On ? Phase::Off : Phase::On);
            else if (const QString text = oneLine(err + out); !text.contains(QLatin1String("already running"))) unanswered(text);
            return;
        }
        answered();
        // Another city in the middle of a connection: its own app has changed it.
        if (m_want == Want::Nothing && (s.phase == Phase::Off || (s.phase == Phase::On && !m_city.isEmpty() && s.place != m_city))) m_to.clear();
        m_city = s.phase == Phase::On ? s.place : QString();
        m_state.known = true;
        m_state.signedIn = s.signedIn;
        m_state.signingIn = s.signingIn;
        m_state.phase = s.phase;
        m_state.note = s.note;
        if (!s.protocol.isEmpty()) m_state.protocol = s.protocol;
        else if (const QString set = m_state.values.value(QStringLiteral("protocol")); s.phase == Phase::Off) m_state.protocol = set.isEmpty() ? QStringLiteral("Automatic") : set;
        if (!s.address.isEmpty()) {
            m_state.address = s.address;
            m_state.addressIsVpn = s.addressIsVpn;
        }
        m_state.lock = s.firewall == QLatin1String("Always On") ? 2 : s.firewall == QLatin1String("On") ? 1 : 0;
        m_state.unlimited = s.unlimited;
        m_state.dataMost = s.most;
        m_state.dataLeft = s.most >= 0 && s.used >= 0 ? qMax(0.0, s.most - s.used) : -1;
        m_state.update = s.update;
        if (s.phase == Phase::On) {
            // It says the city only: the location that was connected to from here, when it is there; else the first one there.
            // (One that is only chosen meanwhile isn't it.)
            m_state.here.clear();
            for (const Place& p : std::as_const(m_places))
                if (p.city == s.place && (m_state.here.isEmpty() || p.id == m_to)) m_state.here = p.id;
            m_state.best = m_to == bestId();
            if (m_state.best) m_state.smart = m_state.here;
            m_state.hereName = m_state.here.isEmpty() ? s.place : placeName(m_state.here);
        } else if (m_want != Want::Off) {
            nowhere();
        }
        if (!s.signInError.isEmpty()) m_state.error = s.signInError;
        if (!s.error.isEmpty() && m_want == Want::On && m_tries < kTries - 2) {
            m_want = Want::Nothing;
            m_state.phase = Phase::Off;
            setError(s.error);
            return;
        }
        settled(m_want == Want::On && s.phase == Phase::On && !m_leaving.isEmpty() && s.place == m_leaving && m_tries > kTries - kOldTries ? Phase::Off : s.phase);
        emit changed();
        if (waiting && m_want == Want::Nothing && m_again) look(false);
        else if (s.signedIn && !waiting && (m_places.isEmpty() || everything))
            question({QStringLiteral("locations")}, 25000, [this](int code, const QString& list, const QString&) {
                if (code != 0) return;
                const QList<Place> now = windscribePlaces(list);
                if (now.isEmpty() || now == m_places) return;
                m_places = now;
                emit placesChanged();
                emit changed();
            });
    });
}

void Windscribe::connectTo(const QString& id)
{
    if (!id.isEmpty()) m_state.chosen = id;
    if (m_sample) {
        m_state.best = m_state.chosen == bestId();
        m_state.here = m_state.best ? m_state.smart : m_state.chosen;
        m_state.hereName = placeName(m_state.here);
        m_state.phase = Phase::On;
        emit connectedTo(m_state.chosen);
        emit changed();
        return;
    }
    if (tool().isEmpty()) return;
    if (!appRuns() && m_starts <= 0) {
        m_after = m_state.chosen;
        m_state.running = false;
        emit changed();
        return;
    }
    m_starts = 0;
    changing();
    m_state.error.clear();
    // It names the city only.
    const QString now = m_state.phase == Phase::On ? m_places.isEmpty() || place(m_state.here).city.isEmpty() ? m_state.hereName : place(m_state.here).city : QString();
    m_leaving = m_state.chosen == bestId() || place(m_state.chosen).city == now ? QString() : now;
    m_to = m_going = m_state.chosen.isEmpty() ? bestId() : m_state.chosen;
    m_want = Want::On;
    m_tries = kTries;
    showPhase(Phase::Connecting);
    QStringList args{QStringLiteral("connect"), QStringLiteral("-n"), m_state.chosen.isEmpty() ? bestId() : m_state.chosen};
    if (const QString p = m_state.values.value(QStringLiteral("protocol")); !p.isEmpty()) args << p;
    emit message(QStringLiteral("windscribe-cli %1").arg(args.join(QLatin1Char(' '))), true);
    run(args, 60000, [this, mine = m_changes](int code, const QString& out, const QString& err) {
        if (mine != m_changes) return;
        if (code == 0) {
            settle(Want::On);
            return;
        }
        m_want = Want::Nothing;
        const QString text = oneLine(err + out);
        if (text.contains(QLatin1String("Not logged in"), Qt::CaseInsensitive)) m_state.signedIn = false;
        m_state.phase = Phase::Off;
        setError(text.contains(QLatin1String("Not logged in"), Qt::CaseInsensitive) ? QStringLiteral("Sign in to Windscribe first.") : QStringLiteral("It didn't connect. ") + said(text));
    });
}

void Windscribe::disconnectNow()
{
    if (m_sample) {
        showPhase(Phase::Off);
        return;
    }
    if (tool().isEmpty()) return;
    changing();
    m_state.error.clear();
    m_after.clear();
    m_want = Want::Off;
    m_tries = kTries;
    showPhase(Phase::Disconnecting);
    emit message(QStringLiteral("windscribe-cli disconnect -n"), true);
    run({QStringLiteral("disconnect"), QStringLiteral("-n")}, 60000, [this, mine = m_changes](int code, const QString& out, const QString& err) {
        if (mine != m_changes) return;
        if (code == 0) {
            settle(Want::Off);
            return;
        }
        m_want = Want::Nothing;
        setError(QStringLiteral("It didn't disconnect. ") + said(oneLine(err + out)));
        look(false);
    });
}

void Windscribe::choose(const QString& id)
{
    if (id.isEmpty()) return;
    m_state.chosen = id;
    emit changed();
}

void Windscribe::setLock(bool on)
{
    m_state.lock = on;
    emit changed();
    if (m_sample) return;
    changing();
    run({QStringLiteral("firewall"), on ? QStringLiteral("on") : QStringLiteral("off")}, 30000, [this](int code, const QString& out, const QString& err) {
        if (code != 0) setError(QStringLiteral("The firewall wasn't changed. ") + said(oneLine(err + out)));
        look(false);
    });
}

void Windscribe::set(const QString& setting, const QString& value)
{
    m_state.values.insert(setting, value);
    emit changed();
}

void Windscribe::signIn(const QStringList& answers)
{
    if (m_sample || tool().isEmpty() || answers.isEmpty()) return;
    changing();
    m_state.error.clear();
    m_state.signingIn = true;
    emit changed();
    // Read from its input, one answer to a line: nothing of it is in the command, where other programs could see it.
    run({QStringLiteral("login")}, 300000, [this](int code, const QString& out, const QString& err) {
        m_state.signingIn = false;
        const QString text = oneLine(err + out);
        if (code != 0 && text.contains(QLatin1String("2FA"), Qt::CaseInsensitive)) {
            m_state.error = text.contains(QLatin1String("Incorrect"), Qt::CaseInsensitive) ? QStringLiteral("That code wasn't right. Type the one that your other device shows now.") : QStringLiteral("Type the code that your other device shows too.");
            emit changed();
            emit codeWanted();
        } else if (code != 0) {
            setError(refused(text, QStringLiteral("The user name or the password wasn't accepted.")));
        } else {
            emit message(QStringLiteral("Signed in to Windscribe."), false);
        }
        look(true);
    }, answers.join(QLatin1Char('\n')).toUtf8() + '\n');
}

void Windscribe::signOut()
{
    if (m_sample) return;
    changing();
    run({QStringLiteral("logout")}, 60000, [this](int code, const QString& out, const QString& err) {
        if (code != 0) setError(QStringLiteral("Signing out didn't work. ") + said(oneLine(err + out)));
        m_places.clear();
        emit placesChanged();
        look(true);
    });
}
