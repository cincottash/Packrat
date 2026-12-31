// The work behind the Library Check page: it reads the list of files over SSH and what Jellyfin has of them, keeps what was
// found (and what is ignored) in the app's data folder, and carries out what was confirmed: files to the Trash, new names,
// another look-up in Jellyfin. A check only reads. One piece of work at a time; each can be stopped.
#pragma once

#include "JellyfinClient.h"
#include "Settings.h"
#include "core/LibraryCheck.h"

#include <QHash>
#include <QObject>
#include <QPointer>

#include <atomic>
#include <functional>
#include <memory>

class SshConnection;

class LibraryChecker : public QObject {
    Q_OBJECT
public:
    enum Work { Idle, Checking, Trashing, Restoring, Renaming, RenamingBack, Searching, LookingUp };
    struct Scope {
        QString library;                       // only this one, by its name; empty: all of them
        QStringList languages;                 // of the subtitles: "English"
        bool onlyForeign = false;
    };
    struct Outcome {
        int done = 0;
        QList<QPair<QString, QString>> stayed;   // what didn't work: its name, why
        bool stopped = false;
        QString error;                         // the connection was lost ...
        // for Undo
        QList<core::remote::TrashItem> trashed;
        QList<core::check::Move> moved;
        QStringList made;
        QList<core::check::Finding> before;    // the findings as they were
    };
    using Then = std::function<void(const Outcome&)>;
    struct Lookup {                            // what Jellyfin found for one of its items
        core::check::Finding of;
        bool again = false;                    // it knows the title: it only fetches what is missing
        core::jelly::Match match;              // else: what it is, if the name and the year say so
        QString problem;
    };

    LibraryChecker(Settings& s, SshConnection* conn, QObject* parent);
    ~LibraryChecker() override;
    void setJellyfin(JellyfinClient* c);
    JellyfinClient* jellyfin() const { return m_jelly; }
    void setServer(const core::SshProfile* p);   // whose results are shown; null: none
    QString server() const { return m_server.name; }
    // Why these mustn't be moved now (another page works on them), as a sentence; empty: they may.
    void setHeld(std::function<QString(const QString& server, const QStringList& paths)> f) { m_held = std::move(f); }
    static QString lost(const QString& server);  // "The connection to Media Server was lost."

    // What was found
    const core::check::Report& report() const { return m_report; }
    bool isChecked() const { return m_report.at.isValid(); }
    QList<core::check::Finding> found(core::check::Kind k) const;      // without what is ignored
    int count(core::check::Kind k) const;                              // missing episodes one by one
    int attention() const;                                             // all of them together
    const QList<core::check::Ignored>& ignored() const { return m_ignored; }
    void ignore(const QList<core::check::Finding>& l);
    void ignoreAgain(const QList<core::check::Ignored>& l);            // Undo
    void stopIgnoring(const QStringList& ids);
    void setMatch(const QString& id, const core::MediaMatch& m, const core::Release& r);   // chosen by hand
    QList<core::check::Folder> folders() const;                        // that can be looked through, as far as is known
    void show(const core::check::Report& r, const QList<core::check::Ignored>& ignored);   // pictures and tests

    // The check
    void check(const Scope& scope);
    void stop();
    Work work() const { return m_work; }
    bool isBusy() const { return m_work != Idle; }
    QString doing() const { return m_doing; }                          // "Reading the files of Media Server…"
    double share() const { return m_share; }                           // 0 to 1; -1: not known

    // What was confirmed
    void toTrash(const QList<core::check::Finding>& l, Then then);
    void versionsToTrash(const core::check::Finding& film, int keep, Then then);
    void restore(const Outcome& o, Then then);
    void withFiles(const QStringList& roots, std::function<void(bool ok, const QString& error, const QList<core::check::File>& files)> then);   // a fresh list of them
    void rename(const core::check::Plan& p, bool scan, Then then);
    void renameBack(const Outcome& o, Then then);
    void findMatches(const QList<core::check::Finding>& l, std::function<void(const QList<Lookup>&, const QString& error)> then);   // asks only
    void lookUp(const QList<Lookup>& l, Then then);

signals:
    void changed();                                                    // the findings
    void progress();                                                   // work(), doing(), share()
    void checked(bool ok, const QString& text);                        // a check has ended; text: why it didn't work

private:
    QString whyNot(const QStringList& paths) const;
    std::function<QString(const QString&, const QStringList&)> m_held;
    struct Found {                                                     // what the server said
        core::check::Listing listing;
        QList<core::check::Folder> folders;
        QString mounts, error;
        bool ok = false;
        QStringList notes;
    };
    struct Kept {
        core::check::Report report;
        QList<core::check::Ignored> ignored;
    };
    void begin(Work w, const QString& doing);
    void say(const QString& doing, double share = -1);
    void end();
    void askLibraries();
    void askItems(int start, bool missing);
    void readFiles();
    void partDone();
    void compare();
    void failCheck(const QString& why);
    void searchNext();
    void lookUpNext();
    void take(const QList<core::check::Finding>& l) { m_report.findings = l; }
    void gone(const QStringList& paths);                               // these aren't there any more
    void renamed(const QList<core::check::Move>& moves);
    void keep();
    void load();
    static QString file();

    Settings& m_s;
    SshConnection* m_conn;
    QPointer<JellyfinClient> m_jelly;
    core::SshProfile m_server;
    core::check::Report m_report;
    QList<core::check::Ignored> m_ignored;
    QHash<QString, Kept> m_all;                                        // of every server
    bool m_loaded = false, m_sample = false;

    Work m_work = Idle;
    QString m_doing;
    double m_share = -1;
    int m_round = 0;                                                   // what a check before this one still brings is thrown away
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
    Scope m_scope;
    // of the check that runs
    core::check::Input m_in;
    core::check::Report m_new;
    QList<core::jelly::Library> m_libraries;
    QString m_parent;                                                  // the chosen library's id
    QString m_mounts;
    bool m_filesDone = false, m_mediaDone = false;
    int m_total = 0;
    // of a look-up
    QList<Lookup> m_lookups;
    int m_at = 0;
    Outcome m_outcome;
    Then m_then;
    std::function<void(const QList<Lookup>&, const QString&)> m_matches;
};
