// What the phone app keeps, in its own folder: the servers and the settings (phone.json), and the secrets sealed by
// Android's key store (secrets.json): this phone's SSH key, DuckDNS's token, Nginx Proxy Manager's password, the sign-in of
// each server's Jellyfin. A server's password is never kept, nor Jellyfin's.
#pragma once

#include "core/Ssh.h"
#include "core/SshKeys.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <functional>

struct SavedCommand {
    QString name, command;
};

// An upload that isn't done: with this it goes on after Android ended the app. No contents, only where they are.
struct UnfinishedUpload {
    struct File {
        QString address, name;        // address: Android's (content://...), or a file's
        qint64 size = -1;             // -1: not known yet
    };
    int id = 0;                       // for as long as the app runs
    QString server, folder;
    QList<File> files;                // those that aren't on the server yet
};

class PhoneStore : public QObject {
    Q_OBJECT
public:
    explicit PhoneStore(const QString& folder, QObject* parent = nullptr);
    QString folder() const { return m_folder; }

    // ---- Servers ----
    const QList<core::SshProfile>& servers() const { return m_servers; }
    bool hasServer(const QString& name) const { return indexOf(name) >= 0; }
    core::SshProfile server(const QString& name) const;
    // Adds it, or replaces the one called `old`. Its name is made unique; the name it got is returned.
    QString putServer(core::SshProfile p, const QString& old = QString());
    void removeServer(const QString& name);
    QString current() const { return m_current; }
    void setCurrent(const QString& name);
    // Read Only (core/Ssh.h): this phone's own switch for this server. The PC has another one.
    void setReadOnly(const QString& server, bool on);

    QStringList pinnedConfigs(const QString& server) const { return m_configs.value(server); }
    void setPinnedConfigs(const QString& server, const QStringList& paths);
    QList<SavedCommand> commands() const { return m_commands; }
    void setCommands(const QList<SavedCommand>& c);

    // ---- Uploads that aren't done ----
    // The first one for the server in use; id 0: none.
    UnfinishedUpload unfinishedUpload() const;
    int rememberUpload(UnfinishedUpload u);                         // its id
    void setUploadSizes(int id, const QList<qint64>& sizes);
    void uploadedFile(int id, const QString& address);              // this one is there: the others are left
    void forgetUpload(int id);                                      // done, stopped, or it can't be gone on with

    // ---- Settings (each saved at once) ----
    QString text(const QString& key, const QString& fallback = QString()) const { return m_settings.value(key).toString(fallback); }
    bool on(const QString& key, bool fallback) const { return m_settings.value(key).toBool(fallback); }
    int number(const QString& key, int fallback) const { return m_settings.value(key).toInt(fallback); }
    QStringList list(const QString& key) const { return m_settings.value(key).toVariant().toStringList(); }
    QJsonObject object(const QString& key) const { return m_settings.value(key).toObject(); }
    void set(const QString& key, const QJsonValue& v);

    // ---- Secrets ----
    QString secret(const QString& name);
    bool setSecret(const QString& name, const QString& value);       // empty: forgotten

    // This phone's own key, made the first time it's needed. False (and *error): Android couldn't lock it away.
    bool phoneKey(core::sshkeys::KeyPair* pair, QString* error);
    QString publicKeyLine() const { return text(QStringLiteral("public_key")); }
    QDate keyMade() const { return QDate::fromString(text(QStringLiteral("key_made")), Qt::ISODate); }

signals:
    void serversChanged();
    void currentChanged();
    void settingsChanged();
    void configsChanged();
    void commandsChanged();
    void trouble(const QString& text);                               // couldn't be saved

private:
    int indexOf(const QString& name) const;
    void partsOf(const QString& server, const QString& now);        // what the screens keep of it goes along with its new name; empty: is forgotten
    void forgetUploads(const std::function<bool(const UnfinishedUpload&)>& which);
    void letGoOf(const QList<UnfinishedUpload::File>& files);       // Android's permission to read them, unless another one needs it
    void load();
    void save();
    bool write(const QString& file, const QJsonObject& o);

    QString m_folder;
    QList<core::SshProfile> m_servers;
    QString m_current;
    QHash<QString, QStringList> m_configs;
    QList<SavedCommand> m_commands;
    QList<UnfinishedUpload> m_uploads;
    int m_lastUpload = 0;
    QJsonObject m_settings, m_secrets;
    QHash<QString, QString> m_open;                                  // secrets read already
    std::atomic<int> m_saves{0};
    QThreadPool m_writer;                                            // last: its work is done before the rest goes
};
