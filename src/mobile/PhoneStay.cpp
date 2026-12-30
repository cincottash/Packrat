#include "PhoneStay.h"

PhoneStay::PhoneStay(PhoneStore& store, PhoneServer& server, PhoneFiles& files, PhoneConsole& console, std::function<void(const Question&, Answer)> ask,
                     QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_files(files), m_console(console), m_ask(std::move(ask))
{
    m_soon.setSingleShot(true);
    m_soon.setInterval(1000);
    connect(&m_soon, &QTimer::timeout, this, &PhoneStay::tell);
    connect(&server, &PhoneServer::changed, this, &PhoneStay::tell);
    connect(&server, &PhoneServer::connected, this, &PhoneStay::firstTime);
    connect(&console, &PhoneConsole::stateChanged, this, &PhoneStay::tell);
    connect(&store, &PhoneStore::settingsChanged, this, &PhoneStay::tell);
    connect(&files, &PhoneFiles::workChanged, this, [this] {
        if (!m_files.work().isEmpty()) m_done.clear();
        if (!m_soon.isActive()) m_soon.start();
    });
    connect(&files, &PhoneFiles::said, this, [this](const QString& text) { m_done = text; });
    android_system::onStayEnded([this] { m_server.disconnectNow(); });
}

void PhoneStay::firstTime()
{
    if (!android_system::canStay() || m_store.on(QStringLiteral("stay_asked"), false)) return;
    m_store.set(QStringLiteral("stay_asked"), true);
    m_ask(Question{QStringLiteral("Stay Connected in the Background?"),
                   QStringLiteral("Console sessions, uploads and downloads then go on while another app is in front. Android shows a notification as long as "
                                  "it does, with a Disconnect button. This can be changed in Settings."),
                   {}, {}, {QStringLiteral("Stay Connected"), QStringLiteral("Not Now")}},
          [this](int button, const QString&) {
              if (button == 0) setOn(true);
          });
}

void PhoneStay::setOn(bool on)
{
    m_store.set(QStringLiteral("stay_connected"), on);
    // Without it Android stays connected all the same, but shows nothing.
    if (on && !android_system::mayNotify() && !m_store.on(QStringLiteral("notify_asked"), false)) askToNotify();
}

void PhoneStay::askToNotify()
{
    const bool before = m_store.on(QStringLiteral("notify_asked"), false);
    m_store.set(QStringLiteral("notify_asked"), true);
    android_system::askToNotify(before);
}

void PhoneStay::tell()
{
    if (!android_system::canStay()) return;
    android_system::Stay s;
    const bool connecting = m_server.state() == PhoneServer::State::Connecting;
    // Also while a transfer waits for the connection: Android wouldn't let the service begin again with the app in the back.
    s.on = on() && (m_server.isOn() || connecting || !m_files.work().isEmpty());
    if (s.on) {
        s.title = !m_server.isOn() && m_server.offline() ? QStringLiteral("Waiting for the network") : !m_server.isOn() ? QStringLiteral("Connecting to %1").arg(m_server.name()) : QStringLiteral("Connected to %1").arg(m_server.name());
        s.busy = !m_files.work().isEmpty();
        if (s.busy) {
            s.text = m_files.work();
            if (m_files.progress() >= 0) s.percent = qBound(0, qRound(m_files.progress() * 100), 100);
        } else if (!m_done.isEmpty()) {
            s.text = m_done;
        } else {
            s.text = m_console.state() == QLatin1String("open") ? QStringLiteral("The console session is kept") : QStringLiteral("Tap to go back to it");
        }
    }
    android_system::stay(s);
}
