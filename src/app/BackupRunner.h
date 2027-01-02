// What the Server Config Backup page does, without its looks: the connection to the server, what is there, a backup by hand or when its
// time has come, the list of those on this PC, how the server is now, and a restore. All of it works on other threads; the
// commands here are for the window's. The page (BackupPage) shows it and asks.
//
// A backup only reads the server. The one exception is Jellyfin's own backup, which Jellyfin makes there: only if it is ticked.
// What writes to the server is core::backup::restore(), and that only with a plan the user has seen.
#pragma once

#include "Settings.h"
#include "core/SetupBackup.h"
#include "core/SetupServer.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

class JellyfinClient;
class QNetworkAccessManager;
class SshConnection;

class BackupRunner : public QObject {
    Q_OBJECT
public:
    explicit BackupRunner(Settings& s, QWidget* page);
    ~BackupRunner() override;
    void setJellyfin(JellyfinClient* c);

    // ---- The server
    const core::SshProfile* server() const;
    void chooseServer(const QString& name);
    void serversChanged();
    void connectNow(bool quiet);                                  // quiet: asks nothing
    void disconnectNow();
    bool isOpen() const { return m_open; }
    bool isConnecting() const { return m_connecting; }
    bool isFirstTime() const { return m_firstTime; }
    bool asksSecret() const { return m_asksSecret; }
    QString problem() const { return m_error; }                   // why it couldn't be connected
    SshConnection* connection() const { return m_conn; }
    void lookAgain();                                             // what is there, and how it is now
    void lookIfOlder(int seconds);                                // ... if the last look was longer ago
    void seen();                                                  // the page is shown: things may have been done on others

    // ---- What goes in
    bool isOn(const QString& part) const { return m_s.backupParts.contains(part); }
    void setOn(const QString& part, bool on);
    QStringList extra() const;                                    // of this server
    void setExtra(const QStringList& paths);
    // One part, for its line.
    struct Part {
        QString under;                                            // "6 files, the passwords in them are left out"
        QString whyOff;                                           // it can't be ticked, and why
        QString tip;
        bool look = false;                                        // some of its files can't be read
    };
    Part part(const QString& key) const;
    const std::optional<core::backup::Survey>& there() const { return m_there; }
    QString amount() const;                                       // "41 files, 38 MB"

    QString password() const { return m_password; }
    void setPassword(const QString& password, bool keep);         // empty: none any more

    // ---- When
    QString folder() const { return m_s.backupFolder; }
    void setFolder(const QString& folder);
    core::backup::When when() const { return core::backup::whenOf(m_s.backupWhen, m_s.backupRepeat); }
    void setWhen(const core::backup::When& w);
    void changed();                                               // Keep, Tell: saved
    void checkTime();                                             // is one due? (the timer's; also for the tests)
    void setClock(std::function<QDateTime()> f) { m_clock = std::move(f); }
    QDateTime now() const { return m_clock ? m_clock() : QDateTime::currentDateTime(); }

    // ---- The backups
    enum class Work { None, BackingUp, Restoring };
    Work work() const { return m_work; }
    QString doing() const { return m_doing; }                     // "12 of 41 files"
    QString whyNoBackup() const;                                  // a sentence; empty: it can be made now
    QString whyNoFolder() const;                                  // the folder that was chosen isn't there (a scheduled backup tells of it as a failure)
    void backUp(const QString& how = QStringLiteral("hand"));
    void stop();
    bool stopping() const { return m_stopping; }
    const QList<core::backup::Backup>& backups() const { return m_backups; }
    const core::backup::Backup* backup(const QString& id) const;
    bool listed() const { return m_listed; }
    void listAgain();
    QString lastProblem() const { return m_problem; }             // of the last backup; empty: it worked
    void checkFiles(const QString& id, std::function<void(const core::backup::Check&)> then);
    QString whyOlderStay() const { return m_olderStay; }          // older ones that couldn't go to the Recycle Bin
    void removeOnes(const QStringList& ids, std::function<void(int gone, const QStringList& stayed)> then);

    // ---- How the server is now
    bool isReading() const { return m_reading; }
    const std::optional<core::backup::Snapshot>& snapshot() const { return m_now; }   // without the passwords
    QString whyNoSnapshot() const { return m_readProblem; }

    // ---- Restoring
    // Reads the server once more, with the passwords in its files, for a plan.
    struct Plan {
        core::backup::Backup from;
        core::backup::Snapshot now;
        QList<core::backup::Row> rows;
        QHash<QString, QByteArray> texts;                         // the backup's files that can go back, by path
        QByteArray locked;                                        // its locked part, if it has one
    };
    void plan(const QString& id, std::function<void(std::shared_ptr<Plan>, const QString& why)> then);
    struct Choice {
        QStringList paths;
        QHash<QString, QHash<int, QString>> typed;                // by path, then by the place in File::left
        QHash<QString, QByteArray> whole;                         // from the locked part
        bool start = false;
    };
    void restore(const std::shared_ptr<Plan>& plan, const Choice& c, std::function<void(const core::backup::Restored&)> then);

    // Tests and pictures: no server, nothing of this PC. What is there is set by BackupSample.
    struct Sample {
        QList<core::backup::Backup> backups;
        core::backup::Snapshot now;
        core::backup::Survey there;
        QHash<QString, QByteArray> texts;                         // of the newest backup, by path
        QHash<QString, Part> parts;
        QString amount;
        QDateTime time;
    };
    void showSample(const Sample& s);
    bool sample() const { return bool(m_sample); }
    // What differs in one file, worked out on another thread. b: of backups().
    struct Shown {
        core::backup::Lines lines;
        QString say;                                              // instead of lines: why there are none
        bool onlyThen = false, onlyNow = false;                   // it is only in one of them: all of its lines are shown
    };
    void compareFile(const core::backup::Backup& b, const core::backup::Pair& p, std::function<void(const Shown&)> then);
    QList<QPair<core::backup::File, QByteArray>> ownFiles() const;   // Packrat's settings and lists

signals:
    void stateChanged();                                          // connecting, working, what is there
    void listChanged();
    void nowChanged();                                            // how the server is
    void told(const QString& text, const QString& tone, const QString& details);   // what came of it, for the bubble
    void serverEdited();

private:
    using Files = QList<QPair<core::backup::File, QByteArray>>;
    void connected(bool ok, const QString& error, const core::SshProfile& p);
    void withConnection(bool quiet, std::function<void(bool ok, const QString& why)> then);
    core::backup::Wanted wanted(const QStringList& parts) const;
    QStringList partsNow() const;                                 // the ticked ones that are possible
    void askNpm(std::function<void(const Files&, const QString& why)> then);
    QByteArray npmSignIn() const;                                 // a sum of it; empty: none
    QString whyNoNpm() const;
    void askJellyfin(std::function<void(const QString& path, const QString& why)> then);
    QString whyNoJellyfin() const;
    void run(const QString& how);
    void ended(const QString& how, const core::backup::Made& m);
    void failed(const QString& how, const QString& why, bool noServer);
    void tidy(const QString& server);                             // older ones to the Recycle Bin
    void report(const QString& detail, double share);
    void setWork(Work w);
    std::function<void(const QString&, double)> teller();         // reports from the connection's thread
    QStringList stacks() const;
    void save();

    Settings& m_s;
    QWidget* m_page;
    SshConnection* m_conn;
    QPointer<JellyfinClient> m_jelly;
    QNetworkAccessManager* m_net;
    QTimer m_time, m_saveSoon;
    std::function<QDateTime()> m_clock;
    std::optional<Sample> m_sample;

    bool m_open = false, m_connecting = false, m_quiet = false, m_firstTime = false, m_asksSecret = false, m_signedIn = false;
    QString m_error;
    std::function<void(bool, const QString&)> m_then;

    std::optional<core::backup::Survey> m_there;
    std::optional<core::backup::Snapshot> m_now;
    bool m_reading = false, m_again = false;
    QString m_readProblem;
    QString m_password;

    Work m_work = Work::None;
    QString m_doing, m_job, m_problem, m_how, m_jobServer;
    double m_share = -1;
    bool m_stopping = false;
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
    QDateTime m_tryAgain;
    QString m_olderStay;
    Files m_npm;                                                  // what Nginx Proxy Manager said the last time
    QString m_npmWhy;
    QByteArray m_npmAsked;                                        // the sign-in it was asked with
    QList<core::backup::Backup> m_backups;
    bool m_listed = false;
    int m_listing = 0;
};
