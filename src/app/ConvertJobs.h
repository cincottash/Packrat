// The films that are converted on a server: started, followed and taken back from here. The work itself runs on the server
// (core/Convert.h) and goes on without Packrat; this object finds it again at the next connection, on a line of its own beside
// the page's. When that line breaks it is opened again quietly, as long as something is being converted there.
//
// One entry is a core::convert::State: its job.title, step (stepText(), failText()), share() and left(). pause() and stop() take
// its job.id. That is all a list of jobs needs.
#pragma once

#include "JellyfinClient.h"
#include "core/Convert.h"

#include <QByteArray>
#include <QDateTime>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>

class SshConnection;

class ConvertJobs : public QObject {
    Q_OBJECT
public:
    using State = core::convert::State;
    using Step = core::convert::Step;
    using Done = std::function<void(const QString& problem)>;                  // empty: it worked

    ConvertJobs(SshConnection* page, QObject* parent);                         // page: connected to the server whose films they are
    ~ConvertJobs() override;
    void setJellyfin(JellyfinClient* c) { m_jelly = c; }
    void open(const QString& server);                                          // the page is connected: what goes on there
    void close();                                                              // it isn't any more, or looks at another server
    QString server() const { return m_server; }

    const QList<State>& jobs() const { return m_jobs; }                        // in the order in which they are done
    const State* job(const QString& id) const;
    const State* current() const;                                              // the one that is being worked on; else one that waits
    QList<State> waiting() const;
    int active() const;                                                        // how many haven't ended
    bool isLost() const { return m_lost; }                                     // no word from the server at the moment; it goes on there
    QString whyHeld(const QStringList& paths) const;                           // "“Detour (1945)” is being converted."
    bool isTaken(const QString& path) const;                                   // it is converted, or waits for it

    // What a window needs before anything starts. All of it only reads.
    void askHost(std::function<void(const core::convert::Host& h, const QString& problem)> then);   // asked once for each connection
    void probe(const core::convert::Host& h, const QString& path, std::function<void(const core::convert::Probe& p, const QString& problem)> then);
    void tryOut(const core::convert::Host& h, const core::convert::Plan& p, core::convert::Load load, std::function<void(double speed)> then);
    QString nextId();

    struct Order {
        core::convert::Plan plan;
        core::convert::Job job;
    };
    void add(const core::convert::Host& h, const QList<Order>& l, core::convert::Load load, std::function<void(int added, const QString& problem)> then);
    void pause(const QString& id, bool on, Done then = {});
    void stop(const QString& id, Done then = {});
    void exchange(const QString& id, Done then = {});                          // nobody is watching: says the user, where nobody else can tell
    void forget(const QStringList& ids);                                       // those that have ended
    // The new files go to the Trash and the old ones come back. back: those for which that worked.
    void undo(const QList<State>& l, std::function<void(const QList<State>& back, const QString& problem)> then);
    void show(const QString& server, const QList<State>& l);                   // pictures and tests

signals:
    void changed();                                                            // jobs(), isLost()
    // These have ended and weren't told yet. away: it happened while Packrat wasn't there.
    void ended(const QList<core::convert::State>& l, bool away);

private:
    struct Ran {
        bool ok = false, lost = false;
        int code = -1;
        QByteArray out, err;
        QString error;
    };
    void ask(const QString& command, bool changes, std::function<void(const Ran&)> then);
    void withLine(std::function<void(const QString& problem)> then);
    void dropLine();
    void look();
    void take(const core::convert::Status& s);
    void seeWhoWatches(const State& s);
    void tell(const QString& id, const QString& command, const QString& no, Done then);

    SshConnection* m_page;
    SshConnection* m_line = nullptr;
    QPointer<JellyfinClient> m_jelly;
    QString m_server;
    bool m_opening = false, m_lost = false, m_looking = false, m_first = true, m_sample = false, m_goesOn = false;
    int m_round = 0;                                                           // another server: what the last one still says is thrown away
    int m_tries = 0;
    QList<std::function<void(const QString&)>> m_waiting;                      // for the line
    QTimer m_timer, m_idle;
    QList<State> m_jobs;
    QSet<QString> m_told;
    core::convert::Host m_host;
    QDateTime m_idAt;
    int m_idNumber = 0;
    QElapsedTimer m_asked;                                                     // Jellyfin, who watches what
    QString m_askedFor;
};
