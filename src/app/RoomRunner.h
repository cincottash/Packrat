// The work behind Storage Cleanup: what is on the page's server now, who is watching what right now, and what was
// confirmed carried out (core/MakeRoom.h, core/RoomWork.h). It uses the connection, the server and the last check of the
// Media Inspection page. What it moved to a Trash is remembered in room.json; only that can be deleted from here.
#pragma once

#include "JellyfinClient.h"
#include "core/LibraryCheck.h"
#include "core/MakeRoom.h"
#include "core/RoomWork.h"
#include "core/ServerFacts.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

class LibraryChecker;
class SshConnection;
struct Settings;

class RoomRunner : public QObject {
    Q_OBJECT
public:
    enum class Work { None, Looking, Moving, PuttingBack, Emptying };
    struct Seen {                                                  // what other parts of the program know
        QList<core::room::Use> uses;                               // torrents, files being sent or fetched
        QStringList blind;                                         // who couldn't be asked, as a sentence each
    };
    struct Outcome {
        core::room::Done done;
        QString error;                                             // nothing was begun: why
        QString server;                                            // of a move: where, so that Undo goes nowhere else
        QList<core::check::Finding> before;                        // the check's findings as they were, for Undo,
        QDateTime at;                                              // ... and as they are now: of which check, and how many
        qsizetype after = 0;
        bool listed = false;                                       // what was put back is in the list again
        int files() const { return core::room::filesOf(done.kept) + done.unknownFiles; }
        qint64 size() const { return core::room::sizeOf(done.kept) + done.unknownSize; }
    };
    using Then = std::function<void(const Outcome&)>;

    RoomRunner(Settings& s, SshConnection* conn, LibraryChecker* checker, QObject* parent);
    ~RoomRunner() override;
    void setJellyfin(JellyfinClient* c);
    void setUses(std::function<Seen(const QString& server)> f) { m_uses = std::move(f); }
    void setConverting(std::function<QList<core::room::Use>()> f) { m_converting = std::move(f); }
    LibraryChecker* checker() const { return m_checker; }

    // What the page chose
    void choose(const QString& drive);                             // where it is mounted
    const core::room::Input& input() const { return m_in; }
    const core::room::Found& found() const { return m_found; }
    const QList<core::facts::Drive>& drives() const { return m_drives; }  // those that hold a library or a download folder
    const core::facts::Drive* drive() const;                       // the chosen one
    bool isStale() const { return m_stale; }                       // a check brought files that weren't looked at
    QDateTime lookedAt() const { return m_at; }                    // invalid: not since it was connected
    QStringList blind() const { return m_blind; }
    QString problem() const { return m_problem; }                  // why the last look came to nothing

    // Looks at the server: only reads. Nothing happens while a check or something else is being done.
    void look(std::function<void(bool ok)> then = {});
    void lookIfOlder(int minutes);
    void forgetLook();                                             // not connected any more
    void checked();                                                // the findings are other ones now
    Work work() const { return m_work; }
    bool isBusy() const { return m_work != Work::None; }
    QString doing() const { return m_doing; }
    double share() const { return m_share; }
    void stop();                                                   // after the few that are being moved
    bool isStopping() const { return *m_stop; }
    QString whyNot() const;                                        // nothing can be moved now: why

    core::room::Plan plan(const QList<core::room::Offer>& chosen) const { return core::room::plan(chosen, m_in); }
    void move(const core::room::Plan& confirmed, Then then);       // to the Trash
    void undo(const Outcome& of, Then then);
    void putBack(const QList<core::room::Kept>& l, Then then);
    void empty(const QList<core::room::Kept>& l, Then then);       // for good

    // What this page put into the Trash of the page's server
    QList<core::room::Kept> kept() const;
    QList<core::room::Kept> due() const;                           // those that can go for good
    QDateTime now() const { return m_clock ? m_clock() : QDateTime::currentDateTime(); }
    void setClock(std::function<QDateTime()> f) { m_clock = std::move(f); }   // tests

    struct Sample {
        core::room::Input in;
        QList<core::facts::Drive> drives;
        QList<core::room::Kept> kept;
        QDateTime now;
    };
    void showSample(const Sample& s);                              // pictures: nothing is ever asked
    bool isSample() const { return m_sample; }

signals:
    void changed();                                                // found(), drives(), kept()
    void progress();                                               // work(), doing(), share()

private:
    void begin(Work w, const QString& doing);
    void say(const QString& doing, double share);
    void end();
    void fill();                                                   // m_in from the check and what is known
    void find();
    void askWatching(std::function<void(const QString& problem)> then);   // who watches what right now
    void carryOut(Work w, const QString& doing, std::function<core::room::Done(const core::room::Shell&)> what, std::function<void(const core::room::Done&)> then);
    void remember(const QList<core::room::Kept>& l);
    void forget(const QList<core::room::Kept>& l);
    void load();
    void save();
    static QString file();
    void keepFindings(const QList<core::check::Finding>& before, const QStringList& paths);
    bool listAgain(const QList<core::room::Kept>& back);           // all of them are in the list again

    Settings& m_s;
    SshConnection* m_conn;
    LibraryChecker* m_checker;
    QPointer<JellyfinClient> m_jelly;
    QString whyNotOn(const QString& server) const;                 // the same, for what was confirmed on this server
    std::function<Seen(const QString&)> m_uses;
    std::function<QList<core::room::Use>()> m_converting;
    std::function<QDateTime()> m_clock;

    core::room::Input m_in;
    core::room::Found m_found;
    QList<core::facts::Drive> m_drives;
    QList<core::room::Use> m_watching;
    QString m_watchingProblem;                                     // Jellyfin is signed in and didn't say who is watching
    QStringList m_blind;
    QList<core::check::Finding> m_went;                            // findings as they were before files of theirs went, of the check at
    QDateTime m_wentOf;
    QSet<QString> m_wentPaths;                                     // ... and the files that went and aren't back
    QDateTime m_at;
    QString m_problem;
    QList<core::room::Kept> m_kept;                                // of every server
    QSet<QString> m_asked;                                         // what the last look asked about, whatever came of it
    bool m_loaded = false, m_sample = false, m_stale = false;

    Work m_work = Work::None;
    QString m_doing;
    double m_share = -1;
    int m_round = 0;
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
};
