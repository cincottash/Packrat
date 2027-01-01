// The connection to the server in use: signing in (this phone's key; a password only once, to add that key), which
// address it goes through (home or Tailscale), noticing when it broke and connecting again, and the server's status.
#pragma once

#include "PhoneStore.h"

#include "app/SshConnection.h"
#include "core/ServerCare.h"
#include "core/ServerFacts.h"

#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <functional>

// A question to the user, shown by the one dialog in Main.qml.
struct Question {
    QString title, text;
    QString input;                // "": none, "text", "password"
    QString typed;                // what the input starts with
    QStringList buttons;          // the first one is the plain "yes"
    bool danger = false;          // the first button is red
    std::function<QString(const QString& typed)> wrong = {};   // what's wrong with what was typed, or nothing: it's said under the box, and the question stays
    QString trouble = {};         // what was wrong with it the last time: under the box from the start
};
using Answer = std::function<void(int button, const QString& typed)>;   // -1: closed without an answer

class PhoneServer : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.server")
    Q_PROPERTY(QString state READ stateName NOTIFY changed)          // none, off, connecting, on, failed
    Q_PROPERTY(bool on READ isOn NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool offline READ offline NOTIFY changed)              // the phone itself has no network
    Q_PROPERTY(QString through READ through NOTIFY changed)          // "Through Tailscale", "On the Home Network"
    Q_PROPERTY(bool tailscale READ throughTailscale NOTIFY changed)
    // drives (each: name, path, space, used in %, full), jellyfin, jellyfinRuns, up. After connecting it's the one of the
    // last time (statusOld) until the server has answered, so that the screen has its shape from the start.
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool statusOld READ statusOld NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // The server showed another key than the known one, so it isn't connected: address, before, now (the fingerprints), and
    // tailscale (it's the address there, which nobody else can have). Otherwise nothing.
    Q_PROPERTY(QVariantMap newKey READ newKey NOTIFY changed)
    Q_PROPERTY(QString readOnly READ readOnly NOTIFY changed)        // Read Only is on: why nothing there can be changed; otherwise nothing
public:
    enum class State { None, Off, Connecting, On, Failed };

    PhoneServer(PhoneStore& store, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);

    State state() const { return m_state; }
    QString stateName() const;
    bool isOn() const { return m_state == State::On; }
    QString name() const { return m_store.current(); }
    QString error() const;                                           // and that it is tried again, when it is
    bool offline() const { return m_offline; }
    bool tryingAgain() const { return m_state == State::Connecting || m_retry.isActive() || (m_offline && m_again); }   // by itself, sooner or later
    QString through() const;
    bool throughTailscale() const { return isOn() && m_conn.route().tailscale; }
    QString address() const { return isOn() ? m_conn.route().host : QString(); }
    QVariantMap status() const { return m_status; }
    bool statusOld() const { return m_statusOld; }
    QVariantList drives() const { return m_status.value(QStringLiteral("drives")).toList(); }   // all it has, found by themselves
    bool busy() const { return m_busy > 0; }
    QVariantMap newKey() const;
    QString homeFolder() const { return m_home; }
    core::SshProfile profile() const { return m_store.server(m_store.current()); }

    // Read Only: the connection itself refuses every change (core/Ssh.h). This is asked first, before a question or a choice
    // that would lead nowhere: false says why at once.
    QString readOnly() const;
    bool mayChange();

    // The profile ready to sign in with (this phone's key in it), for a second connection: the console's, a transfer's.
    core::SshProfile signInProfile() const;
    SshConnection* connection() { return &m_conn; }                  // to open a second line like it (Thumbs)

    // Work on the connection's thread; done() comes back here. A connection that broke during it is opened again.
    template <typename R>
    void run(std::function<R(core::SshSession&)> work, std::function<void(R)> done)
    {
        struct Result {
            R value;
            bool lost;
        };
        setBusy(+1);
        const int round = m_round;
        m_conn.run<Result>([work](core::SshSession& s) {
            Result r{work(s), false};
            r.lost = s.lost();
            return r;
        }, [this, done, round](Result r) {
            setBusy(-1);
            if (round == m_round && r.lost && isOn()) lostIt();
            if (done) done(r.value);
        });
    }

    Q_INVOKABLE void connectNow();
    Q_INVOKABLE void disconnectNow();
    Q_INVOKABLE void use(const QString& name);                       // switches to another server and connects
    Q_INVOKABLE void refreshStatus();
    Q_INVOKABLE void trustNewKey();                                  // asks once more, then connects with newKey()
    void connectWith(const QString& name, const QString& password);  // a server just added
    void appActive(bool active);                                     // the app came to the front, or went away
    void reconnect();                                                // the way to the server was changed
    void keepTrying(bool on);                                        // a transfer waits for it: tried until it's there, at most 30 s apart
    void networkIs(bool there);                                      // the phone lost its network, or has one again
    void networkChanged();                                           // another one: from the Wi-Fi to the mobile network, say
    void look();                                                     // whether the connection still works; if not, it's opened again

signals:
    void changed();
    void statusChanged();
    void drivesChanged();
    void busyChanged();
    void connected();
    void disconnected();        // by the user: what uses its own connection ends too
    void keyChanged();          // newKey() is one that wasn't shown yet
    void said(const QString& text);

private:
    void attempt(const QString& password, bool accept, int round);
    void opened(const SshConnection::Opened& o, const QString& password, bool accept, int tries);
    void askPassword(const QString& trouble, int tries);
    void addKey();
    void lostIt();
    void fromTheStart();                                             // connecting again by itself: the first try now
    void setState(State s, const QString& error = QString());
    void setBusy(int d);
    void takeStatus(const QVariantMap& status, bool old);
    QVariantMap lastStatus() const;

    // Of which server, at which address.
    struct NewKey {
        QString server, address, before, now;
        bool tailscale = false;
        bool same(const NewKey& o) const { return server == o.server && address == o.address && now == o.now; }
    };

    PhoneStore& m_store;
    std::function<void(const Question&, Answer)> m_ask;
    NewKey m_newKey;                                                 // the last one that was shown
    bool m_keyIsNew = false;                                         // it is why the last try failed
    NewKey m_trust;                                                  // the user said yes to it; kept (Ssh.h) once the sign-in with it worked
    SshConnection m_conn;
    State m_state = State::None;
    QString m_error, m_home;
    QVariantMap m_status;
    bool m_statusOld = true;
    int m_round = 0;                  // counts connections: an answer that belongs to an earlier one is left alone
    int m_busy = 0;
    bool m_again = false;             // connecting again by itself after the connection broke
    bool m_keep = false;              // ...for as long as it takes
    bool m_failed = false;            // that it isn't connected was on the screen
    bool m_noAnswer = false;          // it failed because nothing answered, not because the server refused
    bool m_offline = false;
    int m_tried = 0;                  // how many of the pauses between the tries are over
    QTimer m_retry;                   // the next try
    QTimer m_gone;                    // without a network for a moment: many a change from one to another looks like that
    QTimer m_check;                   // the time a look at the connection may take
    qint64 m_away = 0;                // when the app went to the back
};
