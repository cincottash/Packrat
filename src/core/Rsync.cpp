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

QString windowsPath(const QString& wslPath)
{
    static const QRegularExpression mounted(QStringLiteral("^/mnt/([a-z])(/.*)?$"));
    const auto m = mounted.match(wslPath);
    return m.hasMatch() ? m.captured(1).toUpper() + QLatin1Char(':') + (m.captured(2).isEmpty() ? QStringLiteral("/") : m.captured(2)) : wslPath;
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
    // (--partial alone would put what is half-sent under the file's own name.)
    QStringList a = {QStringLiteral("-rltp"), QStringLiteral("--chmod=D755,F644"), QStringLiteral("--partial-dir=.rsync-partial"),
                     QStringLiteral("--protect-args"), QStringLiteral("--no-inc-recursive"), o.dryRun ? QStringLiteral("--out-format=%i %n") : QStringLiteral("--info=progress2,name1")};
    const bool remote = o.destination.contains(QLatin1Char('@')) && o.destination.contains(QLatin1Char(':')) &&
                        !QRegularExpression(QStringLiteral("^[A-Za-z]:[\\\\/]")).match(o.destination).hasMatch();
    if (remote) {
        // rsync splits this at spaces without a shell; ssh expands the ~ of -i itself.
        QString ssh = QStringLiteral("ssh -p %1").arg(o.port);
        if (!o.identity.isEmpty() && !o.identity.contains(QLatin1Char(' '))) ssh += QStringLiteral(" -i ") + o.identity;
        a << QStringLiteral("-e") << ssh + QStringLiteral(" -o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=15");
    }
    if (o.dryRun) a << QStringLiteral("--dry-run") << QStringLiteral("-ii");   // (twice: also what stays as it is, so that silence never means "it is there")
    if (o.removeSent) a << QStringLiteral("--remove-source-files");
    if (o.again) a << QStringLiteral("--ignore-times");
    if (!o.replacedAs.isEmpty()) a << QStringLiteral("--backup") << QStringLiteral("--suffix=") + o.replacedAs;
    if (o.keepThere) a << QStringLiteral("--ignore-existing");
    if (!o.only.isEmpty()) a << QStringLiteral("--from0") << QStringLiteral("--files-from=-");
    for (QString rel : o.only.isEmpty() ? o.leaveOut : QStringList()) {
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

QByteArray onlyList(const Options& o)
{
    QByteArray out;
    for (const QString& rel : o.only) out += QDir::fromNativeSeparators(rel).toUtf8() + '\0';
    return out;
}

bool parseItem(const QString& line, Item* item)
{
    static const QRegularExpression re(QStringLiteral("^[<>ch.]([fdLDS])(\\S{9,}) (.+)$"));
    const auto m = re.match(line);
    if (!m.hasMatch()) return false;
    item->folder = m.captured(1) == QLatin1String("d");
    item->isNew = m.captured(2).startsWith(QLatin1Char('+'));
    item->otherSize = m.captured(2).at(1) == QLatin1Char('s');
    item->otherDate = m.captured(2).at(2).toLower() == QLatin1Char('t');
    item->name = printedName(m.captured(3));
    return true;
}

bool parseProgress(const QString& line, Progress* p)
{
    static const QRegularExpression re(QStringLiteral("^\\s*([\\d,.]+)B?\\s+(\\d+)%\\s+(\\S+)\\s+(\\d+:\\d+:\\d+)(?:\\s*\\([^)]*\\))?(.*)$"));
    const auto m = re.match(line);
    if (!m.hasMatch()) return false;
    QString bytes = m.captured(1);
    bytes.remove(QLatin1Char(',')).remove(QLatin1Char('.'));
    p->bytes = bytes.toLongLong();
    p->percent = m.captured(2).toInt();
    p->speed = m.captured(3);
    p->timeLeft = m.captured(4);
    p->after = m.captured(5).trimmed();
    return true;
}

QString printedName(const QString& printed)
{
    if (!printed.contains(QLatin1String("\\#"))) return printed;
    const QByteArray in = printed.toUtf8();
    QByteArray out;
    const auto octal = [&in](qsizetype i) { return i < in.size() && in.at(i) >= '0' && in.at(i) <= '7'; };
    for (qsizetype i = 0; i < in.size(); ++i) {
        if (in.at(i) == '\\' && i + 4 < in.size() && in.at(i + 1) == '#' && octal(i + 2) && octal(i + 3) && octal(i + 4)) {
            out += char((in.at(i + 2) - '0') * 64 + (in.at(i + 3) - '0') * 8 + (in.at(i + 4) - '0'));
            i += 4;
        } else {
            out += in.at(i);
        }
    }
    return QString::fromUtf8(out);
}

int secondsOf(const QString& timeLeft)
{
    const QStringList p = timeLeft.split(QLatin1Char(':'));
    return p.size() == 3 ? p.at(0).toInt() * 3600 + p.at(1).toInt() * 60 + p.at(2).toInt() : -1;
}

QString tellingLine(const QStringList& lines)
{
    for (const char* cause : {"REMOTE HOST IDENTIFICATION HAS CHANGED", "Permission denied (publickey", "Host key verification failed", "command not found", "No space left", "Permission denied"})
        for (const QString& l : lines)
            if (l.contains(QLatin1String(cause), Qt::CaseInsensitive)) return l;
    for (const QString& l : lines)
        if (!l.startsWith(QLatin1String("rsync error:"))) return l;
    return lines.value(lines.size() - 1);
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
    // The key of the server itself, not of the user: a new one, or none that ssh knows yet.
#ifdef Q_OS_WIN
    const QString in = QStringLiteral("in WSL, "), whose = QStringLiteral("WSL's own SSH");
#else
    const QString in, whose = QStringLiteral("ssh on this computer");
#endif
    if (last.contains(QLatin1String("REMOTE HOST IDENTIFICATION HAS CHANGED"), Qt::CaseInsensitive))
        return QStringLiteral("The server has another key than the one %1 knows, so rsync didn't connect. That is right if the server was set up anew: "
                              "then, %2run ssh-keygen -R with the server's address, and connect once with ssh. If it wasn't, another "
                              "computer may be answering at that address.").arg(whose, in);
    if (last.contains(QLatin1String("Host key verification failed"), Qt::CaseInsensitive))
        return QStringLiteral("%1 doesn't know this server's key yet, so rsync didn't connect: %2connect once with ssh and confirm the key. Built-In Copy (SFTP) "
                              "under Method works at once: it uses the sign-in from the Files page.").arg(whose.at(0).toUpper() + whose.mid(1), in);
    if (last.contains(QLatin1String("Permission denied (publickey"), Qt::CaseInsensitive))
#ifdef Q_OS_WIN
        return QStringLiteral("rsync couldn't sign in to the server. It uses WSL's own SSH: a key in WSL's ~/.ssh that the "
                              "server accepts (ssh-copy-id), as when rsync is run manually. Built-In Copy (SFTP) under Method "
                              "works at once: it uses the sign-in from the Files page.");
#else
        return QStringLiteral("rsync couldn't sign in to the server. It uses ssh: a key in ~/.ssh that the server accepts "
                              "(ssh-copy-id, or Set Up Key Sign-In on the Files page), as when rsync is run manually. Built-In "
                              "Copy (SFTP) under Method works at once: it uses the sign-in from the Files page.");
#endif
    if (last.contains(QLatin1String("command not found"), Qt::CaseInsensitive) || exitCode == 127)
#ifdef Q_OS_WIN
        return QStringLiteral("rsync isn't installed in WSL (in WSL: sudo apt install rsync), or on the server.");
#else
        return QStringLiteral("rsync isn't installed on the server.");
#endif
    if (last.contains(QLatin1String("No space left"), Qt::CaseInsensitive)) return QStringLiteral("The drive the files go to is full.");
    if (last.contains(QLatin1String("Permission denied"), Qt::CaseInsensitive))
        return QStringLiteral("Your user may not write to the folder the files go to.");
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
