#include "PhoneStore.h"

#include "AndroidSystem.h"
#include "app/AppData.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace {
QString g_folder;

// Empty: written; otherwise what went wrong.
QString writeFile(const QString& path, const QJsonObject& o)
{
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit()) return QString();
    return QStringLiteral("The phone couldn't save it: %1").arg(f.errorString());
}
}

// Where the shared SSH code keeps the known server keys (SshConnection.cpp).
namespace appdata {
QString folder() { return g_folder; }
}

PhoneStore::PhoneStore(const QString& folder, QObject* parent) : QObject(parent), m_folder(folder)
{
    QDir().mkpath(folder);
    g_folder = folder;
    m_writer.setMaxThreadCount(1);   // one after the other, in order
    load();
}

void PhoneStore::load()
{
    auto read = [this](const char* name) {
        QFile f(QDir(m_folder).filePath(QString::fromLatin1(name)));
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    };
    const QJsonObject o = read("phone.json");
    m_secrets = read("secrets.json");
    for (const QJsonValue& v : o.value(QLatin1String("servers")).toArray()) {
        const core::SshProfile p = core::SshProfile::fromJson(v.toObject());
        if (!p.name.isEmpty()) m_servers << p;
        core::SshSession::setReadOnly(p.name, p.readOnly);
    }
    m_current = o.value(QLatin1String("current")).toString();
    if (indexOf(m_current) < 0) m_current = m_servers.isEmpty() ? QString() : m_servers.first().name;
    const QJsonObject configs = o.value(QLatin1String("configs")).toObject();
    for (auto it = configs.begin(); it != configs.end(); ++it) {
        QStringList l;
        for (const QJsonValue& v : it.value().toArray()) l << v.toString();
        m_configs.insert(it.key(), l);
    }
    m_settings = o.value(QLatin1String("settings")).toObject();
    if (o.contains(QLatin1String("commands"))) {
        for (const QJsonValue& v : o.value(QLatin1String("commands")).toArray())
            m_commands << SavedCommand{v[QLatin1String("name")].toString(), v[QLatin1String("command")].toString()};
    } else {   // a few to start with; none of them changes anything
        m_commands = {{QStringLiteral("Containers"), QStringLiteral("docker ps")},
                      {QStringLiteral("Drive Space"), QStringLiteral("df -h")},
                      {QStringLiteral("Processes"), QStringLiteral("htop || top")}};
    }
}

bool PhoneStore::write(const QString& file, const QJsonObject& o)
{
    const QString error = writeFile(QDir(m_folder).filePath(file), o);
    if (!error.isEmpty()) emit trouble(error);
    return error.isEmpty();
}

void PhoneStore::save()
{
    QJsonArray servers, commands;
    for (const core::SshProfile& p : std::as_const(m_servers)) {
        servers << p.toJson();
        core::SshSession::setReadOnly(p.name, p.readOnly);
    }
    for (const SavedCommand& c : m_commands) commands << QJsonObject{{QStringLiteral("name"), c.name}, {QStringLiteral("command"), c.command}};
    QJsonObject configs;
    for (auto it = m_configs.begin(); it != m_configs.end(); ++it) configs.insert(it.key(), QJsonArray::fromStringList(it.value()));
    const QJsonObject o{{QStringLiteral("servers"), servers}, {QStringLiteral("current"), m_current}, {QStringLiteral("configs"), configs},
                        {QStringLiteral("commands"), commands}, {QStringLiteral("settings"), m_settings}};
    // In the background: a file is only safe after a flush, which takes seconds while the phone writes something big. Of
    // several waiting only the newest is written.
    const int turn = ++m_saves;
    m_writer.start([this, o, turn, path = QDir(m_folder).filePath(QStringLiteral("phone.json"))] {
        if (turn != m_saves) return;
        const QString error = writeFile(path, o);
        if (!error.isEmpty()) QMetaObject::invokeMethod(this, [this, error] { emit trouble(error); }, Qt::QueuedConnection);
    });
}

int PhoneStore::indexOf(const QString& name) const
{
    for (int i = 0; i < m_servers.size(); ++i)
        if (m_servers.at(i).name == name) return i;
    return -1;
}

core::SshProfile PhoneStore::server(const QString& name) const
{
    const int i = indexOf(name);
    return i >= 0 ? m_servers.at(i) : core::SshProfile();
}

// The same computer: one of its addresses stayed. (Its name, its folders or the way there may be new.)
static bool sameServer(const core::SshProfile& a, const core::SshProfile& b)
{
    return a.user == b.user && a.port == b.port && ((!a.host.isEmpty() && a.host == b.host) || (!a.tailscaleHost.isEmpty() && a.tailscaleHost == b.tailscaleHost));
}

QString PhoneStore::putServer(core::SshProfile p, const QString& old)
{
    const QString currentWas = m_current;
    const core::SshProfile was = server(m_current);
    p.name = p.name.trimmed();
    if (p.name.isEmpty()) p.name = p.host.isEmpty() ? p.tailscaleHost : p.host;
    const QString wanted = p.name;
    for (int n = 2; p.name != old && indexOf(p.name) >= 0; ++n) p.name = QStringLiteral("%1 (%2)").arg(wanted).arg(n);
    p.keyData.clear();
    const int i = old.isEmpty() ? -1 : indexOf(old);
    if (i >= 0) {
        m_servers[i] = p;
        if (old != p.name) {
            if (m_configs.contains(old)) m_configs.insert(p.name, m_configs.take(old));
            if (m_current == old) m_current = p.name;
        }
    } else {
        m_servers << p;
    }
    if (m_current.isEmpty()) m_current = p.name;
    save();
    emit serversChanged();
    // What belongs to the server in use (its folder, a console, a transfer) goes only when it's another one now.
    if (currentWas.isEmpty() || !sameServer(was, server(m_current))) emit currentChanged();
    return p.name;
}

void PhoneStore::removeServer(const QString& name)
{
    const int i = indexOf(name);
    if (i < 0) return;
    m_servers.removeAt(i);
    m_configs.remove(name);
    const bool used = m_current == name;
    if (used) m_current = m_servers.isEmpty() ? QString() : m_servers.first().name;
    save();
    emit serversChanged();
    if (used) emit currentChanged();
}

void PhoneStore::setCurrent(const QString& name)
{
    if (name == m_current || indexOf(name) < 0) return;
    m_current = name;
    save();
    emit currentChanged();
}

void PhoneStore::setPinnedConfigs(const QString& server, const QStringList& paths)
{
    if (m_configs.value(server) == paths) return;
    m_configs.insert(server, paths);
    save();
    emit configsChanged();
}

void PhoneStore::setCommands(const QList<SavedCommand>& c)
{
    m_commands = c;
    save();
    emit commandsChanged();
}

void PhoneStore::set(const QString& key, const QJsonValue& v)
{
    if (m_settings.value(key) == v) return;
    m_settings.insert(key, v);
    save();
    emit settingsChanged();
}

QString PhoneStore::secret(const QString& name)
{
    const auto known = m_open.constFind(name);
    if (known != m_open.constEnd()) return *known;
    const QByteArray sealed = QByteArray::fromBase64(m_secrets.value(name).toString().toLatin1());
    const QString plain = QString::fromUtf8(android_system::unseal(sealed));
    if (!plain.isEmpty()) m_open.insert(name, plain);
    return plain;
}

bool PhoneStore::setSecret(const QString& name, const QString& value)
{
    if (secret(name) == value) return true;
    if (value.isEmpty()) {
        m_open.remove(name);
        m_secrets.remove(name);
    } else {
        const QByteArray sealed = android_system::seal(value.toUtf8());
        if (sealed.isEmpty()) return false;
        m_open.insert(name, value);
        m_secrets.insert(name, QString::fromLatin1(sealed.toBase64()));
    }
    return write(QStringLiteral("secrets.json"), m_secrets);
}

bool PhoneStore::phoneKey(core::sshkeys::KeyPair* pair, QString* error)
{
    pair->privatePem = secret(QStringLiteral("phone-key")).toUtf8();
    pair->publicLine = publicKeyLine();
    if (!pair->privatePem.isEmpty() && !pair->publicLine.isEmpty()) return true;
    // The first time (or Android's key store no longer opens the old one): a new key. The date tells two of them apart
    // in the server's list.
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    if (!core::sshkeys::makeKeyInMemory(QStringLiteral("packrat-phone-%1").arg(today), pair, error)) return false;
    if (!setSecret(QStringLiteral("phone-key"), QString::fromUtf8(pair->privatePem))) {
        if (error) *error = QStringLiteral("Android couldn't lock this phone's key away, so it wasn't kept.");
        return false;
    }
    m_settings.insert(QStringLiteral("public_key"), pair->publicLine);
    m_settings.insert(QStringLiteral("key_made"), today);
    save();
    emit settingsChanged();
    return true;
}
