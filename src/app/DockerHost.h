// Docker on one server, for the Docker page and the phone app's Docker screens: what's there now, how busy it is, and
// changing it. It asks over the connection it is given. What takes its time goes over connections of its own, opened when
// they're first needed, so the lists stay alive meanwhile: changes (downloading an image may take minutes), and how busy
// the containers are (Docker measures that for two seconds).
#pragma once

#include "SshConnection.h"
#include "core/Docker.h"

#include <QTimer>

class DockerHost : public QObject {
    Q_OBJECT
public:
    struct Answer {
        bool ran = false;                // false: the connection failed (error)
        int code = -1;
        QByteArray out, err;
        QString error;
        bool good() const { return ran && code == 0; }
    };
    using Reply = std::function<void(const Answer&)>;
    using Look = std::function<void(const QString& command, Reply reply)>;
    using Done = std::function<void(bool ok, const QString& text)>;   // text: what was wrong, or what it brought

    explicit DockerHost(QObject* parent = nullptr);
    ~DockerHost() override;

    // Connected: the way to ask, and the server and its secret for the second connection. An empty way: not connected.
    // The same server as before (its connection had broken): what was read stays until it has answered again.
    void setServer(Look way, const core::SshProfile& p = {}, const QString& secret = QString(), const core::SshRoute& route = {});
    static Look through(SshConnection* c);                 // asks over this connection
    static Answer execute(core::SshSession& s, const QString& command, const std::function<bool()>& tick = {}, QByteArray* sofar = nullptr);
    bool connected() const { return bool(m_look); }
    const core::SshProfile& profile() const { return m_profile; }
    QString locked() const;                                // the server is read only: why nothing can be changed there; empty: it can
    QString address() const { return m_route.host; }       // the one it's reached at now: for its web pages
    bool throughTailscale() const { return m_route.tailscale; }

    const core::docker::Host& host() const { return m_host; }
    bool looking() const { return m_looking; }
    QString problem() const { return m_problem.isEmpty() ? m_host.problem : m_problem; }
    void look();                                           // everything but the two below
    void lookAtLoad();
    void measure();                                        // sizes: of a big server it takes a while
    void checkForUpdates();
    const QHash<QString, core::docker::Load>& load() const { return m_load; }
    const core::docker::Sizes& sizes() const { return m_sizes; }
    bool measuring() const { return m_measuring; }
    bool checking() const { return m_checking; }
    bool checkedForUpdates() const { return m_checkedOnce; }
    QString updatesText() const;                           // what the last check came to
    int newer() const;                                     // containers with a newer image, as far as it's known
    double cpu() const;                                    // of all containers together
    qint64 memory() const;

    // Stacks seen before, so that one taken down stays in the list (kept in the settings by the page).
    void setKnown(const QStringList& lines) { m_known = lines; }
    const QStringList& known() const { return m_known; }

    // What is being done to a container (id), a stack ("stack:<name>") or an image ("image:<name>") now, or nothing.
    QString doing(const QString& key) const;
    // The same where its name is said already (its row, its card): "Updating…". And how far it is, if that's known.
    QString doingHere(const QString& key) const;
    QString progress(const QString& key) const { return m_far.value(key); }
    const QHash<QString, QString>& allDoing() const { return m_doing; }
    QString doingNow() const;                              // what's running, for a line at the bottom
    bool busy() const { return !m_doing.isEmpty(); }
    struct Line {
        QString key, doing, state;                         // "Updating jellyfin", "3 of 7 parts downloaded"
        bool over = false;                                 // it has ended, and the lists are read once more before it is told
    };
    QList<Line> line() const;                              // all that is asked for: the first one runs, the others wait for it
    // Runs a command over the second connection; then the lists are read again. doing: "Stopping web".
    void change(const QString& key, const QString& doing, const QString& command, Done done);
    // Asks something and changes nothing. There is always an answer, also when the connection is gone.
    void ask(const QString& command, Reply reply);
    // Reads the lists once more, and then says so (also when the server didn't answer).
    void lookAgain(std::function<void()> then) { whenSeen(std::move(then)); }
    void stopChange();                                     // ends the running command, unless it would leave something half done
    void rest();                                           // the extra connections nothing runs on end; they open again when needed

    void container(const core::docker::Container& c, core::docker::Do what, Done done);
    void updateContainer(const core::docker::Container& c, Done done);
    void removeContainer(const core::docker::Container& c, Done done);
    void rename(const core::docker::Container& c, const QString& name, Done done);
    void setRestart(const core::docker::Container& c, const QString& policy, Done done);
    void stack(const core::docker::Stack& s, core::docker::StackDo what, Done done);
    void pull(const QString& image, Done done);
    void removeImage(const core::docker::Image& i, Done done);
    void removeVolume(const core::docker::Volume& v, Done done);
    void removeNetwork(const core::docker::Network& n, Done done);
    void createVolume(const QString& name, Done done);
    void createNetwork(const QString& name, Done done);
    // Removes exactly these, one after the other; what's in use by then stays. text: what was removed and what wasn't.
    struct Clean {
        QStringList containers, images, networks;          // ids
        bool cache = false;
        qsizetype count() const { return containers.size() + images.size() + networks.size() + (cache ? 1 : 0); }
    };
    void clean(const Clean& what, Done done);

    void showSample(const core::docker::Host& h, const QHash<QString, core::docker::Load>& load, const core::docker::Sizes& sizes);
    bool sample() const { return m_sample; }

signals:
    void changed();                                        // the lists, or what's wrong
    void loadChanged();
    void sizesChanged();
    void updatesChecked();
    void working();                                        // something started, went on or ended
    void ending(const QString& key, bool ok, bool stopped, const QString& why);   // one of line(), before working()
    void knownChanged();
    void stopping(const QStringList& containers);          // the user stops these now, by name: no reason for an alert

private:
    void took(const core::docker::Host& h);
    struct Extra {                                         // a connection of its own
        SshConnection line;
        bool tried = false;
    };
    void perform(Extra& over, const QString& command, std::function<void(const QByteArray&)> progress, Reply reply);
    void remember();
    // A change that is under way. It runs by itself on the server (core/ServerJob.h), so it outlives a broken connection:
    // it's looked at again when there is one.
    struct Job {
        QString id, key, doing;
        QString server;                                    // where it runs
        Done done;
        QByteArray out;                                    // so far
        bool late = false;                                 // asked to stop, but it can't be any more
        bool waits = false;                                // for the connection to come back
        int breaks = 0, turn = 0;                          // turn: an answer from before a new start is left alone
    };
    using JobPtr = std::shared_ptr<Job>;
    QString serverKey() const { return m_profile.name + QLatin1Char('\n') + m_profile.host + QLatin1Char('\n') + m_profile.tailscaleHost; }
    void run(const JobPtr& j, const QString& command);
    void ended(const JobPtr& j, const Answer& a);
    // Once the lists have been read again from now on, so that what was done is told in the moment it's seen.
    using Ending = std::function<void()>;
    void whenSeen(Ending end);
    void tell(const JobPtr& j);                            // what it's doing, for everyone

    Look m_look;
    core::SshProfile m_profile;
    core::SshRoute m_route;
    QString m_secret;
    Extra m_changes, m_watch;
    core::docker::Host m_host;
    core::docker::Updates m_updates;
    core::docker::Sizes m_sizes;
    QHash<QString, core::docker::Load> m_load;
    QHash<QString, QString> m_doing, m_far;
    QList<JobPtr> m_jobs;                                  // in the order they were asked for: one runs after the other
    QList<JobPtr> m_over;                                  // ended, but not told yet
    QList<Ending> m_ending, m_nextEnding;                  // with the look that's under way; with the one after it
    QStringList m_known;
    QString m_problem;
    bool m_looking = false, m_again = false, m_loading = false, m_measuring = false, m_checking = false, m_checkedOnce = false, m_sample = false;
    int m_round = 0;                                       // counts servers: an answer of an earlier one is left alone
};
