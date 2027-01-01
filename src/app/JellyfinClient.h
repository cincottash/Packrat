// The user's Jellyfin server, asked over its own web interface, signed in as the user. The Jellyfin page and its places
// show what is kept here and change things through it; the Overview page shows who is watching.
//
// Signing in: with a name and password, or with Quick Connect (six digits typed on a device that is signed in). The
// server gives a token for it, kept in the system's credential store together with the address it belongs to: it is never
// sent to another one. The password isn't kept.
//
// Nothing here asks the user: whoever removes a library or a user has asked first. Nothing here deletes a media file.
#pragma once

#include "Settings.h"
#include "core/Jellyfin.h"

#include <QCache>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QJsonDocument>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;
class QUdpSocket;

class JellyfinClient : public QObject {
    Q_OBJECT
public:
    enum Part { Info, Sessions, Counts, Views, Libraries, Tasks, Activity, Users, Devices, Plugins, Packages, Repositories, Keys, Logs, Backups, Storage, Config, Encoding, Networking, Branding, PartCount };
    enum State { SignedOut, Asking, Ready, Away };                 // Away: signed in, but the server doesn't answer
    struct Answer {
        int status = 0;                                            // 0: nothing answered
        QByteArray body;
        QString error;                                             // in words, when it isn't ok
        bool ok() const { return status >= 200 && status < 300; }
        QJsonDocument json() const { return QJsonDocument::fromJson(body); }
    };
    using Then = std::function<void(const Answer&)>;
    using Done = std::function<void(bool ok, const QString& text)>;   // text: what went wrong
    using Query = QList<QPair<QString, QString>>;
    struct Server {
        QString address, name, version, id;
        bool ready = true;                                         // false: Jellyfin's own first steps aren't done
    };

    explicit JellyfinClient(Settings& s, QObject* parent = nullptr);
    ~JellyfinClient() override;
    // A made-up server for pictures of the app: these answers (path, query), these pictures, and nothing is ever sent.
    void showSample(const Server& server, const QString& user, std::function<QByteArray(const QString&, const Query&)> answers, std::function<QImage(const core::jelly::Picture&)> pictures);
    void showFoundSample(const QList<Server>& l);                  // signed out, with these found
    static void setLooksAround(bool on);                           // off in tests and pictures: look() asks nobody

    // Signing in
    void wake();                                                   // the sign-in that was kept is used from now on (the first time only)
    State state() const { return m_state; }
    bool isSignedIn() const { return m_state != SignedOut; }
    bool isRestarting() const { return m_restarting; }             // it was told to, and isn't back yet
    static QString later();                                        // for a card that has nothing to show while the server is away
    static QString wrongPassword();                                // what signIn() says then
    QString problem() const { return m_problem; }                  // Away: why; SignedOut: why the sign-in ended, if it did
    bool isAdmin() const { return m_admin; }
    QString address() const { return m_address; }
    QString user() const { return m_user; }
    QString userId() const { return m_userId; }
    const core::jelly::Info& info() const { return m_info; }
    bool atLeast(int major, int minor) const { return core::jelly::atLeast(m_info.version, major, minor); }
    void findServer(const QString& typed, std::function<void(const Server&, const QString& error)> then);
    void answers(const QString& address, std::function<void(bool)> then);     // is Jellyfin there? Asked without the sign-in
    void signIn(const QString& typed, const QString& name, const QString& password, bool stay, Done done);
    void quickConnect(const QString& typed, bool stay, std::function<void(const QString& code)> code, Done done);
    void stopQuickConnect();
    void signOut();                                                // here and on the server
    void look(bool broadcast = false);                             // servers near here: found(). broadcast: the whole network is asked
    QList<Server> foundServers() const { return m_found; }
    bool isLooking() const { return m_looking > 0; }
    static bool looksAround();
    QString token() const { return m_token; }                      // for a player that can't sign in itself
    QStringList headers() const;                                   // the sign-in, for the player that is part of this program

    // What the server says, by parts: changed(part) when it's there or didn't come
    void load(Part p);
    void loadAgain();                                              // every part that was asked for before
    bool has(Part p) const { return m_has.contains(p); }
    bool isLoading(Part p) const { return m_loading.contains(p); }
    bool isLoading() const { return !m_loading.isEmpty(); }
    QString problemOf(Part p) const { return m_problems.value(p); }
    const QList<core::jelly::Session>& sessions() const { return m_sessions; }
    const core::jelly::Counts& counts() const { return m_counts; }
    const QList<core::jelly::Item>& views() const { return m_views; }   // the libraries this user sees
    const QList<core::jelly::Library>& libraries() const { return m_libraries; }
    QString countOf(const core::jelly::Library& l) const;          // "1,204 movies"; empty: not known (yet)
    const QList<core::jelly::Task>& tasks() const { return m_tasks; }
    const QList<core::jelly::Event>& activity() const { return m_activity; }
    int activityTotal() const { return m_activityTotal; }
    void setActivityCount(int n);                                  // so many of the latest; asks again
    const QList<core::jelly::User>& users() const { return m_users; }
    const QList<core::jelly::Device>& devices() const { return m_devices; }
    const QList<core::jelly::Plugin>& plugins() const { return m_plugins; }
    const QList<core::jelly::Package>& packages() const { return m_packages; }
    const QList<core::jelly::Repository>& repositories() const { return m_repositories; }
    const QList<core::jelly::Key>& keys() const { return m_keys; }
    const QList<core::jelly::LogFile>& logs() const { return m_logs; }
    const QList<core::jelly::Backup>& backups() const { return m_backups; }
    const QList<core::jelly::Drive>& storage() const { return m_storage; }
    QJsonObject settingsOf(Part p) const { return m_config.value(p); }   // Config, Encoding, Networking, Branding
    static QByteArray pictureKinds();                              // the kinds of picture this program can open: a server is asked for no other
    static QString deviceName();                                   // this computer, as Jellyfin's lists show it
    // On a phone it is called so there ("Android Phone"), and so in a sentence ("This phone").
    static void setThisDevice(const QString& name, const QString& inWords);
    QString deviceId() const { return m_s.jellyfinDevice; }

    // Asking for something else, and changing it
    void get(const QString& path, const Query& query, Then then, int timeoutMs = 20000);
    void send(const QByteArray& verb, const QString& path, const Query& query, const QByteArray& body, Then then, int timeoutMs = 20000, bool aside = false);   // aside: no answer in time says nothing about the server (it waits for others itself)
    // A change: afterwards these parts are asked for again.
    void change(const QByteArray& verb, const QString& path, const Query& query, const QJsonValue& body, const QList<Part>& again, Done done);
    // Deletes a collection; its films stay. The only thing in Jellyfin that this program ever deletes: send() refuses every other call
    // of that kind. The collection is read anew right before (core::jelly::whyNotDelete). then: how it was, and what was in it.
    using Deleted = std::function<void(bool ok, const QString& why, const QJsonObject& item, const QJsonArray& members)>;
    void deleteCollection(const QString& id, Deleted then);
    void askCollection(const QString& id, Deleted then);           // the same without deleting it: may it be?
    // Some values of one of the server's settings: the newest settings are fetched, changed and sent back.
    void changeSettings(Part p, std::function<void(QJsonObject&)> edit, Done done);
    void checkFolder(const QString& path, Done done);              // is it there on the server
    void followLibraries();                                        // after one was added, renamed or removed: until the menu has it too

    void command(const QString& session, const QString& what, Done done = {});   // "Pause", "Unpause", "Stop", "NextTrack"
    void say(const QString& session, const QString& text, Done done = {});
    void playOn(const QString& session, const QString& item, qint64 at, Done done = {});
    void setPlayed(const QString& item, bool on, Done done);
    void setFavorite(const QString& item, bool on, Done done);
    void restart(Done done);
    void shutDown(Done done);
    // Where a player gets the file as it is. The server's own token is in it only when it doesn't go without.
    void streamAddress(const core::jelly::Item& i, std::function<void(const QString& url)> then);
    QString streamLike(const QString& url, const core::jelly::Item& i) const;   // of another one: with the token if url has it
    QString pageAddress(const QString& item = {}) const;           // Jellyfin's own page in the browser

    // Pictures: at once when it was fetched before, otherwise pictureReady() when it's here. px: device pixels.
    QPixmap picture(const core::jelly::Picture& p, QSize px);
    // The picture's file as the server has it, not made smaller: kept before another one takes its place, for Undo.
    void pictureFile(const core::jelly::Picture& p, std::function<void(const Answer&, const QByteArray& type)> then);
    void sendPicture(const QString& item, const QString& kind, const QByteArray& type, const QByteArray& bytes, Done done);   // type: "image/png"

signals:
    void stateChanged();                                           // signed in or out, away, back
    void changed(int part);
    void found();                                                  // foundServers(), isLooking()
    void pictureReady();

private:
    struct Asked {
        core::jelly::Picture picture;
        QSize px;
    };
    QNetworkRequest request(const QString& address, const QString& path, const Query& query, bool withToken, int timeoutMs) const;
    QByteArray header(bool withToken) const;
    void sendNow(const QByteArray& verb, const QString& path, const Query& query, const QByteArray& body, Then then, int timeoutMs, bool aside);
    Answer answerOf(QNetworkReply* r) const;
    static QString words(int status, const QByteArray& body, int error, const QString& text, const QString& address);
    void setState(State s, const QString& problem = {});
    void takeSession(const Server& server, const QJsonObject& result, bool stay);
    void forget();
    void ended(const QString& why);
    void whoAmI();
    void take(Part p, const Answer& a);
    void askServer(const QString& address, bool certain);
    void countLibraries(bool again);
    void setRestarting(bool on);
    void nextPictures();

    Settings& m_s;
    QNetworkAccessManager* m_net;
    std::function<QByteArray(const QString&, const Query&)> m_sample;
    std::function<QImage(const core::jelly::Picture&)> m_samplePictures;
    bool m_awake = false, m_admin = false;
    int m_round = 0;                                               // signed in anew: what was asked before is thrown away
    State m_state = SignedOut;
    QString m_problem, m_address, m_token, m_user, m_userId;
    core::jelly::Info m_info;

    int m_looking = 0;
    QList<Server> m_found;
    QSet<QString> m_asked;                                         // addresses look() tried
    QUdpSocket* m_udp = nullptr;
    QTimer m_quick, m_back;                                        // Quick Connect asked again; is an away server back
    QTimer m_restart;
    QElapsedTimer m_restarted;
    bool m_restarting = false;
    int m_quickRound = 0;
    QTimer m_follow;
    int m_followed = 0;
    QSet<QString> m_others;                                        // in the menu, but not one of the libraries (live TV)

    QSet<int> m_has, m_loading, m_wanted;
    QHash<int, QString> m_problems;
    QList<core::jelly::Session> m_sessions;
    core::jelly::Counts m_counts;
    QHash<QString, core::jelly::Counts> m_libraryCounts;           // of those that share their kind with another one
    QList<core::jelly::Item> m_views;
    QList<core::jelly::Library> m_libraries;
    QList<core::jelly::Task> m_tasks;
    QList<core::jelly::Event> m_activity;
    int m_activityTotal = 0, m_activityCount = 100;
    QList<core::jelly::User> m_users;
    QList<core::jelly::Device> m_devices;
    QList<core::jelly::Plugin> m_plugins;
    QList<core::jelly::Package> m_packages;
    QList<core::jelly::Repository> m_repositories;
    QList<core::jelly::Key> m_keys;
    QList<core::jelly::LogFile> m_logs;
    QList<core::jelly::Backup> m_backups;
    QList<core::jelly::Drive> m_storage;
    QHash<int, QJsonObject> m_config;

    QCache<QString, QPixmap> m_pictures{96 * 1024};                // cost: KB
    QSet<QString> m_missing;                                       // asked for once and not there
    QList<QPair<QString, Asked>> m_queue;                          // the latest first: what is looked at now
    QSet<QString> m_coming;
};
