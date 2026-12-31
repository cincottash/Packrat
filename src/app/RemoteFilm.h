// A film on the server, read over SSH piece by piece while it plays: nothing is copied to this computer first. It has a
// connection of its own, so that the Files page goes on beside it, and only ever reads: it works on a server that is Read
// Only too. When the connection breaks it signs in again and goes on where it was.
#pragma once

#include "VideoEngine.h"
#include "core/Ssh.h"

#include <QByteArray>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>

#include <deque>

class RemoteFilm : public VideoEngine::Reader {
public:
    struct Login {
        core::SshProfile profile;
        QString secret, knownHosts;
    };
    RemoteFilm(const Login& login, const QString& path);
    ~RemoteFilm() override;

    qint64 size() override;                                   // waits until it's signed in
    qint64 read(char* to, qint64 most) override;
    bool seek(qint64 at) override;
    void cancel() override;
    QString problem() const override;

private:
    void work();                                              // its thread: fills the pieces ahead of the player
    bool put(const char* data, qint64 n, int round);          // false: something else is wanted now

    const Login m_login;
    const QString m_path;
    core::SshSession m_ssh;
    mutable QMutex m_lock;
    QWaitCondition m_change;
    std::deque<QByteArray> m_ahead;
    qint64 m_size = -1, m_at = 0, m_waiting = 0;              // m_at: of the next byte for the player; m_waiting: bytes in m_ahead
    qsizetype m_used = 0;                                     // of the first piece
    int m_round = 0;                                          // counts the jumps
    bool m_known = false, m_quit = false, m_broken = false;
    QString m_problem;
    QThread* m_thread;
};
