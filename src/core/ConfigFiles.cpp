#include "ConfigFiles.h"

#include <QSet>
#include <QStringDecoder>

namespace core::config {

namespace {

// Size, time of the last change and inode, as one word: "2431-1766200000-131099".
QString stampCommand(const QString& path) { return QStringLiteral("stat -L -c '%s-%Y-%i' -- ") + shellQuote(path); }

bool run(SshSession& s, const QString& command, QString* out, int* code, QString* error, bool looks = false)
{
    QByteArray o, e;
    int c = -1;
    if (!(looks ? s.look(command, &o, &e, &c, error) : s.exec(command, &o, &e, &c, error))) return false;
    if (out) *out = QString::fromUtf8(o);
    if (code) *code = c;
    if (c != 0 && error) *error = QString::fromUtf8(e).trimmed();
    return true;
}

// The shell's own words, shorter: "cp: cannot create regular file 'x': Permission denied" -> what it means here.
QString plain(const QString& shellError, const QString& path)
{
    if (shellError.contains(QLatin1String("Permission denied")) || shellError.contains(QLatin1String("not permitted")))
        return QStringLiteral("%1 can't be changed with this user name: it needs administrator rights on the server.").arg(path);
    if (shellError.contains(QLatin1String("Read-only file system"))) return QStringLiteral("The drive %1 is on is read-only.").arg(path);
    if (shellError.contains(QLatin1String("No space left"))) return QStringLiteral("The server's drive is full.");
    if (shellError.contains(QLatin1String("No such file"))) return QStringLiteral("%1 isn't there any more.").arg(path);
    return shellError.isEmpty() ? QStringLiteral("The server gave no reason.") : shellError;
}

}  // namespace

QString findCommand(const QStringList& extra)
{
    QStringList pinned;
    for (const QString& p : extra) pinned << shellQuote(p);
    // show: one line for a file that can be read. The size and time come from stat; w or r: whether it can be changed.
    return QStringLiteral(
               "show() { for f in \"$@\"; do [ -f \"$f\" ] && [ -r \"$f\" ] || continue; "
               "if [ -w \"$f\" ]; then w=w; else w=r; fi; "
               "printf '%s\\t%s\\t%s\\n' \"$w\" \"$(stat -L -c '%s %Y' -- \"$f\")\" \"$f\"; done; }; "
               "show %1; "
               // Docker says where each container's compose files are (one line each, several joined by commas).
               "if command -v docker >/dev/null 2>&1; then "
               "ids=$(docker ps -aq 2>/dev/null); "
               "[ -n \"$ids\" ] && docker inspect --format '{{index .Config.Labels \"com.docker.compose.project.config_files\"}}' $ids 2>/dev/null "
               "| tr ',' '\\n' | sort -u | while IFS= read -r c; do [ -n \"$c\" ] && show \"$c\" \"${c%/*}/.env\"; done; fi; "
               "for d in \"$HOME\" \"$HOME/docker\" /srv/docker /opt/docker /docker; do "
               "show \"$d\"/docker-compose.yml \"$d\"/docker-compose.yaml \"$d\"/compose.yml \"$d\"/compose.yaml \"$d\"/.env "
               "\"$d\"/*/docker-compose.yml \"$d\"/*/docker-compose.yaml \"$d\"/*/compose.yml \"$d\"/*/compose.yaml \"$d\"/*/.env; done; "
               "show \"$HOME\"/duckdns/duck.sh /etc/jellyfin/network.xml /etc/jellyfin/system.xml /etc/jellyfin/encoding.xml "
               "/etc/default/jellyfin /etc/nginx/nginx.conf /etc/nginx/conf.d/*.conf /etc/nginx/sites-available/* "
               "/etc/samba/smb.conf /etc/fstab /etc/ssh/sshd_config; true")
        .arg(pinned.isEmpty() ? QStringLiteral("/dev/null") : pinned.join(QLatin1Char(' ')));
}

QList<ConfigFile> parseFound(const QString& output)
{
    QList<ConfigFile> files;
    QSet<QString> seen;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.size() < 3 || (f.at(0) != QLatin1String("w") && f.at(0) != QLatin1String("r"))) continue;
        ConfigFile c;
        c.path = QStringList(f.mid(2)).join(QLatin1Char('\t'));
        if (!c.path.startsWith(QLatin1Char('/')) || seen.contains(c.path)) continue;
        seen.insert(c.path);
        c.writable = f.at(0) == QLatin1String("w");
        c.size = f.at(1).section(QLatin1Char(' '), 0, 0).toLongLong();
        c.modified = QDateTime::fromSecsSinceEpoch(f.at(1).section(QLatin1Char(' '), 1, 1).toLongLong());
        files << c;
    }
    return files;
}

bool looksEditable(const QString& name, qint64 size)
{
    if (size > kMaxBytes) return false;
    const QString n = name.toLower();
    static const QSet<QString> kinds{
        QStringLiteral("yml"),  QStringLiteral("yaml"),    QStringLiteral("conf"), QStringLiteral("cfg"),  QStringLiteral("ini"),
        QStringLiteral("env"),  QStringLiteral("json"),    QStringLiteral("xml"),  QStringLiteral("toml"), QStringLiteral("txt"),
        QStringLiteral("sh"),   QStringLiteral("service"), QStringLiteral("log"),  QStringLiteral("md"),   QStringLiteral("nfo"),
        QStringLiteral("srt"),  QStringLiteral("py"),      QStringLiteral("js"),   QStringLiteral("html"), QStringLiteral("css"),
        QStringLiteral("csv"),  QStringLiteral("list"),    QStringLiteral("rules"), QStringLiteral("timer"), QStringLiteral("mount"),
        QStringLiteral("bak"),  QStringLiteral("old"),     QStringLiteral("before-save"), QStringLiteral("properties")};
    const int dot = int(n.lastIndexOf(QLatin1Char('.')));
    if (dot >= 0 && kinds.contains(n.mid(dot + 1))) return true;
    // No ending, or a name that starts with a dot (.env, .bashrc, Dockerfile, fstab): small ones are worth a try.
    return (dot <= 0) && size <= 256 * 1024;
}

bool decode(const QByteArray& bytes, OpenFile* f, QString* error)
{
    QByteArray b = bytes;
    f->bom = b.startsWith("\xEF\xBB\xBF");
    if (f->bom) b.remove(0, 3);
    if (b.contains('\0')) {
        if (error) *error = QStringLiteral("This isn't a text file.");
        return false;
    }
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = utf8.decode(b);
    if (utf8.hasError()) {
        if (error) *error = QStringLiteral("This file isn't UTF-8 text, so it can't be edited here without changing it.");
        return false;
    }
    // Windows line ends only when every line has them: a file with both kinds is shown and saved as it is.
    const qsizetype crlf = b.count("\r\n");
    f->crlf = crlf > 0 && crlf == b.count('\n') && crlf == b.count('\r');
    if (f->crlf) text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    f->text = text;
    return true;
}

QByteArray encode(const OpenFile& f, const QString& text)
{
    QString t = text;
    // Text boxes give these for the line ends and spaces typed or pasted into them.
    t.replace(QChar(0x2029), QLatin1Char('\n')).replace(QChar(0x2028), QLatin1Char('\n'));
    if (f.crlf) t.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
    QByteArray b = t.toUtf8();
    if (f.bom) b.prepend("\xEF\xBB\xBF");
    return b;
}

QString olderVersionOf(const QString& path) { return path + QStringLiteral(".before-save"); }

bool open(SshSession& s, const QString& path, OpenFile* f, QString* error)
{
    RemoteEntry info;
    if (!s.stat(path, &info, error)) return false;
    if (info.isDir) {
        if (error) *error = QStringLiteral("%1 is a folder.").arg(path);
        return false;
    }
    if (info.size > kMaxBytes) {
        if (error) *error = QStringLiteral("This file is too large for the editor (2 MB at most).");
        return false;
    }
    QString out;
    int code = 0;
    // The stamp before the text: a change in between is then noticed when saving.
    if (!run(s, stampCommand(path) + QStringLiteral("; [ -w %1 ] && echo w || echo r").arg(shellQuote(path)), &out, &code, error, true)) return false;
    const QStringList lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    f->path = path;
    f->stamp = lines.value(0).trimmed();
    f->writable = lines.value(1).trimmed() == QLatin1String("w");
    QByteArray bytes;
    if (!s.readStart(path, kMaxBytes + 1, &bytes, error)) return false;
    return decode(bytes, f, error);
}

Saved save(SshSession& s, OpenFile* f, const QString& text, bool force, QString* error)
{
    QString why;
    const QByteArray bytes = encode(*f, text);
    const QString id = QString::number(QDateTime::currentMSecsSinceEpoch(), 36);
    const QString fresh = f->path + QStringLiteral(".saving-") + id;
    const QString p = shellQuote(f->path), n = shellQuote(fresh), old = shellQuote(olderVersionOf(f->path));
    if (!s.writeNew(fresh, bytes, &why)) {
        if (error) *error = plain(why, f->path);
        return Saved::Failed;
    }
    // On the server, in one go. Exit code 3: someone else changed it. The size is checked once more before the file
    // is touched. Whatever happens, the file this made (and nothing else) is taken away again.
    QString cmd = QStringLiteral("trap 'rm -f -- %1' EXIT; ").arg(QString(n).replace(QLatin1String("'"), QLatin1String("'\\''")));
    if (!force) cmd += QStringLiteral("[ \"$(%1 2>/dev/null)\" = %2 ] || exit 3; ").arg(stampCommand(f->path), shellQuote(f->stamp));
    cmd += QStringLiteral("[ \"$(stat -c %s -- %1)\" = %2 ] || { echo 'The new version arrived incomplete.' >&2; exit 4; }; ").arg(n, QString::number(bytes.size()));
    cmd += QStringLiteral("if [ -f %1 ]; then cp -p -- %1 %2 || exit 5; fi; cat -- %3 > %1 || { cat -- %2 > %1; exit 6; }; %4")
               .arg(p, old, n, stampCommand(f->path));
    QString out;
    int code = -1;
    if (!run(s, cmd, &out, &code, &why)) {
        if (error) *error = why;
        return Saved::Failed;
    }
    if (code == 3) {
        if (error) *error = QStringLiteral("%1 was changed on the server since you opened it.").arg(f->path);
        return Saved::ChangedMeanwhile;
    }
    if (code != 0) {
        if (error) *error = plain(why, f->path);
        return Saved::Failed;
    }
    f->stamp = out.trimmed();
    f->text = text;
    return Saved::Yes;
}

bool hasOlderVersion(SshSession& s, const QString& path)
{
    RemoteEntry e;
    return s.stat(olderVersionOf(path), &e, nullptr) && !e.isDir;
}

bool undoSave(SshSession& s, OpenFile* f, QString* error)
{
    const QString id = QString::number(QDateTime::currentMSecsSinceEpoch(), 36);
    const QString p = shellQuote(f->path), old = shellQuote(olderVersionOf(f->path)), swap = shellQuote(f->path + QStringLiteral(".swap-") + id);
    QString why;
    int code = -1;
    if (!run(s, QStringLiteral("[ -f %2 ] || { echo 'There is no older version.' >&2; exit 2; }; "
                               "cp -p -- %1 %3 || { rm -f -- %3; exit 1; }; cat -- %2 > %1 || { cat -- %3 > %1 && rm -f -- %3; exit 1; }; mv -f -- %3 %2").arg(p, old, swap), nullptr, &code, &why)) {
        if (error) *error = why;
        return false;
    }
    if (code != 0) {
        if (error) *error = plain(why, f->path);
        return false;
    }
    return open(s, f->path, f, error);
}

}  // namespace core::config
