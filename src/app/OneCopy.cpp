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

bool OneCopy::another(As as)
{
    QLocalSocket s;
    s.connectToServer(m_name);
    if (s.waitForConnected(400)) {
#ifdef Q_OS_WIN
        AllowSetForegroundWindow(ASFW_ANY);           // else its window only blinks in the taskbar
#endif
        s.write(as == As::Update ? "update\n" : "show\n");
        s.waitForBytesWritten(400);
        // One that hangs doesn't answer: then this one starts after all, better two than none.
        const QByteArray said = s.waitForReadyRead(3000) ? s.readAll() : QByteArray();
        if (said.startsWith("ok")) return true;
        if (as == As::Update) return s.state() == QLocalSocket::ConnectedState;    // (there is one: no second list beside it)
        if (!said.startsWith("leaving")) return false;
        if (s.state() == QLocalSocket::ConnectedState) s.waitForDisconnected(30000);
        m_tookOver = true;
    }
    listen(as);
    return false;
}

void OneCopy::listen(As as)
{
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(m_name)) {
        QLocalServer::removeServer(m_name);           // left behind by one that crashed
        m_server->listen(m_name);
    }
    connect(m_server, &QLocalServer::newConnection, this, [this, as] {
        while (QLocalSocket* c = m_server->nextPendingConnection()) {
            connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
            const auto read = [this, c, as] {
                if (!c->canReadLine()) return;
                const QByteArray line = c->readLine();
                if (line != "show\n" && line != "update\n") return;
                const bool show = line == "show\n", leaves = as == As::Update && show;
                c->write(leaves ? "leaving\n" : "ok\n");
                c->flush();
                if (leaves) {
                    m_server->close();                // (the next one's name)
                    emit windowWanted();
                } else if (show) {
                    emit startedAgain();
                } else if (as == As::Window) {
                    emit updateWanted();
                }
            };
            connect(c, &QLocalSocket::readyRead, this, read);
            read();
        }
    });
}
