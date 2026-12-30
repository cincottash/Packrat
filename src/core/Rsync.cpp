#include "Rsync.h"

#include <QDir>
#include <QRegularExpression>

namespace core::rsync {

QString wslPath(const QString& windowsPath)
{
    QString p = QDir::fromNativeSeparators(windowsPath);
    static const QRegularExpression drive(QStringLiteral("^([A-Za-z]):/?(.*)$"));
    const auto m = drive.match(p);
    if (!m.hasMatch()) return p;
    QString rest = m.captured(2);
    while (rest.endsWith(QLatin1Char('/'))) rest.chop(1);
    return QStringLiteral("/mnt/%1%2").arg(m.captured(1).toLower(), rest.isEmpty() ? QString() : QLatin1Char('/') + rest);
}

QStringList wslArgs(const Options& o) { return QStringList{QStringLiteral("--exec"), QStringLiteral("rsync")} + rsyncArgs(o); }

#ifdef Q_OS_WIN
QString program() { return QStringLiteral("wsl.exe"); }
QStringList programArgs(const Options& o) { return wslArgs(o); }
#else
QString program() { return QStringLiteral("rsync"); }
QStringList programArgs(const Options& o) { return rsyncArgs(o); }
#endif

QStringList rsyncArgs(const Options& o)
{
    // Folders 755 and files 644 on the server: a Windows drive seen from WSL says 777 for everything.
    QStringList a = {QStringLiteral("-rltp"), QStringLiteral("--chmod=D755,F644"), QStringLiteral("--partial"),
                     QStringLiteral("--protect-args"), QStringLiteral("--no-inc-recursive"), QStringLiteral("--info=progress2,name1")};
    const bool remote = o.destination.contains(QLatin1Char('@')) && o.destination.contains(QLatin1Char(':')) &&
                        !QRegularExpression(QStringLiteral("^[A-Za-z]:[\\\\/]")).match(o.destination).hasMatch();
    if (remote) {
        // rsync splits this at spaces without a shell; ssh expands the ~ of -i itself.
        QString ssh = QStringLiteral("ssh -p %1").arg(o.port);
        if (!o.identity.isEmpty() && !o.identity.contains(QLatin1Char(' '))) ssh += QStringLiteral(" -i ") + o.identity;
        a << QStringLiteral("-e") << ssh + QStringLiteral(" -o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=15");
    }
    if (o.dryRun) a << QStringLiteral("--dry-run");
    if (o.removeSent) a << QStringLiteral("--remove-source-files");
    for (QString rel : o.leaveOut) {
        // Anchored at the folder sent; rsync's wildcard characters in a name are taken as they are.
        rel = QDir::fromNativeSeparators(rel);
        static const QRegularExpression wild(QStringLiteral("([*?\\[\\\\])"));
        rel.replace(wild, QStringLiteral("\\\\1"));
        a << QStringLiteral("--exclude=/") + rel;
    }
    a << wslPath(o.source) + QLatin1Char('/');
    a << (remote ? o.destination : wslPath(o.destination)) + QLatin1Char('/');
    return a;
}

bool parseProgress(const QString& line, Progress* p)
{
    static const QRegularExpression re(QStringLiteral("^\\s*([\\d,.]+)\\s+(\\d+)%\\s+(\\S+)\\s+(\\d+:\\d+:\\d+)"));
    const auto m = re.match(line);
    if (!m.hasMatch()) return false;
    QString bytes = m.captured(1);
    bytes.remove(QLatin1Char(',')).remove(QLatin1Char('.'));
    p->bytes = bytes.toLongLong();
    p->percent = m.captured(2).toInt();
    p->speed = m.captured(3);
    p->timeLeft = m.captured(4);
    return true;
}

double speedOf(const QString& text)
{
    static const QRegularExpression re(QStringLiteral("^\\s*([\\d.,]+)\\s*([kMGT]?)B/s"));
    const auto m = re.match(text);
    if (!m.hasMatch()) return 0;
    QString n = m.captured(1);
    n.replace(QLatin1Char(','), QLatin1Char('.'));       // (as some languages write it)
    double v = n.toDouble();
    for (qsizetype i = m.captured(2).isEmpty() ? 0 : QStringLiteral("kMGT").indexOf(m.captured(2)) + 1; i > 0; --i) v *= 1024;
    return v;
}

QString explain(int exitCode, const QString& last)
{
    if (last.contains(QLatin1String("Permission denied (publickey"), Qt::CaseInsensitive) ||
        last.contains(QLatin1String("Host key verification failed"), Qt::CaseInsensitive))
#ifdef Q_OS_WIN
        return QStringLiteral("rsync couldn't sign in to the server. It uses WSL's own SSH: a key in WSL's ~/.ssh that the "
                              "server accepts (ssh-copy-id), as when rsync is run by hand.");
#else
        return QStringLiteral("rsync couldn't sign in to the server. It uses ssh: a key in ~/.ssh that the server accepts "
                              "(ssh-copy-id, or Set Up Key Sign-In on the Files page), as when rsync is run by hand.");
#endif
    if (last.contains(QLatin1String("command not found"), Qt::CaseInsensitive) || exitCode == 127)
#ifdef Q_OS_WIN
        return QStringLiteral("rsync isn't installed in WSL (in WSL: sudo apt install rsync), or on the server.");
#else
        return QStringLiteral("rsync isn't installed on the server.");
#endif
    if (last.contains(QLatin1String("No space left"), Qt::CaseInsensitive)) return QStringLiteral("The server's drive is full.");
    switch (exitCode) {
    case 0: return {};
    case 20: return QStringLiteral("Stopped.");
    case 23: return QStringLiteral("Some files couldn't be sent: %1").arg(last);
    case 24: return QStringLiteral("Some files vanished while sending (they were moved or deleted).");
    case 255: return QStringLiteral("The connection to the server failed: %1").arg(last);
#ifdef Q_OS_WIN
    case -1: return QStringLiteral("WSL couldn't be started. Is WSL installed (wsl --install)?");
#else
    case -1: return QStringLiteral("rsync couldn't be started. Is it installed?");
#endif
    default: return QStringLiteral("rsync stopped (code %1): %2").arg(exitCode).arg(last);
    }
}

}  // namespace core::rsync
