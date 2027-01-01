#include "PhoneStore.h"

#include "AndroidSystem.h"
#include "app/AppData.h"
#include "core/KeptFile.h"

#include <QThread>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>

namespace {
QString g_folder;

// Empty: written; otherwise what went wrong.
QString writeFile(const QString& path, const QJsonObject& o)
{
    QString why;
    return core::kept::write(path, QJsonDocument(o).toJson(), &why) ? QString() : QStringLiteral("The phone couldn't save it: %1").arg(why);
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
    const auto read = [this](const char* name) { return core::kept::read(QDir(m_folder).filePath(QString::fromLatin1(name))); };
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
    for (const QJsonValue& v : o.value(QLatin1String("unfinished_uploads")).toArray()) {
        UnfinishedUpload u{++m_lastUpload, v[QLatin1String("server")].toString(), v[QLatin1String("folder")].toString(), {}};
        for (const QJsonValue& f : v[QLatin1String("files")].toArray())
            u.files << UnfinishedUpload::File{f[QLatin1String("address")].toString(), f[QLatin1String("name")].toString(), f[QLatin1String("size")].toInteger(-1)};
        if (indexOf(u.server) >= 0 && !u.folder.isEmpty() && !u.files.isEmpty()) m_uploads << u;
    }
    QStringList needed;
    for (const UnfinishedUpload& u : std::as_const(m_uploads))
        for (const UnfinishedUpload::File& f : u.files) needed << f.address;
    android_system::letGoOfFilesBut(needed);
    m_settings = o.value(QLatin1String("settings")).toObject();
    // What the looks for alerts kept (android_system::endAlerts). Can go after 2027.
    m_settings.remove(QStringLiteral("alerts"));
    QFile::remove(QDir(m_folder).filePath(QStringLiteral("alerts.json")));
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
    QJsonObject o{{QStringLiteral("servers"), servers}, {QStringLiteral("current"), m_current}, {QStringLiteral("configs"), configs},
                  {QStringLiteral("commands"), commands}, {QStringLiteral("settings"), m_settings}};
    QJsonArray uploads;
    for (const UnfinishedUpload& u : std::as_const(m_uploads)) {
        QJsonArray files;
        for (const UnfinishedUpload::File& f : u.files)
            files << QJsonObject{{QStringLiteral("address"), f.address}, {QStringLiteral("name"), f.name}, {QStringLiteral("size"), f.size}};
        uploads << QJsonObject{{QStringLiteral("server"), u.server}, {QStringLiteral("folder"), u.folder}, {QStringLiteral("files"), files}};
    }
    if (!uploads.isEmpty()) o.insert(QStringLiteral("unfinished_uploads"), uploads);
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
        if (!sameServer(m_servers.at(i), p)) {                       // another computer now
            forgetUploads([&old](const UnfinishedUpload& u) { return u.server == old; });
            partsOf(old, {});
        }
        m_servers[i] = p;
        if (old != p.name) {
            for (UnfinishedUpload& u : m_uploads)
                if (u.server == old) u.server = p.name;
            if (m_configs.contains(old)) m_configs.insert(p.name, m_configs.take(old));
            partsOf(old, p.name);
            if (m_current == old) m_current = p.name;
            core::SshSession::renameReadOnly(old, p.name);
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
    partsOf(name, {});
    forgetUploads([&name](const UnfinishedUpload& u) { return u.server == name; });
    const bool used = m_current == name;
    if (used) m_current = m_servers.isEmpty() ? QString() : m_servers.first().name;
    save();
    emit serversChanged();
    if (used) emit currentChanged();
}

void PhoneStore::partsOf(const QString& server, const QString& now)
{
    for (const QString& part : {QStringLiteral("overview"), QStringLiteral("jellyfin")}) {
        QJsonObject all = object(part);
        const QJsonValue v = all.take(server);
        if (v.isUndefined()) continue;
        if (!now.isEmpty()) all.insert(now, v);
        m_settings.insert(part, all);
    }
    const QString secretOf = QStringLiteral("jellyfin/") + server;
    if (!m_secrets.contains(secretOf)) return;
    const QString kept = now.isEmpty() ? QString() : secret(secretOf);
    setSecret(secretOf, {});
    m_secrets.remove(secretOf);
    if (!kept.isEmpty()) setSecret(QStringLiteral("jellyfin/") + now, kept);
}

void PhoneStore::setCurrent(const QString& name)
{
    if (name == m_current || indexOf(name) < 0) return;
    m_current = name;
    save();
    emit currentChanged();
}

void PhoneStore::setReadOnly(const QString& server, bool on)
{
    const int i = indexOf(server);
    if (i < 0 || m_servers.at(i).readOnly == on) return;
    m_servers[i].readOnly = on;
    save();   // sets the lock too
    emit serversChanged();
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

UnfinishedUpload PhoneStore::unfinishedUpload() const
{
    for (const UnfinishedUpload& u : m_uploads)
        if (u.server == m_current) return u;
    return {};
}

int PhoneStore::rememberUpload(UnfinishedUpload u)
{
    u.id = ++m_lastUpload;
    m_uploads << u;
    save();
    return u.id;
}

void PhoneStore::setUploadSizes(int id, const QList<qint64>& sizes)
{
    for (UnfinishedUpload& u : m_uploads) {
        if (u.id != id || u.files.size() != sizes.size()) continue;
        for (qsizetype i = 0; i < sizes.size(); ++i) u.files[i].size = sizes.at(i);
        save();
    }
}

void PhoneStore::uploadedFile(int id, const QString& address)
{
    for (UnfinishedUpload& u : m_uploads) {
        if (u.id != id) continue;
        const auto f = std::find_if(u.files.begin(), u.files.end(), [&address](const UnfinishedUpload::File& x) { return x.address == address; });
        if (f == u.files.end()) return;
        const UnfinishedUpload::File gone = *f;
        u.files.erase(f);
        letGoOf({gone});
        save();
        return;
    }
}

void PhoneStore::forgetUpload(int id)
{
    const qsizetype before = m_uploads.size();
    forgetUploads([id](const UnfinishedUpload& u) { return u.id == id; });
    if (m_uploads.size() != before) save();
}

void PhoneStore::forgetUploads(const std::function<bool(const UnfinishedUpload&)>& which)
{
    QList<UnfinishedUpload::File> files;
    for (const UnfinishedUpload& u : std::as_const(m_uploads))
        if (which(u)) files << u.files;
    m_uploads.removeIf(which);
    letGoOf(files);
}

void PhoneStore::letGoOf(const QList<UnfinishedUpload::File>& files)
{
    for (const UnfinishedUpload::File& f : files) {
        const bool needed = std::any_of(m_uploads.cbegin(), m_uploads.cend(), [&f](const UnfinishedUpload& u) {
            return std::any_of(u.files.cbegin(), u.files.cend(), [&f](const UnfinishedUpload::File& x) { return x.address == f.address; });
        });
        if (!needed) android_system::letGoOfFile(f.address);
    }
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
    // (Android's key store doesn't always answer at once.)
    for (int i = 0; i < 4 && pair->privatePem.isEmpty() && m_secrets.contains(QStringLiteral("phone-key")); ++i) {
        QThread::msleep(150);
        pair->privatePem = secret(QStringLiteral("phone-key")).toUtf8();
    }
    if (!pair->privatePem.isEmpty() && !pair->publicLine.isEmpty()) return true;
    // The first time (or Android's key store no longer opens the old one, which is kept all the same): a new key. The date
    // tells two of them apart in the server's list.
    if (m_secrets.contains(QStringLiteral("phone-key"))) m_secrets.insert(QStringLiteral("phone-key-of-") + m_settings.value(QStringLiteral("key_made")).toString(), m_secrets.value(QStringLiteral("phone-key")));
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
