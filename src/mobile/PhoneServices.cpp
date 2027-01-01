#include "PhoneServices.h"

#include "core/Format.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace care = core::care;

PhoneServices::PhoneServices(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_server(server), m_ask(std::move(ask))
{
    connect(&store, &PhoneStore::currentChanged, this, [this] {
        ++m_round;
        m_list.clear();
        m_loading = m_looked = false;
        m_working.clear();
        emit changed();
    });
}

QVariantList PhoneServices::list() const
{
    QVariantList l;
    for (const care::Service& s : m_list) {
        QString state = s.name == m_working ? QStringLiteral("Working…") : s.state;
        if (s.name != m_working && s.running && s.since.isValid()) {
            QString since = core::fmt::when(s.since);
            if (since.startsWith(QLatin1String("Today")) || since.startsWith(QLatin1String("Yesterday"))) since[0] = since.at(0).toLower();
            state = QStringLiteral("Running since %1").arg(since);
        }
        l << QVariantMap{{QStringLiteral("name"), s.title()}, {QStringLiteral("state"), state},
                         {QStringLiteral("running"), s.running}, {QStringLiteral("docker"), s.docker}, {QStringLiteral("working"), s.name == m_working},
                         {QStringLiteral("what"), s.docker ? s.image : QStringLiteral("System Service")}};
    }
    return l;
}

void PhoneServices::refresh()
{
    if (!m_server.isOn() || m_loading) return;
    m_loading = true;
    emit changed();
    const int round = ++m_round;
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(care::servicesCommand(), &out, nullptr, nullptr, &e);
        return out;
    }, [this, round](QByteArray out) {
        if (round != m_round) return;
        m_loading = false;
        m_looked = true;
        QList<care::Service> now = care::parseServices(QString::fromUtf8(out));
        if (std::exchange(m_keepOrder, false)) {
            // After Stop or Start the service stays where it was, under the finger; new ones go to the end.
            auto was = [this](const care::Service& s) {
                for (int i = 0; i < m_list.size(); ++i)
                    if (m_list.at(i).name == s.name && m_list.at(i).docker == s.docker) return i;
                return int(m_list.size());
            };
            std::stable_sort(now.begin(), now.end(), [&was](const care::Service& a, const care::Service& b) { return was(a) < was(b); });
        }
        m_list = now;
        emit changed();
    });
}

void PhoneServices::act(int row, const QString& what)
{
    if (row < 0 || row >= m_list.size() || !m_working.isEmpty() || !m_server.mayChange()) return;
    const care::Service s = m_list.at(row);
    if (what == QLatin1String("start")) return actNow(s, care::Action::Start);
    const bool stop = what == QLatin1String("stop");
    // Stopping these would cut the branch the phone sits on.
    const bool carries = m_server.throughTailscale() && (s.name.contains(QLatin1String("tailscale")) || s.name == QLatin1String("docker"));
    QString text = stop ? QStringLiteral("%1 stays off until it's started again.").arg(s.title()) : QStringLiteral("%1 is off for a moment.").arg(s.title());
    if (carries) text += QStringLiteral("\n\nThis phone is connected through Tailscale right now: the connection may end with it, and then only the home network gets you back in.");
    m_ask(Question{(stop ? QStringLiteral("Stop %1?") : QStringLiteral("Restart %1?")).arg(s.title()), text, {}, {},
                   {stop ? QStringLiteral("Stop") : QStringLiteral("Restart"), QStringLiteral("Cancel")}, stop || carries},
          [this, s, stop](int button, const QString&) {
              if (button == 0) actNow(s, stop ? care::Action::Stop : care::Action::Restart);
          });
}

void PhoneServices::actNow(const care::Service& s, care::Action a)
{
    if (!m_server.isOn()) {
        emit said(QStringLiteral("Not connected."));
        return;
    }
    if (s.docker && a == care::Action::Stop) emit stopping({s.name});
    m_working = s.name;
    emit changed();
    m_server.run<QString>([s, a](core::SshSession& ssh) {
        QByteArray out, err;
        QString error;
        int code = -1;
        if (!ssh.exec(care::actionCommand(s, a), &out, &err, &code, &error)) return error;
        return code == 0 ? QString() : care::actionError(s, QString::fromUtf8(err));
    }, [this, s, a](QString error) {
        m_working.clear();
        emit changed();
        emit said(!error.isEmpty() ? error
                  : a == care::Action::Start ? QStringLiteral("%1 was started.").arg(s.title())
                  : a == care::Action::Stop ? QStringLiteral("%1 was stopped.").arg(s.title()) : QStringLiteral("%1 was restarted.").arg(s.title()));
        m_keepOrder = true;
        refresh();
        m_server.refreshStatus();
    });
}

void PhoneServices::openLog(int row)
{
    if (row >= 0 && row < m_list.size()) openLogOf(m_list.at(row));
}

void PhoneServices::openLogOf(const care::Service& s)
{
    m_logOf = s;
    m_log.clear();
    refreshLog();
}

void PhoneServices::refreshLog()
{
    if (m_logOf.name.isEmpty() || !m_server.isOn()) return;
    m_logLoading = true;
    emit logChanged();
    const care::Service s = m_logOf;
    m_server.run<QByteArray>([s](core::SshSession& ssh) {
        QByteArray out;
        QString e;
        ssh.look(care::logCommand(s, 300), &out, nullptr, nullptr, &e);
        return out;
    }, [this, s](QByteArray out) {
        if (s.name != m_logOf.name) return;
        m_logLoading = false;
        // Without the colours some programs write into their logs.
        static const QRegularExpression colours(QStringLiteral("\x1b\\[[0-9;?]*[A-Za-z]"));
        m_log = QString::fromUtf8(out).remove(colours).trimmed();
        if (m_log.isEmpty()) m_log = QStringLiteral("(The log is empty.)");
        emit logChanged();
    });
}

void PhoneServices::copyLog()
{
    QGuiApplication::clipboard()->setText(m_log);
    emit said(QStringLiteral("The log was copied."));
}
