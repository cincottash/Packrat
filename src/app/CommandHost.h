// What the saved commands need from the servers, over a connection of their own to each, so that nothing waits in the window
// and nothing is typed into a session: the names for the values in braces, the server's schedule (core/CronTable.h) with the
// last runs, and the one thing that is written there, the user's own crontab. Reading goes through SshSession::look(), writing
// through exec(), which a server that is Read Only refuses.
#pragma once

#include "Settings.h"
#include "SshConnection.h"
#include "core/CronTable.h"

#include <QHash>
#include <QObject>
#include <QPointer>

#include <functional>
#include <map>
#include <memory>



class CommandHost : public QObject {
    Q_OBJECT
public:
    CommandHost(Settings& s, QWidget* page);
    ~CommandHost() override;

    // What a server has to choose from, for a value in braces.
    struct Known {
        struct One {
            QString value, text;                             // "/dev/sda", "/dev/sda, 4 TB, WDC WD40EFRX"
            bool operator==(const One&) const = default;
        };
        QHash<core::commands::Kind, QList<One>> all;
        QString problem;                                     // why there is nothing; empty: it was asked
    };
    void know(const QString& server, std::function<void(const Known&)> done);

    // How a server's schedule was when it was last looked at.
    struct State {
        core::cron::Look look;
        QHash<QString, QList<core::cron::Run>> runs;         // by the command's id, the newest first
        bool looked = false;
        QString problem;                                     // why it couldn't be
    };
    const State* state(const QString& server) const;
    bool looking(const QString& server) const;
    // ask: with the questions a connection may have (its password); else only with what is known.
    void look(const QString& server, bool ask, std::function<void()> done = {});
    void lookAll();                                          // at every server a command is on the schedule of, quietly
    void check(const QString& server, const QString& line, std::function<void(const core::cron::Check&, const QString& problem)> done);
    // The table in one step, and what the command is. problem: why it wasn't written; empty: it was.
    void write(const QString& server, const core::cron::Write& w, std::function<void(const QString& problem)> done);

    // The command's lines out of it. forget: its file and its results there go too.
    void takeOut(const QString& server, const QString& id, bool forget, std::function<void(const QString& problem)> done);

    // Anything else over the same connection (the Task Scheduler page). writes: a server that is Read Only refuses it.
    void send(const QString& server, bool ask, const QString& command, bool writes, std::function<void(bool ran, int code, const QByteArray& out, const QByteArray& err, const QString& error)> done);

    // How a command's schedule is there, against what is kept here.
    enum class There { Unknown, Fine, Gone, Changed, StillThere };
    There there(const core::commands::Command& c) const;
    const core::SshProfile* profile(const QString& server) const;
    void forget(const QString& server);                      // it was changed or removed: the connection goes

    // Tests and the screenshots: answers in place of a server.
    void setSample(const QString& server, const State& s, const Known& k);
    bool sample() const { return !m_samples.isEmpty(); }
    std::function<void(const core::SshProfile&, SshConnection*, std::function<void(bool, QString)>)> connectForTests;

signals:
    void changed(const QString& server);                     // state() is another one

private:
    struct Line {
        std::unique_ptr<SshConnection> conn;
        QList<std::function<void(SshConnection*, const QString&)>> waiting;   // for it to be connected
        bool opening = false, asking = false, looking = false;
        State state;
    };
    struct Answer {
        bool ran = false;
        QByteArray out, err;
        int code = 0;
        QString error;
    };
    void with(const QString& server, bool ask, std::function<void(SshConnection*, const QString& problem)> then);
    void run(const QString& server, bool ask, const QString& command, bool writes, std::function<void(const Answer&)> done);

    Settings& m_s;
    QPointer<QWidget> m_page;
    std::map<QString, Line> m_lines;
    QHash<QString, Known> m_samples;
};
