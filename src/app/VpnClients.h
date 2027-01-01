// The VPNs that have a page of their own, through the command-line tools that come with their apps: ExpressVPN's
// expressvpnctl and Windscribe's windscribe-cli. Each keeps what its tool said last and asks again: every few seconds
// while its page is shown, and until a connection stands or is gone after one was asked for.
#pragma once

#include "QuietStart.h"
#include "core/Vpn.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <functional>

class QProcess;

class VpnClient : public QObject {
    Q_OBJECT
public:
    struct State {
        bool installed = false;              // its tool is there
        bool known = false;                  // it has answered
        bool running = true;                 // its app runs (without it the tool can't connect)
        bool starting = false;               // ... it was started from here and hasn't answered yet
        bool signedIn = true, expired = false, signingIn = false;
        core::vpn::Phase phase = core::vpn::Phase::Off;
        QString chosen;                      // the location Connect goes to
        QString smart;                       // which one the best location is now
        QString here;                        // where it is connected (a location's id), and as it is shown; also while it ends
        QString hereName;
        bool best = false;                   // ... through the best location
        QString protocol;                    // in use, else the one that's set
        QString address;                     // the internet sees this one
        bool addressIsVpn = false;
        int lock = -1;                       // no internet without the VPN: -1 not known, 0 off, 1 on, 2 always on
        double dataLeft = -1, dataMost = -1; // bytes; below 0: not known
        bool unlimited = false;
        QHash<QString, QString> values;      // its settings, as the tool names them
        QStringList apps;                    // the programs that go around the VPN
        QString note, error;                 // "checking the connection"; what went wrong last
        bool silent = false;                 // its tool doesn't answer any more: whether it is still connected isn't known
        QString version, update;
    };

    explicit VpnClient(QObject* parent = nullptr);
    virtual QString key() const = 0;                       // "express": in the settings
    virtual QString name() const = 0;                      // "ExpressVPN"
    virtual QString lockName() const = 0;                  // "Network Lock"
    virtual QString bestName() const = 0;                  // "Smart Location"
    virtual QString bestId() const = 0;                    // "smart"
    virtual QString site() const = 0;                      // where its app comes from
    virtual QString account() const = 0;                   // the page about the user's account
    virtual QString tool() const = 0;                      // its path; empty: not installed
    virtual QString app() const = 0;                       // its app's path; empty: not known

    const State& state() const { return m_state; }
    const QList<core::vpn::Place>& places() const { return m_places; }
    core::vpn::Place place(const QString& id) const;       // also the best location: where it is now
    QString placeName(const QString& id) const;            // "Smart Location", "USA - New York"
    QString goingTo() const { return m_want == Want::On && !m_going.isEmpty() ? m_going : m_state.chosen; }   // while it connects
    bool isBusy() const { return m_want != Want::Nothing || m_state.phase == core::vpn::Phase::Connecting || m_state.phase == core::vpn::Phase::Disconnecting; }

    void setWatched(bool on);                              // its page is shown: asked every few seconds
    virtual void look(bool everything) = 0;                // asks now; everything: its settings and locations too
    virtual void connectTo(const QString& id) = 0;         // empty: the chosen one
    virtual void disconnectNow() = 0;
    virtual void choose(const QString& id) = 0;            // without connecting
    virtual void setLock(bool on) = 0;
    virtual void set(const QString& setting, const QString& value);
    virtual QuietStart::Program program() const = 0;        // its app, and how it starts without its window
    void startApp();                                       // in the background; then goes on with what couldn't be done without it
    void startAndConnect();                                // ... and connects to the chosen location
    void stopStarting() { m_start.stopWaiting(); }         // (the app itself goes on)
    void openApp();                                        // its own window
    virtual void signIn(const QStringList& answers) = 0;   // what its tool asks for, in its order
    virtual void signOut() = 0;
    // For pictures and tests: this instead of its tool's answers; nothing is asked then.
    void setSample(const State& s, const QList<core::vpn::Place>& places);
    bool isSample() const { return m_sample; }

signals:
    void changed();
    void placesChanged();
    void connectedTo(const QString& id);                   // it stands
    void message(const QString& text, bool detailed, bool bad = false);   // bad: something didn't work

protected:
    enum class Want { Nothing, On, Off };
    using Done = std::function<void(int code, const QString& out, const QString& err)>;
    void run(const QStringList& args, int timeoutMs, Done done, const QByteArray& input = {});   // one after the other
    void question(const QStringList& args, int timeoutMs, Done done);   // likewise; it changes nothing
    void changing();                                       // before each change: questions that still wait are asked after it
    void settle(Want want);                                // after connect or disconnect: asked until it is so
    void started(QuietStart::End end, const QString& why);
    void settled(core::vpn::Phase now);                    // each answer: is it there?
    void setError(const QString& text);
    QString said(const QString& text) const;               // what its tool wrote, after a sentence of ours; nothing: where to look
    QString noAnswer(const QString& text) const;
    void showPhase(core::vpn::Phase p);                    // what was asked for, before the first answer
    void nowhere();                                        // not connected (any more)
    void unanswered(const QString& text);                  // its tool was asked how it is, and didn't tell
    void answered();
    virtual void tick() { look(false); }
    virtual void appAnswers(const QuietStart::Answer& answer) = 0;   // just started: does it answer its tool yet?

    State m_state;
    QList<core::vpn::Place> m_places;
    Want m_want = Want::Nothing;
    int m_tries = 0, m_unanswered = 0;
    QString m_going;                                       // the location that was asked for last (another one may be chosen meanwhile)
    int m_changes = 0;                                     // answers to questions from before a change are left aside
    bool m_again = false;                                  // ... and everything is asked again when it is done
    QString m_leaving;                                     // connected to this one when another was asked for: said for a moment longer
    int m_lag = 0;                                         // ... for so many seconds at most
    bool m_sample = false, m_watched = false;
    QTimer m_poll, m_soon;
    QString m_after;                                       // the location to connect to once its app runs
    int m_starts = 0;                                      // tries left until then
    QuietStart m_start;

private:
    struct Job {
        QStringList args;
        int timeoutMs;
        Done done;
        QByteArray input;
        bool question = false;
    };
    void next();
    QList<Job> m_jobs;
    bool m_running = false, m_asking = false;              // asking: what runs is a question
};

class ExpressVpn : public VpnClient {
    Q_OBJECT
public:
    explicit ExpressVpn(QObject* parent = nullptr);
    QString key() const override { return QStringLiteral("express"); }
    QString name() const override { return QStringLiteral("ExpressVPN"); }
    QString lockName() const override { return QStringLiteral("Network Lock"); }
    QString bestName() const override { return QStringLiteral("Smart Location"); }
    QString bestId() const override { return QStringLiteral("smart"); }
    QString site() const override { return QStringLiteral("https://www.expressvpn.com/latest"); }
    QString account() const override { return QStringLiteral("https://portal.expressvpn.com"); }
    QString tool() const override { return toolPath(); }
    QString app() const override;
    QuietStart::Program program() const override { return QuietStart::expressVpn(app()); }
    static QString toolPath();
    static void setToolPath(const QString& path);          // tests: a stand-in instead of the installed one; "-": none

    void look(bool everything) override;
    void connectTo(const QString& id) override;
    void disconnectNow() override;
    void choose(const QString& id) override;
    void setLock(bool on) override;
    void set(const QString& setting, const QString& value) override;
    void setApp(const QString& path, bool around);         // Split Tunnel: this program goes around the VPN
    void setBackground(bool on);                           // the VPN also without its app
    static QString backgroundKey() { return QStringLiteral("background"); }   // among the values: its tool doesn't tell it, the settings keep it
    void signIn(const QStringList& answers) override;      // an activation code; or email and password
    void signOut() override;

    // The speed test. It runs in ExpressVPN's own tool, over the connection there is; it doesn't change the VPN.
    void testSpeed();
    void stopTest();
    bool isTesting() const { return m_test; }
    const core::vpn::Speed& speed() const { return m_speed; }
    void setSampleSpeed(const core::vpn::Speed& s);

signals:
    void speedChanged();
    void speedDone();                                      // measured whole

private:
    void appAnswers(const QuietStart::Answer& answer) override;
    void ask(const QString& type, std::function<void(const QString&)> take);
    void failed(const QString& what, const QString& text, const QString& location);
    void showProtocol();
    void takePlace(const QString& location);               // `status` names it, and it is the one it's connected to
    QString m_named, m_inUse;                              // `status`: the location, as it says it; the protocol
    QString m_said, m_unsure;                              // ... the one that is believed; another one, until the address tells
    QString m_ip;                                          // the VPN's address
    QString m_later;                                       // chosen while it was connected: its tool gets it once it isn't
    bool m_off = false;                                    // Disconnect was pressed last
    QElapsedTimer m_listAsked;                             // for the locations
    core::vpn::Speed m_speed;
    QProcess* m_test = nullptr;
};

class Windscribe : public VpnClient {
    Q_OBJECT
public:
    explicit Windscribe(QObject* parent = nullptr);
    QString key() const override { return QStringLiteral("windscribe"); }
    QString name() const override { return QStringLiteral("Windscribe"); }
    QString lockName() const override { return QStringLiteral("Firewall"); }
    QString bestName() const override { return QStringLiteral("Best Location"); }
    QString bestId() const override { return QStringLiteral("best"); }
    QString site() const override { return QStringLiteral("https://windscribe.com/download"); }
    QString account() const override { return QStringLiteral("https://windscribe.com/myaccount"); }
    QString tool() const override { return toolPath(); }
    QString app() const override;
    QuietStart::Program program() const override { return QuietStart::windscribe(app()); }
    static QString toolPath();
    static void setToolPath(const QString& path);
    static bool appRuns();                                 // asking its tool would start its app: so this is looked at first
    static void setAppRunsForTests(std::function<bool()> runs);

    void look(bool everything) override;
    void connectTo(const QString& id) override;
    void disconnectNow() override;
    void choose(const QString& id) override;
    void setLock(bool on) override;
    void set(const QString& setting, const QString& value) override;   // "protocol": wireguard, udp ...; empty: automatic
    void signIn(const QStringList& answers) override;      // name, password, code
    void signOut() override;

signals:
    void codeWanted();                                     // the sign-in asks for the code of the user's other device

private:
    void appAnswers(const QuietStart::Answer& answer) override;
    QString m_to, m_city;                                  // connected to this one from here (its tool names only the city)
};
