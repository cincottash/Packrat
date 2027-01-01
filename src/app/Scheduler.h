// The jobs of a server for the Task Scheduler page: what its crontab holds (core/CronJobs.h), how the last runs went, and every
// change of them. The server's own cron runs all of it: here it is only looked at and written, over the connection that the
// saved commands have too (CommandHost). What a job is stands on the server; here is kept only when to tell about it, and which
// of its runs was seen (Settings::schedulerJobs). No window here: what has to be asked first is asked by the page.
#pragma once

#include "CommandHost.h"
#include "Settings.h"
#include "core/Commands.h"
#include "core/CronJobs.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QTimer>

#include <functional>
#include <optional>

class Scheduler : public QObject {
    Q_OBJECT
public:
    Scheduler(Settings& s, CommandHost& host, QObject* parent);

    struct Row {
        core::cron::Job job;
        QList<core::cron::Run> runs;      // the newest first
        bool saved = false;               // a saved command of the Console: its own window changes it
        bool here = false;                // the Server Config Backup: Packrat makes it, on this PC
        QDateTime next;                   // on the server's clock; invalid: it doesn't come
        QString tell;                     // "fail", "always", "never"; empty: nobody tells
        bool failed = false;              // its last run
        bool unseen = false;              // ... and nobody has looked at it yet
    };
    enum class Stage { NoServer, Connecting, Away, NoCron, Refused, Ready };   // what there is to show

    const core::SshProfile* server() const;       // the chosen one
    QString name() const;
    void chooseServer(const QString& name);
    void serversChanged();
    void serverRenamed(const QString& from, const QString& to);

    Stage stage() const;
    QString problem() const;                      // why it is Away or Refused
    bool known() const;                           // it was connected to before: the page looks by itself
    bool looking() const;
    bool cronRuns() const;                        // false: nothing there starts the jobs now
    QTimeZone zone() const;
    QDateTime now() const;                        // on the server's clock
    QByteArray table() const;
    const QList<Row>& rows() const { return m_rows; }
    const Row* row(const QString& key) const;
    bool hasName(const QString& name, const QString& but) const;      // another job than this one is named so
    int failedOnes() const;                       // for the sidebar: of every server that was looked at
    QList<const Row*> failedRows() const;         // of the chosen one, not looked at yet

    void look(bool ask, std::function<void()> done = {});
    void lookQuietly();                           // at every server that is known, for what is to be told
    void setSeenNow(bool visible) { m_visible = visible; }
    void seen(const QString& key);                // somebody looked at how it went
    void setTell(const QString& key, const QString& tell);

    // Why it can't be done now, as a sentence; empty: it can.
    QString whyNoChange() const;                  // of anything on this server
    QString whyNoEdit(const Row& r) const;
    QString whyNoSwitch(const Row& r) const;
    QString whyNoRun(const Row& r) const;
    QString whyNoDelete(const Row& r) const;

    // A line that isn't Packrat's: is the question before its first change still to be asked?
    bool asksFirst(const Row& r) const;
    void asked(const Row& r);

    struct Draft {                                // a job as the window has it
        QString id, name, command, when, tell = QStringLiteral("fail");
        bool after = false;
        QDate once;
    };
    using Done = std::function<void(const QString& problem)>;     // empty: it worked
    // The table as it would be; null: that line isn't there any more.
    static QByteArray added(const QByteArray& table, const Draft& d);
    static QByteArray edited(const QByteArray& table, const core::cron::Job& j, const Draft& d);
    void add(const Draft& d, Done done);
    void edit(const QString& key, const Draft& d, Done done);
    void setOn(const QString& key, bool on, Done done);
    void remove(const QString& key, Done done);
    void start(const QString& key, Done done);    // now
    void stop(const QString& key, Done done);

    // The last change of this server, taken back.
    QString undoText() const;                     // "Delete “Tidy Up Docker”"; empty: there is none
    void undo(Done done);

    CommandHost& host() { return m_host; }
    Settings& settings() { return m_s; }
    void save();

    struct Sample {
        QString server;
        QByteArray table;
        QHash<QString, QString> files;
        QHash<QString, QList<core::cron::Run>> runs;
        QList<core::cron::Job> system;
        QHash<QString, QString> tell;
        QDateTime now;
        QString zone;
        Stage stage = Stage::Ready;
        QString problem;
        QDateTime backup, backedUp;               // the next one and the last one
        bool empty = false;
    };
    void showSample(const Sample& s);
    bool sample() const { return m_sample.has_value(); }

signals:
    void changed();                               // everything that is shown
    void told(const QString& text, const QString& tone, const QString& key);

private:
    struct Around {                               // what is known of a server beside CommandHost's state
        QHash<QString, QList<core::cron::Run>> runs;
        core::cron::Files files;
        QList<core::cron::Job> system;
        bool looked = false, looking = false;
        QList<Row> rows;
    };
    struct Back {
        QString server, what;
        core::cron::Write write;
        QString command;                          // a saved command, and its plan as it was
        std::optional<core::commands::Plan> plan;
    };
    QString keyOf(const QString& server, const QString& id) const { return server + QLatin1Char('\t') + id; }
    Settings::Watched watched(const QString& server, const QString& id) const { return m_s.schedulerJobs.value(keyOf(server, id)); }
    void lookAt(const QString& server, bool ask, std::function<void()> done);
    void more(const QString& server, bool ask, std::function<void()> done);
    QList<Row> rowsOf(const QString& server) const;
    void build(const QString& server);
    void tellRuns(const QString& server);
    void pollSoon();
    // As the table is right now, then the change of it: after gets the job as it is there, and gives the whole table.
    void change(const QString& key, const QString& what, std::function<QByteArray(const QByteArray& before, const core::cron::Job& j)> after, std::function<void(core::cron::Write*)> file, Done done);
    void write(const QString& server, const core::cron::Write& w, const Back& back, Done done);

    Settings& m_s;
    CommandHost& m_host;
    QHash<QString, Around> m_around;
    QList<Row> m_rows;
    QHash<QString, Back> m_back;                  // by server
    bool m_visible = false;
    QTimer m_lookTimer, m_poll;
    int m_rounds = 0;
    std::optional<Sample> m_sample;
};
