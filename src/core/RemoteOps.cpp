#include "RemoteOps.h"

#include "Ssh.h"

#include <QRegularExpression>
#include <QUrl>

namespace core::remote {

namespace {
QString q(const QString& s) { return shellQuote(s); }

QString quoted(const QStringList& paths)
{
    QStringList out;
    for (const QString& p : paths) out << q(p);
    return out.join(QLatin1Char(' '));
}

// Prints "<word><tab><path>" (the path quoted already). Not with echo: only some shells' echo makes a tab of "\t", and
// a login shell on Ubuntu (bash) doesn't.
QString tell(const char* word, const QString& path) { return QStringLiteral("printf '%s\\t%s\\n' ") + QLatin1String(word) + QLatin1Char(' ') + path; }

// "./name": a name that starts with "-" is never taken for an option (zip has no "--").
QString dotSlash(const QString& name) { return name.startsWith(QLatin1Char('/')) ? name : QStringLiteral("./") + name; }

QString lowerSuffixKind(const QString& name)
{
    const QString n = name.toLower();
    for (const char* s : {".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tgz", ".tbz2", ".txz", ".tar"})
        if (n.endsWith(QLatin1String(s))) return QStringLiteral("tar");
    if (n.endsWith(QLatin1String(".zip"))) return QStringLiteral("zip");
    if (n.endsWith(QLatin1String(".7z"))) return QStringLiteral("7z");
    if (n.endsWith(QLatin1String(".rar"))) return QStringLiteral("rar");
    return {};
}
}  // namespace

QString stoppable(const QString& command)
{
    // The job runs in its own process group (set -m), so Stop ends cp, tar or find with it, not only the shell
    // around them. fd 3 is the channel's input: it ends when the app closes the channel. The job then has a while to
    // take away its unfinished copy (a big one takes seconds). One argument can't be longer than 128 KB on Linux: a
    // longer job isn't given to a shell of its own.
    const QString job = command.toUtf8().size() < 100000 ? QStringLiteral("sh -c ") + q(command) : QStringLiteral("( ") + command + QStringLiteral(" )");
    return QStringLiteral("set -m; exec 3<&0; %1 </dev/null & p=$!; "
                          "( read -r _ <&3; kill -TERM -$p 2>/dev/null; sleep 30; kill -KILL -$p 2>/dev/null ) >/dev/null 2>&1 </dev/null & r=$!; "
                          "wait $p; s=$?; kill -TERM -$r 2>/dev/null || kill $r 2>/dev/null; exit $s")
        .arg(job);
}

// ---- Properties ----

QString detailsCommand(const QString& path)
{
    return QStringLiteral("stat -L --printf='ABOUT\\t%U\\t%G\\t%A\\n' -- %1 2>/dev/null; if [ -w %1 ]; then echo WRITABLE; fi").arg(q(path));
}

Details parseDetails(const QString& output)
{
    Details d;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.value(0) == QLatin1String("ABOUT") && f.size() >= 4) {
            d.owner = f.at(1);
            d.group = f.at(2);
            d.modeText = f.at(3).trimmed();
        } else if (line.trimmed() == QLatin1String("WRITABLE")) {
            d.writable = true;
        }
    }
    return d;
}

QString folderSizeCommand(const QString& path, int seconds)
{
    // timeout ends find with 124; what was added up until then would be too small, so it isn't said.
    return QStringLiteral("{ timeout %2 find %1 -type f -printf '%s\\n' 2>/dev/null; [ $? -ne 124 ] || echo CUT; } | "
                          "awk '$1 == \"CUT\" { c = 1; next } { b += $1 } END { if (!c) printf \"SIZE\\t%.0f\\n\", b }'")
        .arg(q(path))
        .arg(seconds);
}

bool parseFolderSize(const QString& output, qint64* bytes)
{
    for (const QString& line : output.split(QLatin1Char('\n')))
        if (line.startsWith(QLatin1String("SIZE\t"))) {
            bool ok = false;
            *bytes = line.mid(5).trimmed().toLongLong(&ok);
            return ok;
        }
    return false;
}

QString propsCommand(const QStringList& paths)
{
    // One pass of find over a folder: its files' sizes added up (what Explorer calls Size), the space everything
    // takes on disk, and how many files and folders are inside.
    return QStringLiteral(
               "for p in %1; do printf 'PROP\\t%s\\n' \"$p\"; "
               "stat --printf='STAT\\t%F\\t%U\\t%G\\t%a\\t%A\\t%s\\t%Y\\t%X\\n' -- \"$p\" 2>/dev/null || { echo MISSING; continue; }; "
               "if [ -L \"$p\" ]; then printf 'LINK\\t%s\\n' \"$(readlink -- \"$p\")\"; fi; "
               "if [ -d \"$p\" ] && [ ! -L \"$p\" ]; then "
               "{ [ -r \"$p\" ] && [ -x \"$p\" ]; } || echo CLOSED; "
               "find \"$p\" -printf '%y %s %k\\n' 2>/dev/null | awk '{ if ($1 == \"f\") { f++; b += $2 } else if ($1 == \"d\") d++; k += $3 } "
               "END { printf \"SIZE\\t%.0f\\t%.0f\\t%.0f\\t%.0f\\n\", b, k * 1024, f, (d > 0 ? d - 1 : 0) }'; "
               "else printf 'SIZE\\t%s\\t%s\\t0\\t0\\n' \"$(stat -c %s -- \"$p\")\" \"$(( $(du -sk -- \"$p\" 2>/dev/null | cut -f1) * 1024 ))\"; fi; "
               "df -kP -- \"$p\" 2>/dev/null | tail -n 1 | awk '{ printf \"DF\\t%.0f\\t%.0f\\t%s\\n\", $2 * 1024, $4 * 1024, $6 }'; "
               "done")
        .arg(quoted(paths));
}

QList<Props> parseProps(const QString& output)
{
    QList<Props> out;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        const QString tag = f.value(0).trimmed();
        if (tag == QLatin1String("PROP")) {
            Props p;
            p.path = f.value(1);
            out << p;
            continue;
        }
        if (out.isEmpty()) continue;
        Props& p = out.last();
        if (tag == QLatin1String("STAT") && f.size() >= 9) {
            p.ok = true;
            p.type = f.at(1);
            p.owner = f.at(2);
            p.group = f.at(3);
            p.mode = f.at(4).toInt(nullptr, 8);
            p.modeText = f.at(5);
            p.bytes = f.at(6).toLongLong();
            p.modified = QDateTime::fromSecsSinceEpoch(f.at(7).toLongLong());
            p.accessed = QDateTime::fromSecsSinceEpoch(f.at(8).toLongLong());
        } else if (tag == QLatin1String("LINK")) {
            p.linkTarget = f.value(1);
        } else if (tag == QLatin1String("CLOSED")) {
            p.closed = true;
        } else if (tag == QLatin1String("SIZE") && f.size() >= 5) {
            p.bytes = f.at(1).toLongLong();
            p.diskBytes = f.at(2).toLongLong();
            p.files = f.at(3).toLongLong();
            p.folders = f.at(4).toLongLong();
        } else if (tag == QLatin1String("DF") && f.size() >= 4) {
            p.diskTotal = f.at(1).toLongLong();
            p.freeBytes = f.at(2).toLongLong();
            p.mountPoint = f.at(3).trimmed();
        }
    }
    return out;
}

// ---- Copy, move ----

namespace {
// The shell's part of Copy and Move. What's unfinished never has the real name: a copy grows in a hidden folder of its
// own beside its place (.packrat-xxxxxx) and gets its name once it's whole. Stop, a lost connection or an error take
// that folder away again, and the original stays until the copy is whole.
//   copy_ A B, move_ A B        only where nothing is (looked at again just before the name is given)
//   copyOver A B, moveOver A B  Replace: a file is written over, a folder is merged into one of the same name
//   no A                        "A didn't work"
QString doers()
{
    return QStringLiteral(
        "s=0; k_d=; k_old=; "
        "k_clean() { case \"$k_d\" in */.packrat-?????" "?) rm -rf -- \"$k_d\";; esac; k_d=; }; "
        "trap 'k_clean; exit 143' TERM INT HUP; "
        "no() { printf 'FAIL\\t%s\\n' \"$1\"; s=1; }; "
        "k_free() { { [ ! -e \"$1\" ] && [ ! -L \"$1\" ]; } || { printf 'something named %s is there now\\n' \"${1##*/}\" >&2; return 1; }; }; "
        // a whole copy, then its name ($3: over what's there)
        "k_whole() { k_d=$(mktemp -d \"${2%/*}/.packrat-XXXXXX\") || { k_d=; return 1; }; "
        "cp -a -T -- \"$1\" \"$k_d/x\" && { [ -n \"$3\" ] || k_free \"$2\"; } && mv -f -T -- \"$k_d/x\" \"$2\"; set -- $?; k_clean; return $1; }; "
        // the drive a folder is on, and whether both items' folders are on the same one
        "k_on() { stat -c %d:%m -- \"${1%/*}/\" 2>/dev/null; }; "
        "k_near() { [ \"$(k_on \"$1\")\" = \"$(k_on \"$2\")\" ]; }; "
        // A new name on the same drive; onto another one, a whole copy and then the original goes. (mv by itself would
        // copy straight to the final name. --no-copy stops that: from coreutils 9.5 on.)
        "k_move() { if [ -z \"$k_old\" ]; then k_e=$(LC_ALL=C mv --no-copy -f -T -- \"$1\" \"$2\" 2>&1) && return 0; "
        "case \"$k_e\" in *'ross-device link'|*'ross-device link (os error 18)') ;; *no-copy*) k_old=1;; *) printf '%s\\n' \"$k_e\" >&2; return 1;; esac; fi; "
        "if [ -n \"$k_old\" ] && k_near \"$1\" \"$2\"; then mv -f -T -- \"$1\" \"$2\"; return; fi; "
        "[ -w \"${1%/*}/\" ] || { printf 'nothing can be taken out of %s\\n' \"${1%/*}/\" >&2; return 1; }; "
        "k_whole \"$1\" \"$2\" \"$3\" && rm -rf -- \"$1\"; }; "
        // a folder into one of the same name, file by file ($3: mv or cp)
        "k_merge() { k_d=$(mktemp -d \"$2/.packrat-XXXXXX\") || { k_d=; return 1; }; "
        "k_b=$(cd -- \"$1\" && find . -type d -exec sh -c 'for f do [ -d \"$0/$f\" ] || { mkdir -- \"$0/$f\" && chmod \"$(stat -c %a -- \"$f\")\" \"$0/$f\"; } || echo bad; done' \"$2\" {} + && "
        "find . ! -type d -exec sh -c 't=$1; h=$2; shift 2; for f do if [ \"$h\" = mv ]; then mv -f -T -- \"$f\" \"$0/$f\"; "
        "else cp -a -T -- \"$f\" \"$t/x\" && mv -f -T -- \"$t/x\" \"$0/$f\"; fi || echo bad; done' \"$2\" \"$k_d\" \"$3\" {} + || echo bad); "
        "k_clean; [ -z \"$k_b\" ]; }; "
        "k_dirs() { [ -d \"$1\" ] && [ ! -L \"$1\" ] && [ -d \"$2\" ] && [ ! -L \"$2\" ]; }; "
        "copy_() { k_free \"$2\" && k_whole \"$1\" \"$2\" '' || no \"$1\"; }; "
        "move_() { k_free \"$2\" && k_move \"$1\" \"$2\" '' || no \"$1\"; }; "
        "copyOver() { if k_dirs \"$1\" \"$2\"; then k_merge \"$1\" \"$2\" cp; else k_whole \"$1\" \"$2\" over; fi || no \"$1\"; }; "
        "moveOver() { if ! k_dirs \"$1\" \"$2\"; then k_move \"$1\" \"$2\" over; "
        "elif k_near \"$1\" \"$2\"; then k_merge \"$1\" \"$2\" mv && find \"$1\" -depth -type d -exec rmdir -- {} +; "
        "else k_merge \"$1\" \"$2\" cp && rm -rf -- \"$1\"; fi || no \"$1\"; }; ");
}

QString eachPair(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over, const char* plain, const char* replacing)
{
    QString out = doers();
    for (const auto& [from, to] : pairs) out += QLatin1String(over.contains(to) ? replacing : plain) + QLatin1Char(' ') + q(from) + QLatin1Char(' ') + q(to) + QStringLiteral("; ");
    return out + QStringLiteral("exit $s");
}
}  // namespace

QString copyPairsCommand(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over) { return eachPair(pairs, over, "copy_", "copyOver"); }

QString movePairsCommand(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over) { return eachPair(pairs, over, "move_", "moveOver"); }

QString existingCommand(const QString& folder, const QStringList& names)
{
    return QStringLiteral("cd -- %1 && for n in %2; do if [ -e \"$n\" ] || [ -L \"$n\" ]; then printf '%s\\n' \"$n\"; fi; done")
        .arg(q(folder), quoted(names));
}

QString freeName(const QString& name, const QStringList& taken, bool isDir, bool copyWording)
{
    QString base = name, ext;
    if (!isDir) {
        const QString lower = name.toLower();
        int dot = -1;
        for (const char* d : {".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst"})
            if (lower.endsWith(QLatin1String(d)) && lower.size() > int(qstrlen(d))) dot = int(name.size() - qstrlen(d));
        if (dot < 0) dot = int(name.lastIndexOf(QLatin1Char('.')));
        if (dot > 0) {
            base = name.left(dot);
            ext = name.mid(dot);
        }
    }
    for (int i = 1; i < 10000; ++i) {
        QString candidate;
        if (copyWording) candidate = i == 1 ? QStringLiteral("%1 (Copy)%2").arg(base, ext) : QStringLiteral("%1 (Copy %2)%3").arg(base).arg(i).arg(ext);
        else candidate = QStringLiteral("%1 (%2)%3").arg(base).arg(i + 1).arg(ext);
        if (!taken.contains(candidate)) return candidate;
    }
    return name + QStringLiteral(" (Copy)");
}

// ---- Trash ----

QString trashCommand(const QStringList& paths)
{
    return doers() + QStringLiteral(
               "if command -v gio >/dev/null 2>&1; then s=0; for p in %1; do gio trash -- \"$p\" 2>/dev/null || { %2; s=1; }; done; exit $s; fi; "
               "t=\"$HOME/.local/share/Trash\"; mkdir -p \"$t/files\" \"$t/info\" || exit 1; "
               "for p in %1; do b=$(basename -- \"$p\"); n=\"$b\"; i=1; "
               "while [ -e \"$t/files/$n\" ] || [ -e \"$t/info/$n.trashinfo\" ]; do i=$((i+1)); n=\"$b.$i\"; done; "
               "a=\"$(cd -- \"$(dirname -- \"$p\")\" && pwd)/$b\"; a=$(printf '%s\\n' \"$a\" | sed 's/[%]/&25/g'); "
               "printf '[Trash Info]\\nPath=%s\\nDeletionDate=%s\\n' \"$a\" \"$(date +%Y-%m-%dT%H:%M:%S)\" > \"$t/info/$n.trashinfo\" "
               "&& k_move \"$p\" \"$t/files/$n\" '' || { [ -e \"$t/files/$n\" ] || rm -f -- \"$t/info/$n.trashinfo\"; %2; s=1; }; done; exit $s")
        .arg(quoted(paths), tell("FAIL", QStringLiteral("\"$p\"")));
}

QString trashListCommand()
{
    // The home Trash and each drive's own (.Trash-<uid>, or .Trash/<uid>), as the freedesktop.org spec has them.
    return QStringLiteral(
        "u=$(id -u); { echo \"$HOME/.local/share/Trash\"; df -P 2>/dev/null | awk 'NR > 1 { print $6 }' | "
        "while read -r m; do echo \"$m/.Trash-$u\"; echo \"$m/.Trash/$u\"; done; } | sort -u | while read -r t; do "
        "[ -d \"$t/info\" ] || continue; for i in \"$t\"/info/*.trashinfo; do [ -f \"$i\" ] || continue; "
        "n=$(basename -- \"$i\" .trashinfo); f=\"$t/files/$n\"; [ -e \"$f\" ] || [ -L \"$f\" ] || continue; "
        "o=$(sed -n 's/^Path=//p' \"$i\" | head -n 1); d=$(sed -n 's/^DeletionDate=//p' \"$i\" | head -n 1); "
        "if [ -d \"$f\" ] && [ ! -L \"$f\" ]; then k=d; s=$(du -sb -- \"$f\" 2>/dev/null | cut -f1); else k=f; s=$(stat -c %s -- \"$f\" 2>/dev/null); fi; "
        // (the date in the file is in the server's own time zone: as seconds, it is the same moment everywhere)
        "w=$(date -d \"$d\" +%s 2>/dev/null || stat -c %Y -- \"$i\" 2>/dev/null); "
        "printf 'TRASH\\t%s\\t%s\\t%s\\t%s\\t%s\\t%s\\t%s\\n' \"$t\" \"$n\" \"$o\" \"$d\" \"$s\" \"$k\" \"$w\"; done; done");
}

QString trashCountCommand()
{
    return QStringLiteral(
        "u=$(id -u); { echo \"$HOME/.local/share/Trash\"; df -P 2>/dev/null | awk 'NR > 1 { print $6 }' | "
        "while read -r m; do echo \"$m/.Trash-$u\"; echo \"$m/.Trash/$u\"; done; } | sort -u | while read -r t; do "
        "[ -d \"$t/info\" ] && find \"$t/info\" -maxdepth 1 -name '*.trashinfo' -printf 'x\\n' 2>/dev/null; done | wc -l");
}

QList<TrashItem> parseTrashList(const QString& output)
{
    QList<TrashItem> out;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.value(0) != QLatin1String("TRASH") || f.size() < 7) continue;
        TrashItem t;
        t.trashDir = f.at(1);
        t.name = f.at(2);
        // The spec writes the path %-encoded; a drive's own Trash writes it from the drive's top folder.
        QString orig = QUrl::fromPercentEncoding(f.at(3).toUtf8());
        if (!orig.startsWith(QLatin1Char('/'))) {
            QString top = t.trashDir;
            static const QRegularExpression own(QStringLiteral("/\\.Trash-\\d+$")), shared(QStringLiteral("/\\.Trash/\\d+$"));
            top.remove(own);
            top.remove(shared);
            orig = joinRemote(top.isEmpty() ? QStringLiteral("/") : top, orig);
        }
        t.originalPath = orig;
        bool known = false;
        const qint64 when = f.value(7).trimmed().toLongLong(&known);
        t.deleted = known ? QDateTime::fromSecsSinceEpoch(when) : QDateTime::fromString(f.at(4).trimmed(), Qt::ISODate);
        t.bytes = f.at(5).toLongLong();
        t.isDir = f.at(6).trimmed() == QLatin1String("d");
        out << t;
    }
    return out;
}

QString restoreCommand(const QList<TrashItem>& items)
{
    QString out = doers() + QStringLiteral("back() { if ! k_free \"$1\" 2>/dev/null; then printf 'EXISTS\\t%s\\n' \"$1\"; s=1; "
                                           "else mkdir -p -- \"${1%/*}/\" && k_move \"$2\" \"$1\" '' && rm -f -- \"$3\" || no \"$1\"; fi; }; ");
    for (const TrashItem& t : items)
        out += QStringLiteral("back %1 %2 %3; ").arg(q(t.originalPath), q(t.trashDir + QStringLiteral("/files/") + t.name),
                                                     q(t.trashDir + QStringLiteral("/info/") + t.name + QStringLiteral(".trashinfo")));
    return out + QStringLiteral("exit $s");
}

QString deleteFromTrashCommand(const QList<TrashItem>& items)
{
    QStringList parts;
    for (const TrashItem& t : items) {
        // Only ever inside a Trash folder's files/ and info/.
        if (t.name.isEmpty() || t.name.contains(QLatin1Char('/')) || t.name == QLatin1String("..") || t.name == QLatin1String(".")) continue;
        const QString file = q(t.trashDir + QStringLiteral("/files/") + t.name), info = q(t.trashDir + QStringLiteral("/info/") + t.name + QStringLiteral(".trashinfo"));
        parts << QStringLiteral("{ rm -rf -- %1 && rm -f -- %2; } || { %3; s=1; }").arg(file, info, tell("FAIL", file));
    }
    if (parts.isEmpty()) return QStringLiteral("true");
    return QStringLiteral("s=0; %1; exit $s").arg(parts.join(QStringLiteral("; ")));
}

// ---- Archives ----

QString compressCommand(const QString& folder, const QStringList& names, const QString& archiveName, ArchiveKind kind)
{
    QStringList items;
    for (const QString& n : names) items << q(dotSlash(n));
    const QString list = items.join(QLatin1Char(' '));
    const QString archive = q(dotSlash(archiveName));
    // Only where nothing of that name is, and with that name only once it's whole (as a copy). zip when it's there,
    // else Python's own zip module (Ubuntu always has python3).
    const QString pack = kind == ArchiveKind::TarGz
                             ? QStringLiteral("tar -czf \"$k_d/a.tar.gz\" ") + list
                             : QStringLiteral("if command -v zip >/dev/null 2>&1; then zip -r -q -y \"$k_d/a.zip\" ") + list +
                                   QStringLiteral("; elif command -v python3 >/dev/null 2>&1; then python3 -m zipfile -c \"$k_d/a.zip\" ") + list +
                                   QStringLiteral("; else echo 'Neither zip nor python3 is on the server.' >&2; false; fi");
    return doers() + QStringLiteral("cd -- ") + q(folder) + QStringLiteral(" && k_free ") + archive +
           QStringLiteral(" && { k_d=$(mktemp -d ./.packrat-XXXXXX) || { k_d=; exit 1; }; } && { ") + pack + QStringLiteral("; } && k_free ") + archive +
           QStringLiteral(" && mv -T -- \"$k_d\"/a.* ") + archive + QStringLiteral("; s=$?; k_clean; exit $s");
}

bool isArchive(const QString& name) { return !lowerSuffixKind(name).isEmpty(); }

QString archiveBaseName(const QString& name)
{
    const QString lower = name.toLower();
    for (const char* s : {".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tgz", ".tbz2", ".txz", ".tar", ".zip", ".7z", ".rar"})
        if (lower.endsWith(QLatin1String(s)) && lower.size() > int(qstrlen(s))) return name.left(name.size() - int(qstrlen(s)));
    return name;
}

static QString pythonUnzip()
{
    // Python's own "zipfile -e" writes over files that are there. Its extract() leaves out "..", "." and a leading slash
    // in the names, so they are looked up the same way.
    return QStringLiteral(
        "import os, sys, zipfile\n"
        "z = zipfile.ZipFile(sys.argv[1])\n"
        "for i in z.infolist():\n"
        "    p = os.path.join(sys.argv[2], *[c for c in i.filename.split('/') if c not in ('', '.', '..')])\n"
        "    if i.is_dir() or not os.path.lexists(p):\n"
        "        z.extract(i, sys.argv[2])\n");
}

QString extractCommand(const QString& archive, const QString& destFolder)
{
    // Never over files that are there already (tar --skip-old-files, unzip -n, 7z -aos, unrar -o-).
    const QString a = q(archive), d = q(destFolder);
    const QString kind = lowerSuffixKind(archive);
    QString run;
    if (kind == QLatin1String("tar")) run = QStringLiteral("tar --skip-old-files -xf %1 -C %2").arg(a, d);
    else if (kind == QLatin1String("zip"))
        run = QStringLiteral("if command -v unzip >/dev/null 2>&1; then unzip -q -n %1 -d %2; "
                             "elif command -v python3 >/dev/null 2>&1; then python3 -c %3 %1 %2; "
                             "else echo 'Neither unzip nor python3 is on the server.' >&2; exit 127; fi")
                  .arg(a, d, q(pythonUnzip()));
    else if (kind == QLatin1String("7z"))
        run = QStringLiteral("if command -v 7z >/dev/null 2>&1; then 7z x -aos -bd -y -o%2 %1 >/dev/null; elif command -v 7za >/dev/null 2>&1; then 7za x -aos -bd -y -o%2 %1 >/dev/null; "
                             "else echo '7z isn'\\''t on the server (sudo apt install 7zip).' >&2; exit 127; fi")
                  .arg(a, d);
    else if (kind == QLatin1String("rar"))
        run = QStringLiteral("if command -v unrar >/dev/null 2>&1; then unrar x -o- -idq %1 %2/; elif command -v 7z >/dev/null 2>&1; then 7z x -aos -bd -y -o%2 %1 >/dev/null; "
                             "else echo 'unrar isn'\\''t on the server (sudo apt install unrar).' >&2; exit 127; fi")
                  .arg(a, d);
    else return QStringLiteral("echo 'Not an archive the app can open.' >&2; exit 1");
    return QStringLiteral("mkdir -p -- %1 && %2").arg(d, run);
}

// ---- Permissions and owner ----

QString chmodCommand(const QStringList& paths, const Rights& r, bool recursive)
{
    QStringList says;
    const char who[] = "ugo";
    const char what[] = "rwx";
    for (int w = 0; w < 3; ++w) {
        QString one;
        for (const bool give : {true, false}) {
            QString letters;
            for (int i = 0; i < 3; ++i)
                if ((give ? r.add : r.remove) & (0400 >> (w * 3 + i))) letters += QLatin1Char(give && recursive && what[i] == 'x' ? 'X' : what[i]);
            if (!letters.isEmpty()) one += (give ? QLatin1Char('+') : QLatin1Char('-')) + letters;
        }
        if (!one.isEmpty()) says << QLatin1Char(who[w]) + one;
    }
    return QStringLiteral("chmod %1%2 -- %3").arg(recursive ? QStringLiteral("-R ") : QString(), says.join(QLatin1Char(',')), quoted(paths));
}

QString chownCommand(const QStringList& paths, const QString& owner, const QString& group, bool recursive)
{
    const QString who = group.isEmpty() ? owner : owner + QLatin1Char(':') + group;   // (":media": the group only)
    return QStringLiteral("chown %1%2 -- %3").arg(recursive ? QStringLiteral("-R ") : QString(), q(who), quoted(paths));
}

QString modeText(int mode, bool isDir)
{
    QString s = isDir ? QStringLiteral("d") : QStringLiteral("-");
    const char* rwx = "rwx";
    for (int shift = 6; shift >= 0; shift -= 3)
        for (int b = 0; b < 3; ++b) s += (mode >> (shift + 2 - b)) & 1 ? QLatin1Char(rwx[b]) : QLatin1Char('-');
    return s;
}

// ---- Search ----

QString searchCommand(const QString& folder, const QString& text, bool hidden, int limit)
{
    QString pattern = text;
    static const QRegularExpression glob(QStringLiteral("([*?\\[\\]\\\\])"));
    pattern.replace(glob, QStringLiteral("\\\\1"));
    pattern = QLatin1Char('*') + pattern + QLatin1Char('*');
    const QString skipHidden = hidden ? QString() : QStringLiteral("-name '.*' -prune -o ");
    // One line each: a name with a line break in it would look like two items, so it's left out.
    return QStringLiteral("cd -- %1 && find . -mindepth 1 %2! -path %5 -iname %3 -printf '%y\\t%s\\t%T@\\t%P\\n' 2>/dev/null | head -n %4")
        .arg(q(folder), skipHidden, q(pattern), QString::number(limit), q(QStringLiteral("*\n*")));   // together: a name may hold "%4"
}

QList<Found> parseSearch(const QString& output)
{
    QList<Found> out;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.size() < 4 || f.at(3).isEmpty()) continue;
        Found x;
        x.isDir = f.at(0) == QLatin1String("d");
        x.isLink = f.at(0) == QLatin1String("l");
        x.size = f.at(1).toLongLong();
        x.modified = QDateTime::fromSecsSinceEpoch(qint64(f.at(2).toDouble()));
        x.relPath = f.mid(3).join(QLatin1Char('\t'));
        out << x;
    }
    return out;
}

// ---- Free space ----

QString freeSpaceCommand(const QString& folder) { return QStringLiteral("df -kP -- %1 2>/dev/null | tail -n 1").arg(q(folder)); }

bool parseFreeSpace(const QString& output, qint64* freeBytes, qint64* totalBytes)
{
    const QStringList f = output.trimmed().split(QRegularExpression(QStringLiteral("\\s+")));
    if (f.size() < 6) return false;
    bool ok1 = false, ok2 = false;
    const qint64 total = f.at(1).toLongLong(&ok1) * 1024, avail = f.at(3).toLongLong(&ok2) * 1024;
    if (!ok1 || !ok2) return false;
    if (freeBytes) *freeBytes = avail;
    if (totalBytes) *totalBytes = total;
    return true;
}

}  // namespace core::remote
