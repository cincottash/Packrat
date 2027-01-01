// Sends one film or episode with its subtitles from the source folder to where the Transfer page sends them, with its server,
// folder, method and options, but without a question and without a window: for On the Way to Jellyfin.
//
// What is there first: a file of the same size counts as sent, another one is left alone and ends it (nothing is ever
// replaced). A half-sent file never has the real name, and the next try goes on with it. Sent means: seen there with its full
// size. Only then, and only if Take Sent Files Out of the Source Folder is ticked, it leaves the source folder.
#pragma once

#include "TransferPage.h"
#include "core/Way.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>

class QProcess;
class SshConnection;

class WaySender : public QObject {
    Q_OBJECT
public:
    struct Work {
        QString key;                                 // core::way::File::key
        QString ready;                               // the source folder
        QStringList files;                           // in it, with "/": the video first
        QString full;                                // what stands before such a name in its whole one ("TV/"), for SentFiles
    };
    struct End {
        bool ok = false;
        bool stopped = false;
        bool already = false;                        // it was there
        core::way::Trouble trouble = core::way::Trouble::None;
        QString why;                                 // a sentence
        QString to;                                  // "Media Server:/Media_10/Movies/..."
        qint64 bytes = 0;                            // sent just now
    };
    explicit WaySender(QObject* parent = nullptr);
    ~WaySender() override;

    void start(const TransferPage::Goal& goal, const Work& work);
    void stop();                                     // what is there so far stays, and the next try goes on with it
    bool busy() const { return m_busy; }
    QString key() const { return m_work.key; }
    QString server() const { return m_busy && !m_goal.folder ? m_goal.server.name : QString(); }

signals:
    void progress(const QString& key, qint64 done, qint64 total, double speed, qint64 left);
    void ended(const QString& key, const WaySender::End& end);

private:
    // One file, here and there.
    struct One {
        QString rel;
        qint64 here = -1, there = -1, part = 0;      // -1: it isn't there
        qint64 modified = 0;                         // of the one here
        bool folder = false;                         // a folder has this name there
        bool sends = false;
        bool same = false;                           // here and there it is one and the same file
    };
    struct Seen {
        QList<One> files;
        bool root = true;                            // the folder sent to is there
        qint64 free = -1;
        bool lost = false;
    };
    struct Did {
        bool ok = false, lost = false;
        QString why;
    };
    void connectFirst(bool after = false);
    void look(bool after);
    static Seen lookHere(const QString& root, const Work& w);
    void looked(const Seen& s);
    void checked(const Seen& s);
    void sendRsync();
    void sendSftp();
    void sentWith(bool ok, core::way::Trouble t, const QString& why);
    void takeOut(const Seen& s);
    void end(const End& e);
    void trouble(core::way::Trouble t, const QString& why);
    QString name() const;

    TransferPage::Goal m_goal;
    Work m_work;
    QList<One> m_files;
    qint64 m_total = 0;                              // to be sent now
    bool m_busy = false, m_again = false;
    std::shared_ptr<std::atomic_bool> m_stop;
    SshConnection* m_conn;
    QTimer m_idle;                                   // the connection stays for the next file, a little while
    QProcess* m_proc = nullptr;
    QByteArray m_buf;
    QStringList m_errors;
};
