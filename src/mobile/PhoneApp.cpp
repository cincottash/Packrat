#include "PhoneApp.h"

#include "core/MediaFolders.h"

#include "AndroidSystem.h"
#include "SavedFiles.h"
#include "app/Themes.h"
#include "core/KeptFile.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QLocale>
#include <QNetworkInformation>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QStyleHints>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {

PhoneApp* g_app = nullptr;

const themes::Theme& themeFor(const QString& key)
{
    const bool dark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    const QString wanted = key == QLatin1String("system") ? (dark ? QStringLiteral("dark") : QStringLiteral("light")) : key;
    const QList<themes::Theme>& all = themes::all();
    for (const themes::Theme& t : all)
        if (t.key == wanted) return t;
    for (const themes::Theme& t : all)
        if (t.key == QLatin1String("dark")) return t;
    return all.first();
}

// How well two colors stand out from each other: 1 (not at all) to 21.
double contrast(const QColor& a, const QColor& b)
{
    const auto light = [](const QColor& c) {
        const auto part = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * part(c.redF()) + 0.7152 * part(c.greenF()) + 0.0722 * part(c.blueF()) + 0.05;
    };
    const double x = light(a), y = light(b);
    return x > y ? x / y : y / x;
}

// This much of one color laid over another.
QColor over(const QColor& ground, const QColor& color, double part)
{
    const auto mix = [part](int a, int b) { return qRound(a + (b - a) * part); };
    return QColor(mix(ground.red(), color.red()), mix(ground.green(), color.green()), mix(ground.blue(), color.blue()));
}

// A color for words, as it is or moved towards the text's own (then towards black or white) until it's easy to read on
// all of these grounds (4.5 to 1): on a phone the words are small, and the sun may shine on them.
QString readable(const QColor& from, const QColor& text, const QList<QColor>& grounds, double least = 4.5)
{
    const auto worst = [&grounds](const QColor& c) {
        double lowest = 21;
        for (const QColor& g : grounds) lowest = std::min(lowest, contrast(c, g));
        return lowest;
    };
    const QColor end = worst(Qt::white) > worst(Qt::black) ? QColor(Qt::white) : QColor(Qt::black);
    for (const auto& [a, b] : {std::pair(from, text), std::pair(text, end)})
        for (int step = 0; step <= 20; ++step)
            if (const QColor c = over(a, b, step / 20.0); worst(c) >= least) return c.name();
    return end.name();
}

}  // namespace

PhoneApp::PhoneApp(const QString& folder, QObject* parent)
    : QObject(parent),
      m_store(folder),
      m_server(m_store, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_files(m_store, m_server, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_configs(m_store, m_server, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_services(m_store, m_server, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_network(m_store, m_server),
      m_tailscale(m_store, m_server, m_network, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_console(m_store, m_server, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_docker(m_store, m_server, m_console, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_jellyfin(m_store, m_server, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_overview(m_store, m_server, m_services, m_docker, m_console, [this](const Question& q, Answer a) { ask(q, std::move(a)); }),
      m_guide(m_store, m_server, m_network, m_tailscale, m_docker),
      m_stay(m_store, m_server, m_files, m_console, [this](const Question& q, Answer a) { ask(q, std::move(a)); })
{
    g_app = this;
    saved_files::setFolderForPc(folder + QStringLiteral("/Download"));
    m_locked = lock() && canLock();
    m_fontScale = qBound(0.85, android_system::fontScale(), 1.6);
    connect(&m_server, &PhoneServer::said, this, &PhoneApp::said);
    connect(&m_files, &PhoneFiles::said, this, &PhoneApp::said);
    connect(&m_configs, &PhoneConfigs::said, this, &PhoneApp::said);
    connect(&m_configs, &PhoneConfigs::written, this, [this](const QString& path) {
        if (!m_files.searching() && path.section(QLatin1Char('/'), 0, -2) == m_files.folder()) m_files.refresh();
    });
    connect(&m_services, &PhoneServices::said, this, &PhoneApp::said);
    connect(&m_network, &PhoneNetwork::said, this, &PhoneApp::said);
    connect(&m_tailscale, &PhoneTailscale::said, this, &PhoneApp::said);
    connect(&m_docker, &PhoneDocker::said, this, &PhoneApp::said);
    connect(&m_overview, &PhoneOverview::said, this, &PhoneApp::said);
    connect(&m_jellyfin, &PhoneJellyfin::said, this, &PhoneApp::said);
    connect(&m_guide, &PhoneGuide::said, this, &PhoneApp::said);
    m_configs.setApply([this](const QString& path) { return m_docker.apply(path); });
    connect(&m_console, &PhoneConsole::said, this, &PhoneApp::said);
    connect(&m_store, &PhoneStore::trouble, this, &PhoneApp::said);
    QTimer::singleShot(0, this, [this] {             // what couldn't be read at the start, when there is a screen to say it on
        for (const QString& line : core::kept::takeUntold()) emit said(line);
    });
    connect(&m_store, &PhoneStore::serversChanged, this, &PhoneApp::serversChanged);
    connect(&m_store, &PhoneStore::currentChanged, this, &PhoneApp::serversChanged);
    connect(&m_server, &PhoneServer::changed, this, &PhoneApp::serversChanged);
    connect(&m_store, &PhoneStore::settingsChanged, this, &PhoneApp::settingsChanged);
    connect(&m_files, &PhoneFiles::workChanged, this, &PhoneApp::updateKeepOn);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (theme() == QLatin1String("system")) {
            emit themeChanged();
            applyBars();
        }
    });
}

PhoneApp::~PhoneApp() { g_app = nullptr; }

PhoneApp* PhoneApp::create(QQmlEngine*, QJSEngine*)
{
    QQmlEngine::setObjectOwnership(g_app, QQmlEngine::CppOwnership);
    return g_app;
}

QString PhoneApp::version() const { return QCoreApplication::applicationVersion(); }

// ---------------------------------------------------------------------------------------------------------------
// The look

QVariantMap PhoneApp::colors() const
{
    QVariantMap m;
    const QString key = theme();
    const themes::Theme& t = themeFor(key);
    for (auto it = t.colors.begin(); it != t.colors.end(); ++it) m.insert(it.key(), it.value());
    // What is written in: the accent's second shade for links, and the states.
    const auto c = [&t](const char* name) { return QColor(t.c(QString::fromLatin1(name))); };
    const QColor text = c("text"), bg = c("bg"), card = c("card"), accent = c("accent");
    const auto put = [&m](const char* name, const QString& color) { m.insert(QString::fromLatin1(name), color); };
    put("link", readable(c("accent_hover"), text, {bg, card}));
    put("muted", readable(c("muted"), text, {bg, card}));
    // The states also stand on grounds of their own: a pill, a label.
    put("ok", readable(c("ok"), text, {bg, card, c("ok_bg")}));
    put("warn", readable(c("warn"), text, {bg, card, c("warn_bg")}));
    put("err", readable(c("err"), text, {bg, card, c("err_bg")}));
    put("err_text", readable(contrast(Qt::white, QColor(m.value(QStringLiteral("err")).toString())) >= 4.5 ? QColor(Qt::white) : QColor(0x2A, 0x0E, 0x0E), text,
                             {QColor(m.value(QStringLiteral("err")).toString())}));
    put("accent_text", readable(c("accent_text"), c("accent_text"), {accent}, 3));   // bold words and signs only: the theme's own, as on the PC
    // The chosen one in a row of places, and a small label.
    const QColor chosen = over(card, accent, 0.3), tag = over(card, accent, 0.2);
    put("chosen_bg", chosen.name());
    put("chosen_text", readable(c("accent_hover"), text, {chosen}));
    put("tag_bg", tag.name());
    put("tag_text", readable(c("accent_hover"), text, {tag}));
    put("quiet", readable(c("muted"), text, {c("track")}));
    return m;
}

bool PhoneApp::dark() const { return QColor(themeFor(theme()).c(QStringLiteral("bg"))).lightnessF() < 0.5; }

QString PhoneApp::themeName() const { return theme() == QLatin1String("system") ? QStringLiteral("As the Phone") : themeFor(theme()).name; }

QVariantList PhoneApp::themeList() const
{
    QVariantList l{QVariantMap{{QStringLiteral("key"), QStringLiteral("system")}, {QStringLiteral("name"), QStringLiteral("As the Phone")},
                               {QStringLiteral("group"), QString()}}};
    for (const char* group : {"Dark Themes", "Light Themes", "Screening Room"})
        for (const themes::Theme& t : themes::all())
            if (t.group == QLatin1String(group))
                l << QVariantMap{{QStringLiteral("key"), t.key}, {QStringLiteral("name"), t.name}, {QStringLiteral("group"), t.group},
                                 {QStringLiteral("bg"), t.c(QStringLiteral("bg"))}, {QStringLiteral("card"), t.c(QStringLiteral("card"))},
                                 {QStringLiteral("text"), t.c(QStringLiteral("text"))}, {QStringLiteral("accent"), t.c(QStringLiteral("accent"))},
                                 {QStringLiteral("border"), t.c(QStringLiteral("border"))}};
    return l;
}

void PhoneApp::setTheme(const QString& key)
{
    if (key == theme()) return;
    m_store.set(QStringLiteral("theme"), key);
    emit themeChanged();
    applyBars();
}

void PhoneApp::applyBars() { android_system::setLightSystemBars(!dark()); }

void PhoneApp::windowTurned()
{
    android_system::askForInsets();
    applyBars();   // Qt gives them their usual colour again when the phone is turned: white on a light theme
}

void PhoneApp::readTextSize()
{
    const double scale = qBound(0.85, android_system::fontScale(), 1.6);
    if (scale == m_fontScale) return;
    m_fontScale = scale;
    emit fontScaleChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// Coming and going

void PhoneApp::begin()
{
    if (m_begun) return;
    m_begun = true;
    applyBars();
    android_system::watchInsets([this](android_system::Insets i) {
        if (std::exchange(m_ready, true) && i.bars == m_bars && i.keyboard == m_keyboard) return;
        m_bars = i.bars;
        m_keyboard = i.keyboard;
        emit insetsChanged();
    });
    // Whatever happens, it doesn't stay dark.
    QTimer::singleShot(1000, this, [this] {
        if (!std::exchange(m_ready, true)) emit insetsChanged();
    });
    android_system::onBack([this] { emit backPressed(); });
    android_system::onLink([this](const QString& l) { link(l); });
    android_system::onConfiguration([this] {
        readTextSize();
        windowTurned();
    });
    const QString l = android_system::startLink();
    if (!l.isEmpty()) link(l);
    watchNetwork();
    m_network.look();
    android_system::endAlerts();
    if (m_locked) unlock();
    else m_server.connectNow();
}

void PhoneApp::watchNetwork()
{
    if (!QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Reachability)) return;
    QNetworkInformation* net = QNetworkInformation::instance();
    // Only "there is none" counts: a home network without the internet is one too.
    // Qt can miss the new network when the phone goes from the Wi-Fi to the mobile one, or back: without one, Android itself
    // is asked until it has one.
    m_noNetwork.setInterval(2000);
    const auto look = [this, net] {
        const bool there = net->reachability() != QNetworkInformation::Reachability::Disconnected || android_system::hasNetwork();
        m_server.networkIs(there);
        if (there) m_noNetwork.stop();
        else if (!m_noNetwork.isActive()) m_noNetwork.start();
    };
    connect(&m_noNetwork, &QTimer::timeout, this, look);
    connect(net, &QNetworkInformation::reachabilityChanged, this, look);
    connect(net, &QNetworkInformation::transportMediumChanged, &m_server, &PhoneServer::networkChanged);
    look();
}

void PhoneApp::setActive(bool active)
{
    m_console.setResting(!active);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!active) {
        if (!m_away) m_away = now;
        m_server.appActive(false);
        m_docker.rest();
        m_jellyfin.rest();
        return;
    }
    const qint64 away = m_away ? now - m_away : 0;
    m_away = 0;
    readTextSize();
    if (!m_begun) return;
    applyBars();
    m_network.lookHere();
    emit settingsChanged();   // the phone's own lock may have been set up meanwhile
    // Away for more than a minute: asked again, as at the start.
    if (away > 60000 && lock() && canLock() && !m_unlocking) {
        setLocked(true);
        unlock();
    }
    if (!m_locked) backToServer();
}

void PhoneApp::backToServer()
{
    // First of all whether the connection still works, with a short wait: anything asked before it would wait for a
    // broken one as long as the system does, and keep that check from starting (Home then went on showing old numbers).
    m_server.appActive(true);
    m_network.lookAtServer();
}

void PhoneApp::setLocked(bool on)
{
    if (on == m_locked) return;
    m_locked = on;
    emit lockedChanged();
}

void PhoneApp::unlock()
{
    if (!m_locked || m_unlocking) return;
    if (!canLock()) {   // the phone's own lock was taken away: nothing to ask with
        setLocked(false);
        m_server.connectNow();
        return;
    }
    m_unlocking = true;
    android_system::askToUnlock(QStringLiteral("Unlock " APP_NAME), QStringLiteral("It can sign in to your server"), [this](bool ok) {
        m_unlocking = false;
        if (!ok) return;   // the Unlock button stays
        setLocked(false);
        if (m_server.isOn()) backToServer();
        else m_server.connectNow();
        if (!m_waitingLink.isEmpty()) link(std::exchange(m_waitingLink, QString()));
    });
}

bool PhoneApp::canLock() const { return android_system::hasScreenLock(); }

void PhoneApp::setLock(bool on) { m_store.set(QStringLiteral("lock"), on); }

void PhoneApp::setAllowDelete(bool on)
{
    if (on == allowDelete()) return;
    if (!on) return m_store.set(QStringLiteral("allow_delete"), false);
    ask(Question{QStringLiteral("Allow Deleting From This Phone?"),
                 QStringLiteral("Files then has a Trash button: it moves things to the server's Trash. Docker can remove containers, images, volumes and networks: for those there is no Trash. Both ask each time."),
                 {}, {}, {QStringLiteral("Allow"), QStringLiteral("Cancel")}, true},
        [this](int button, const QString&) {
            if (button == 0) m_store.set(QStringLiteral("allow_delete"), true);
            else emit settingsChanged();   // the switch goes back
        });
}

void PhoneApp::setTextSize(int s) { m_store.set(QStringLiteral("text_size"), qBound(9, s, 24)); }

void PhoneApp::setKeepOn(bool on)
{
    m_store.set(QStringLiteral("keep_on"), on);
    updateKeepOn();
}

void PhoneApp::setConsoleShown(bool on)
{
    m_consoleShown = on;
    if (!on) m_console.forgetLater();
    updateKeepOn();
}

void PhoneApp::updateKeepOn()
{
    // Android holds an app's network back when the screen is off: an upload would stand still, unless the app stays connected.
    // (While it waits for a connection there's nothing to send.)
    android_system::keepScreenOn((m_consoleShown && keepOn()) || (!m_files.work().isEmpty() && m_files.waiting().isEmpty() && !stay()));
}

void PhoneApp::leave() { android_system::leaveApp(); }

// ---------------------------------------------------------------------------------------------------------------
// Questions

void PhoneApp::ask(const Question& q, Answer a)
{
    m_asked.enqueue(Asked{m_nextId++, q, std::move(a)});
    if (m_asked.size() == 1) emit questionChanged();
}

QVariantMap PhoneApp::question() const
{
    if (m_asked.isEmpty()) return {};
    const Asked& a = m_asked.head();
    return {{QStringLiteral("id"), a.id},          {QStringLiteral("title"), a.q.title},     {QStringLiteral("text"), a.q.text},
            {QStringLiteral("input"), a.q.input},  {QStringLiteral("typed"), a.q.typed},     {QStringLiteral("buttons"), a.q.buttons},
            {QStringLiteral("danger"), a.q.danger}, {QStringLiteral("checked"), bool(a.q.wrong)}, {QStringLiteral("trouble"), a.q.trouble}};
}

QString PhoneApp::wrongWith(int id, const QString& typed) const
{
    if (m_asked.isEmpty() || m_asked.head().id != id || !m_asked.head().q.wrong) return {};
    return m_asked.head().q.wrong(typed);
}

void PhoneApp::answer(int id, int button, const QString& typed)
{
    if (m_asked.isEmpty() || m_asked.head().id != id) return;
    const Asked a = m_asked.dequeue();
    if (a.a) a.a(button, typed);
    emit questionChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// Servers

QVariantList PhoneApp::servers() const
{
    QVariantList l;
    for (const core::SshProfile& p : m_store.servers()) {
        const bool current = p.name == m_store.current();
        l << QVariantMap{{QStringLiteral("name"), p.name},
                         {QStringLiteral("home"), p.host.isEmpty() ? QString() : QStringLiteral("%1@%2").arg(p.user, p.host)},
                         {QStringLiteral("tailscale"), p.tailscaleHost.isEmpty() ? QString() : QStringLiteral("%1@%2").arg(p.user, p.tailscaleHost)},
                         {QStringLiteral("current"), current},
                         {QStringLiteral("readOnly"), p.readOnly},
                         {QStringLiteral("state"), current ? m_server.stateName() : QStringLiteral("off")}};
    }
    return l;
}

// The form's list of media folders: [{path, holds}]. (One path alone is understood too.)
static QVariantList mediaFields(const core::SshProfile& p)
{
    QVariantList l;
    for (const core::MediaFolder& m : p.media()) l << QVariantMap{{QStringLiteral("path"), m.path}, {QStringLiteral("holds"), m.holds}};
    return l;
}

static QList<core::MediaFolder> mediaTyped(const QVariant& v)
{
    QList<core::MediaFolder> l;
    if (v.typeId() == QMetaType::QString) return {{core::mediafolders::tidy(v.toString()), {}}};
    for (const QVariant& x : v.toList())
        l << core::MediaFolder{core::mediafolders::tidy(x.toMap().value(QStringLiteral("path")).toString()), x.toMap().value(QStringLiteral("holds")).toString()};
    return l;
}

QString PhoneApp::holdsText(const QString& holds) const { return core::mediafolders::holdsText(holds); }
QString PhoneApp::guessHolds(const QString& folder) const { return core::mediafolders::guessHolds(folder); }

QVariantMap PhoneApp::serverFields(const QString& name) const
{
    const core::SshProfile p = m_store.server(name);
    // Nobody typed a name: it was called by its address, and is called by the new one when that is changed.
    const QString typed = p.name == p.host || p.name == p.tailscaleHost ? QString() : p.name;
    return {{QStringLiteral("name"), typed}, {QStringLiteral("host"), p.host}, {QStringLiteral("tailscale"), p.tailscaleHost},
            {QStringLiteral("user"), p.user}, {QStringLiteral("port"), QString::number(p.port)}, {QStringLiteral("media"), mediaFields(p)},
            {QStringLiteral("trusted"), p.trustedKey}};
}

QVariantMap PhoneApp::checkServer(const QVariantMap& f) const
{
    core::SshProfile typed;
    typed.host = f.value(QStringLiteral("host")).toString();
    typed.tailscaleHost = f.value(QStringLiteral("tailscale")).toString();
    typed.user = f.value(QStringLiteral("user")).toString().trimmed();
    typed.takeApart();
    auto get = [&f, &typed](const char* k) {
        const QLatin1String key(k);
        return key == QLatin1String("host") ? typed.host.trimmed() : key == QLatin1String("tailscale") ? typed.tailscaleHost.trimmed() : key == QLatin1String("user") ? typed.user : f.value(key).toString().trimmed();
    };
    QVariantMap wrong;
    if (get("host").isEmpty() && get("tailscale").isEmpty()) wrong.insert(QStringLiteral("host"), QStringLiteral("Type an address: at home, in Tailscale, or both."));
    static const QRegularExpression notInOne(QStringLiteral("[\\s/@]"));
    for (const char* k : {"host", "tailscale"})
        if (get(k).contains(notInOne)) wrong.insert(QString::fromLatin1(k), QStringLiteral("An address is only the name or the number, such as 192.168.1.20."));
    if (get("user").isEmpty()) wrong.insert(QStringLiteral("user"), QStringLiteral("Type the user name you sign in with on the server."));
    bool number = true;
    const int port = get("port").isEmpty() ? 22 : get("port").toInt(&number);
    if (!number || port < 1 || port > 65535) wrong.insert(QStringLiteral("port"), QStringLiteral("The port is a number from 1 to 65535 (usually 22)."));
    const QList<core::MediaFolder> media = mediaTyped(f.value(QStringLiteral("media")));
    for (qsizetype i = 0; i < media.size(); ++i) {                 // (an empty one is left out)
        if (media.at(i).path.isEmpty()) continue;
        const QString no = media.at(i).path.startsWith(QLatin1Char('/')) ? core::mediafolders::problem(media.at(i).path, media.mid(0, i))
                                                                         : QStringLiteral("The media folder is a full path, starting with a slash.");
        if (no.isEmpty()) continue;
        wrong.insert(QStringLiteral("media"), no);
        if (i > 0) wrong.insert(QStringLiteral("mediaAt"), int(i));
        break;
    }
    return wrong;
}

QString PhoneApp::saveServer(const QVariantMap& f, const QString& old)
{
    const QVariantMap wrong = checkServer(f);
    for (const char* k : {"host", "tailscale", "user", "port", "media"})
        if (const QString w = wrong.value(QString::fromLatin1(k)).toString(); !w.isEmpty()) return w;
    auto get = [&f](const char* k) { return f.value(QString::fromLatin1(k)).toString().trimmed(); };
    core::SshProfile p = old.isEmpty() ? core::SshProfile() : m_store.server(old);
    const core::SshProfile before = p;
    p.name = get("name");
    p.host = get("host");
    p.tailscaleHost = get("tailscale");
    p.user = get("user");
    p.setMedia(mediaTyped(f.value(QStringLiteral("media"))));
    p.port = get("port").isEmpty() ? 22 : get("port").toInt();
    p.takeApart();
    if (old.isEmpty()) p.trustedKey = get("trusted");
    else if (p.host != before.host && p.tailscaleHost != before.tailscaleHost) p.trustedKey.clear();   // another machine
    if (p.through == QLatin1String("tailscale") && p.tailscaleHost.isEmpty()) p.through = QStringLiteral("auto");
    if (p.through == QLatin1String("address") && p.host.isEmpty()) p.through = QStringLiteral("auto");
    const bool current = !old.isEmpty() && old == m_store.current();
    const QString name = m_store.putServer(p, old);
    const QString password = p.readOnly ? QString() : f.value(QStringLiteral("password")).toString();   // (it's for adding this phone's key there)
    if (old.isEmpty() || !password.isEmpty()) m_server.connectWith(name, password);
    else if (current && (p.host != before.host || p.tailscaleHost != before.tailscaleHost || p.port != before.port || p.user != before.user)) m_server.connectWith(name, QString());
    return {};
}

void PhoneApp::removeServer(const QString& name)
{
    ask(Question{QStringLiteral("Remove %1 From This Phone?").arg(name),
                 QStringLiteral("Only the entry in this app goes: nothing on the server changes. This phone's key stays on the server until you take it out there."), {}, {},
                 {QStringLiteral("Remove"), QStringLiteral("Cancel")}, true},
        [this, name](int button, const QString&) {
            if (button != 0) return;
            const bool current = name == m_store.current();
            if (current) m_server.disconnectNow();
            m_store.removeServer(name);
            emit said(QStringLiteral("%1 was removed from this phone.").arg(name));
        });
}

void PhoneApp::setReadOnly(const QString& name, bool on)
{
    if (!m_store.hasServer(name) || m_store.server(name).readOnly == on) return;
    if (on) {
        // What is under way would be cut off in the middle.
        QString now;
        if (name == m_store.current())
            now = !m_files.changing().isEmpty() ? m_files.changing() : !m_docker.doingNow().isEmpty() ? m_docker.doingNow()
                : !m_services.working().isEmpty() ? m_services.working() : m_configs.changing() ? m_configs.name() : QString();
        if (!now.isEmpty()) {
            while (now.endsWith(QChar(0x2026))) now.chop(1);
            emit said(QStringLiteral("Something is being changed there right now (%1). Wait for it, or stop it.").arg(now));
            return;
        }
        m_store.setReadOnly(name, true);
        emit said(QStringLiteral("%1 is read only now: " APP_NAME " changes nothing on it.").arg(name));
        return;
    }
    ask(Question{QStringLiteral("Turn Read Only Off?"),
                 QStringLiteral("Let " APP_NAME " change things on “%1” again?\n\nFiles there can be changed and deleted from here then, and its containers started and stopped.").arg(name),
                 {}, {}, {QStringLiteral("Turn Off"), QStringLiteral("Cancel")}},
        [this, name](int button, const QString&) {
            if (button != 0) return;
            emit said(QStringLiteral("Read Only is off. " APP_NAME " can change things on %1 again.").arg(name));
            m_store.setReadOnly(name, false);
        });
}

void PhoneApp::link(const QString& code)
{
    if (m_locked) {
        m_waitingLink = code;
        return;
    }
    core::SshProfile p;
    if (!core::care::fromPhoneCode(code, &p)) {
        emit said(QStringLiteral("That isn't a code from the PC app (Files, Add to Phone)."));
        return;
    }
    // Only filled in: a link from anywhere never makes the app connect by itself.
    emit codeRead({{QStringLiteral("name"), p.name}, {QStringLiteral("host"), p.host}, {QStringLiteral("tailscale"), p.tailscaleHost},
                   {QStringLiteral("user"), p.user}, {QStringLiteral("port"), QString::number(p.port)}, {QStringLiteral("media"), mediaFields(p)},
                   {QStringLiteral("trusted"), p.trustedKey}});
}

void PhoneApp::scan()
{
    android_system::scanCode([this](const QString& code, const QString& error) {
        if (!code.isEmpty()) link(code);
        else if (!error.isEmpty()) emit said(QStringLiteral("The scanner didn't open: %1 The phone's own camera app reads the code too.").arg(error));
    });
}

QString PhoneApp::keyText() const
{
    if (!hasKey()) return QStringLiteral("Made when this phone connects for the first time, and kept locked by Android.");
    const QString comment = m_store.publicKeyLine().section(QLatin1Char(' '), 2);
    const QDate made = m_store.keyMade();
    return QStringLiteral("Made on this phone on %1 and kept locked by Android. If the phone is lost, open .ssh/authorized_keys on the server from the PC and "
                          "take out the line that ends in \"%2\".").arg(QLocale::system().toString(made, QLocale::ShortFormat), comment);
}

void PhoneApp::copyKey()
{
    QGuiApplication::clipboard()->setText(m_store.publicKeyLine());
    emit said(QStringLiteral("The public key was copied. (It isn't secret: only the other half is.)"));
}
