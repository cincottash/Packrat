// Tailscale on this computer, started from wherever it is missed: the Tailscale page, the Network page's card, and the
// notice about a server that is reached through it. Its Windows service (Windows asks for permission), then its app in the
// background (QuietStart.h), then connected, all with one click.
//
// Tailscale's own word for "the service runs, but not its app" is NoState: the service does nothing until the app is there.
// The same word stands for the first moments after the app's start, so the app's process tells the two apart.
#pragma once

#include "QuietStart.h"
#include "core/Services.h"

class TailscaleStart : public QObject {
    Q_OBJECT
public:
    static TailscaleStart* it();
    enum class State { Unknown, NotInstalled, NoService, NoApp, Starting, SignIn, Approval, OtherUser, Off, On };
    static State of(const core::TailscaleStatus& s);
    static QString words(State s);           // "Not Started": in title case, as it stands beside the dot
    static QString more(State s);            // what it means, or what to do: a sentence; empty: nothing to add
    static bool canStart(State s);           // a click on Start Tailscale helps
    static QString tip(State s);             // what that button does

    State state() const { return m_state; }  // at the last look, whoever looked
    void saw(const core::TailscaleStatus& s);
    void look();                             // asks Tailscale, every few seconds at most
    void start();                            // and connects it
    void stopWaiting() { m_start.stopWaiting(); }
    bool isWaiting() const { return m_start.isWaiting(); }
    static QString waitingText();

    // Is this address in a Tailscale network (100.64.0.0/10, *.ts.net)?
    static bool isAddress(const QString& host);

signals:
    void changed();                          // the state, or whether it is being started
    void ended(bool ok, const QString& why); // ok: it is connected. Without a why: stopWaiting()

private:
    explicit TailscaleStart(QObject* parent = nullptr);
    void step(const QuietStart::Answer& answer);
    void ask(std::function<void(const core::TailscaleStatus&)> then);
    void stop(const QString& why);

    QuietStart m_start;
    State m_state = State::Unknown;
    QElapsedTimer m_looked;
    bool m_serviceAsked = false, m_appStarted = false, m_upAsked = false;
    QString m_why;
};
