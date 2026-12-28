// One SSH terminal session on its own thread, so the window never waits on the network: the PC app's Console page and
// the phone app's console both run these.
#pragma once

#include "core/Ssh.h"

#include <QMutex>
#include <QThread>
#include <atomic>

class ShellSession : public QThread {
    Q_OBJECT
public:
    ShellSession(const core::SshProfile& p, const QString& secret, bool acceptNewKey, const QString& startFolder, QObject* parent = nullptr);
    ~ShellSession() override;
    void write(const QByteArray& data);
    void resizeTerminal(int cols, int rows);
    void stop();
    // Nobody looks at it now (a phone app in the background): it looks for output four times a second only.
    void setResting(bool on) { m_resting = on; }

signals:
    void output(const QByteArray& data);
    void opened();
    void failed(const QString& error, int hostKey, const QString& fingerprint);
    void closed();

protected:
    void run() override;

private:
    void work(core::SshSession& s);

    core::SshProfile m_profile;
    QString m_secret, m_folder;
    bool m_accept;
    QMutex m_mutex;
    core::SshSession* m_session = nullptr;   // while run() has one (guarded by m_mutex)
    QByteArray m_pending;
    int m_cols = 80, m_rows = 24;
    bool m_resize = false;
    std::atomic_bool m_stop{false}, m_resting{false};
};
