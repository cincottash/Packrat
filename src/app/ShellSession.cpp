#include "ShellSession.h"

#include "SshConnection.h"

ShellSession::ShellSession(const core::SshProfile& p, const QString& secret, bool acceptNewKey, const QString& startFolder, QObject* parent)
    : QThread(parent), m_profile(p), m_secret(secret), m_folder(startFolder), m_accept(acceptNewKey)
{
}

ShellSession::~ShellSession()
{
    stop();
    wait(5000);
}

void ShellSession::stop()
{
    m_stop = true;
    // A session still connecting, or waiting on a server that no longer answers, ends at once.
    QMutexLocker lock(&m_mutex);
    if (m_session) m_session->abort();
}

void ShellSession::write(const QByteArray& data)
{
    QMutexLocker lock(&m_mutex);
    m_pending += data;
}

void ShellSession::resizeTerminal(int cols, int rows)
{
    QMutexLocker lock(&m_mutex);
    m_cols = cols;
    m_rows = rows;
    m_resize = true;
}

void ShellSession::run()
{
    core::SshSession s;
    {
        QMutexLocker lock(&m_mutex);
        if (m_stop) return;
        m_session = &s;
    }
    work(s);
    QMutexLocker lock(&m_mutex);
    m_session = nullptr;
}

void ShellSession::work(core::SshSession& s)
{
    QString error, fp;
    core::SshSession::HostKey hk = core::SshSession::HostKey::Known;
    if (!s.connect(m_profile, m_secret, knownHostsFile(), m_accept, &error, &hk, &fp)) {
        m_keyBefore = s.keyBefore();
        m_route = s.route();
        emit failed(error, int(hk), fp);
        return;
    }
    int cols, rows;
    {
        QMutexLocker lock(&m_mutex);
        cols = m_cols;
        rows = m_rows;
        m_resize = false;
    }
    if (!s.openShell(cols, rows, &error)) {
        emit failed(error, int(core::SshSession::HostKey::Known), QString());
        return;
    }
    emit opened();
    if (!m_command.isEmpty()) s.writeShell(QStringLiteral("clear; exec %1\n").arg(m_command).toUtf8());
    else if (!m_folder.isEmpty()) s.writeShell((QStringLiteral("cd %1 && clear\n").arg(core::shellQuote(m_folder))).toUtf8());
    char buf[32768];
    while (!m_stop) {
        const int n = s.readShell(buf, sizeof buf, m_resting ? 250 : 8);
        if (n < 0) break;
        if (n > 0) emit output(QByteArray(buf, n));
        QByteArray out;
        bool resize = false;
        {
            QMutexLocker lock(&m_mutex);
            out.swap(m_pending);
            resize = m_resize;
            m_resize = false;
            cols = m_cols;
            rows = m_rows;
        }
        if (!out.isEmpty() && !s.writeShell(out)) break;
        if (resize) s.resizeShell(cols, rows);
    }
    m_cut = !s.shellClosed();
    s.disconnect();
    emit closed();
}
