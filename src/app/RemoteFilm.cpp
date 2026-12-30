#include "RemoteFilm.h"

#include <QDeadlineTimer>

#include <algorithm>
#include <cstring>

namespace {
constexpr qint64 kAhead = 16 * 1024 * 1024;                   // (the library reads further ahead by itself)
constexpr int kTries = 4;                                     // to sign in again, before it is given up
}  // namespace

RemoteFilm::RemoteFilm(const Login& login, const QString& path)
    : m_login([&login] {
          Login l = login;
          l.profile.readOnly = false;                         // (its lock is the server's own switch by now: signing in again mustn't set it)
          return l;
      }()),
      m_path(path)
{
    m_thread = QThread::create([this] { work(); });
    m_thread->setObjectName(QStringLiteral("remote film"));
    m_thread->start();
}

RemoteFilm::~RemoteFilm()
{
    cancel();
    while (!m_thread->wait(40)) m_ssh.abort();                // (it may only just have begun to connect)
    delete m_thread;
}

void RemoteFilm::cancel()
{
    {
        const QMutexLocker hold(&m_lock);
        m_quit = true;
    }
    m_change.wakeAll();
    m_ssh.abort();
}

QString RemoteFilm::problem() const
{
    const QMutexLocker hold(&m_lock);
    return m_problem;
}

qint64 RemoteFilm::size()
{
    QMutexLocker hold(&m_lock);
    while (!m_known && !m_quit && !m_broken) m_change.wait(&m_lock);
    return m_known ? m_size : -1;
}

qint64 RemoteFilm::read(char* to, qint64 most)
{
    QMutexLocker hold(&m_lock);
    while (!m_quit && !m_broken && m_ahead.empty() && m_at < m_size) m_change.wait(&m_lock);
    if (m_quit || (m_broken && m_ahead.empty())) return -1;
    qint64 done = 0;
    while (done < most && !m_ahead.empty()) {
        const QByteArray& first = m_ahead.front();
        const qint64 n = std::min(most - done, qint64(first.size() - m_used));
        std::memcpy(to + done, first.constData() + m_used, size_t(n));
        done += n;
        m_used += n;
        if (m_used == first.size()) {
            m_ahead.pop_front();
            m_used = 0;
        }
    }
    m_at += done;
    m_waiting -= done;
    hold.unlock();
    m_change.wakeAll();
    return done;
}

bool RemoteFilm::seek(qint64 at)
{
    {
        const QMutexLocker hold(&m_lock);
        if (m_quit || m_broken || at < 0 || at > m_size) return false;
        if (at >= m_at && at <= m_at + m_waiting) {           // it's here already
            qint64 skip = at - m_at;
            while (skip > 0) {
                const qint64 n = std::min(skip, qint64(m_ahead.front().size() - m_used));
                m_used += n;
                skip -= n;
                m_waiting -= n;
                if (m_used == m_ahead.front().size()) {
                    m_ahead.pop_front();
                    m_used = 0;
                }
            }
            m_at = at;
        } else {
            m_ahead.clear();
            m_used = 0;
            m_waiting = 0;
            m_at = at;
            ++m_round;
        }
    }
    m_change.wakeAll();
    return true;
}

bool RemoteFilm::put(const char* data, qint64 n, int round)
{
    QMutexLocker hold(&m_lock);
    while (!m_quit && round == m_round && m_waiting >= kAhead) m_change.wait(&m_lock);
    if (m_quit || round != m_round) return false;
    m_ahead.emplace_back(data, qsizetype(n));
    m_waiting += n;
    hold.unlock();
    m_change.wakeAll();
    return true;
}

void RemoteFilm::work()
{
    int tries = 0;
    QString error;
    const auto quits = [this] {
        const QMutexLocker hold(&m_lock);
        return m_quit;
    };
    while (!quits()) {
        if (!m_ssh.isConnected()) {
            core::RemoteEntry file;
            const bool in = m_ssh.connect(m_login.profile, m_login.secret, m_login.knownHosts, false, &error) && m_ssh.stat(m_path, &file, &error);
            const QMutexLocker hold(&m_lock);
            if (m_quit) break;
            if (in && file.isDir) error = QStringLiteral("It's a folder.");
            if (!in || file.isDir) {
                m_ssh.disconnect();
                // The first time it says at once what is wrong; later the network may only be gone for a moment.
                if (!m_known || m_ssh.refused() || ++tries >= kTries) {
                    m_problem = error;
                    m_broken = true;
                    m_change.wakeAll();
                    break;
                }
                m_change.wait(&m_lock, QDeadlineTimer(2000 * tries));
                continue;
            }
            m_size = file.size;
            m_known = true;
            m_change.wakeAll();
        }
        qint64 from = 0;
        int round = 0;
        {
            // Everything up to the end is here: until the player jumps.
            QMutexLocker hold(&m_lock);
            while (!m_quit && m_at + m_waiting >= m_size) m_change.wait(&m_lock);
            if (m_quit) break;
            from = m_at + m_waiting;
            round = m_round;
        }
        qint64 got = 0;
        const bool whole = m_ssh.read(m_path, from, [&](const char* data, qint64 n) {
            got += n;
            return put(data, n, round);
        }, &error);
        if (got > 0) tries = 0;
        const QMutexLocker hold(&m_lock);
        if (m_quit) break;
        if (round != m_round) continue;                       // it stopped because the player jumped
        if (whole && got > 0) continue;
        if (whole) {                                          // the file got shorter meanwhile
            m_size = from;
            m_change.wakeAll();
            continue;
        }
        m_ssh.disconnect();                                   // the connection broke
        if (++tries >= kTries) {
            m_problem = error;
            m_broken = true;
            m_change.wakeAll();
            break;
        }
    }
    m_ssh.disconnect();
}
