#include "OneCopy.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

OneCopy::OneCopy(const QString& folder, QObject* parent) : QObject(parent)
{
    const QFileInfo f(folder);
    QString key = f.exists() ? f.canonicalFilePath() : QDir::cleanPath(folder);
#ifdef Q_OS_WIN
    key = key.toLower();
#endif
    // One name for each user and folder. (On Windows the names are those of the whole computer.)
    key += QLatin1Char('\n') + QDir::homePath();
    m_name = QStringLiteral(APP_NAME "-") + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
}

bool OneCopy::another()
{
    QLocalSocket s;
    s.connectToServer(m_name);
    if (s.waitForConnected(400)) {
#ifdef Q_OS_WIN
        AllowSetForegroundWindow(ASFW_ANY);           // else its window only blinks in the taskbar
#endif
        s.write("show\n");
        s.waitForBytesWritten(400);
        // One that hangs doesn't answer: then this one starts after all, better two than none.
        return s.waitForReadyRead(3000) && s.readAll().startsWith("ok");
    }
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(m_name)) {
        QLocalServer::removeServer(m_name);           // left behind by one that crashed
        m_server->listen(m_name);
    }
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket* c = m_server->nextPendingConnection()) {
            connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
            const auto read = [this, c] {
                if (!c->canReadLine() || c->readLine() != "show\n") return;
                c->write("ok\n");
                c->flush();
                emit startedAgain();
            };
            connect(c, &QLocalSocket::readyRead, this, read);
            read();
        }
    });
    return false;
}
