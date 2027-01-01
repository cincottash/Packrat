#include "RemoteOps.h"

#include "Ssh.h"

#include <QMap>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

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
    // (Nothing for a folder this user may not look into: its size isn't 0, it isn't known.)
    return QStringLiteral("[ ! -d %1 ] || { [ -r %1 ] && [ -x %1 ]; } || exit 0; { timeout %2 find %1 -type f -printf '%s\\n' 2>/dev/null; [ $? -ne 124 ] || echo CUT; } | "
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
// What Replace takes away goes to the Trash first: k_aside and k_unaside are trashers()' ones then.
QString doers()
{
    return QStringLiteral(
        "s=0; k_d=; k_old=; "
        "k_clean() { case \"$k_d\" in */.packrat-?????" "?) rm -rf -- \"$k_d\";; esac; k_d=; }; "
        "trap 'k_clean; exit 143' TERM INT HUP; "
        "k_aside() { :; }; k_unaside() { :; }; "
        "no() { [ -n \"$k_quiet\" ] || printf 'FAIL\\t%s\\n' \"$1\"; s=1; }; k_quiet=; "
        "k_free() { { [ ! -e \"$1\" ] && [ ! -L \"$1\" ]; } || { printf 'something named %s is there now\\n' \"${1##*/}\" >&2; return 1; }; }; "
        // What an item is now: every name in it, with its kind, size, time and number. A move onto another drive notes it
        // before it copies (k_seen). Changed since: the original stays, as the copy may lack what was written to it.
        "k_seen=; k_list() { LC_ALL=C find \"$1\" -printf '%p %y %s %T@ %i\\n' 2>/dev/null | LC_ALL=C sort | cksum; }; "
        "k_still() { [ -z \"$k_seen\" ] || [ \"$(k_list \"$1\")\" = \"$k_seen\" ] || { echo 'it was changed while it was copied, so the original stays where it is' >&2; return 1; }; }; "
        "k_rid() { k_still \"$1\" && rm -rf -- \"$1\"; }; "
        // a whole copy, then its name ($3: over what's there, $4 and $5: for k_aside)
        "k_whole() { k_d=$(mktemp -d \"${2%/*}/.packrat-XXXXXX\") || { k_d=; return 1; }; "
        "cp -a -T -- \"$1\" \"$k_d/x\" && k_still \"$1\" && { if [ -n \"$3\" ]; then k_aside \"$2\" \"$4\" \"$5\"; else k_free \"$2\"; fi; } && mv -f -T -- \"$k_d/x\" \"$2\"; "
        "set -- $?; [ $1 = 0 ] || k_unaside; k_was=; k_clean; return $1; }; "
        // the drive a folder is on, and whether both items' folders are on the same one
        "k_on() { stat -c %d:%m -- \"${1%/*}/\" 2>/dev/null; }; "
        "k_near() { [ \"$(k_on \"$1\")\" = \"$(k_on \"$2\")\" ]; }; "
        // A new name on the same drive; onto another one, a whole copy and then the original goes. (mv by itself would
        // copy straight to the final name. --no-copy stops that: from coreutils 9.5 on.)
        "k_move() { if [ -z \"$k_old\" ]; then k_e=$(LC_ALL=C mv --no-copy -f -T -- \"$1\" \"$2\" 2>&1) && return 0; "
        "case \"$k_e\" in *'ross-device link'|*'ross-device link (os error 18)') ;; *no-copy*) k_old=1;; *) printf '%s\\n' \"$k_e\" >&2; return 1;; esac; fi; "
        "if [ -n \"$k_old\" ] && k_near \"$1\" \"$2\"; then mv -f -T -- \"$1\" \"$2\"; return; fi; "
        "[ -w \"${1%/*}/\" ] || { printf 'nothing can be taken out of %s\\n' \"${1%/*}/\" >&2; return 1; }; "
        "k_seen=$(k_list \"$1\"); k_whole \"$1\" \"$2\" \"$3\" && k_rid \"$1\"; set -- $?; k_seen=; return $1; }; "
        // A folder into one of the same name, file by file ($3: mv or cp). What is in both goes to k_hold's folder ($4: its
        // name) before the new one gets its place, and back when that fails.
        "k_hold() { k_h=; }; k_held() { :; }; "
        "k_merge() { k_hold \"$2\" \"$4\" || return 1; k_d=$(mktemp -d \"$2/.packrat-XXXXXX\") || { k_d=; k_held; return 1; }; "
        "k_b=$(cd -- \"$1\" && find . -type d -exec sh -c 'for f do [ -d \"$0/$f\" ] || { mkdir -- \"$0/$f\" && chmod \"$(stat -c %a -- \"$f\")\" \"$0/$f\"; } || echo bad; done' \"$2\" {} + && "
        "find . ! -type d -exec sh -c 't=$1; h=$2; o=$3; shift 3; e=; trap \"e=1\" TERM INT HUP; "
        "bad() { echo bad; [ \"$h\" = mv ] || rm -f -- \"$t/x\"; }; "
        "for f do [ -z \"$e\" ] || { echo bad; break; }; "
        "x=$f; if [ \"$h\" = cp ]; then x=$t/x; cp -a -T -- \"$f\" \"$x\" || { bad; continue; }; fi; "
        "a=; if [ -n \"$o\" ] && { [ -e \"$0/$f\" ] || [ -L \"$0/$f\" ]; }; then "
        "{ [ ! -d \"$0/$f\" ] || [ -L \"$0/$f\" ]; } && mkdir -p -- \"$o/${f%/*}\" && mv -T -- \"$0/$f\" \"$o/$f\" || { bad; continue; }; a=1; fi; "
        "mv -f -T -- \"$x\" \"$0/$f\" || { [ -z \"$a\" ] || [ -e \"$0/$f\" ] || mv -T -- \"$o/$f\" \"$0/$f\"; bad; }; "
        "done' \"$2\" \"$k_d\" \"$3\" \"$k_h\" {} + || echo bad); "
        "k_clean; k_held; [ -z \"$k_b\" ]; }; "
        "k_dirs() { [ -d \"$1\" ] && [ ! -L \"$1\" ] && [ -d \"$2\" ] && [ ! -L \"$2\" ]; }; "
        "copy_() { k_free \"$2\" && k_whole \"$1\" \"$2\" '' || no \"$1\"; }; "
        "move_() { k_free \"$2\" && k_move \"$1\" \"$2\" '' || no \"$1\"; }; "
        // One item under two names (a drive that is there twice): to replace one is to lose both. (Two names of one file on
        // the same drive are two files to a person: those are fine.)
        "k_same() { [ \"$1\" -ef \"$2\" ] && { [ -d \"$1\" ] || ! k_near \"$1\" \"$2\"; } && echo 'they are the same item' >&2; }; "
        // $3 and $4: k_aside's, $5: k_hold's
        "copyOver() { if k_same \"$1\" \"$2\"; then false; elif k_dirs \"$1\" \"$2\"; then k_merge \"$1\" \"$2\" cp \"$5\"; else k_whole \"$1\" \"$2\" over \"$3\" \"$4\"; fi || no \"$1\"; }; "
        "moveOver() { if k_same \"$1\" \"$2\"; then false; elif ! k_dirs \"$1\" \"$2\"; then "
        "if k_near \"$1\" \"$2\"; then { k_aside \"$2\" \"$3\" \"$4\" && k_move \"$1\" \"$2\" over; } || { k_unaside; false; }; "
        "elif [ ! -w \"${1%/*}/\" ]; then printf 'nothing can be taken out of %s\\n' \"${1%/*}/\" >&2; false; "
        "else k_seen=$(k_list \"$1\"); k_whole \"$1\" \"$2\" over \"$3\" \"$4\" && k_rid \"$1\"; fi; "
        "elif k_near \"$1\" \"$2\"; then k_merge \"$1\" \"$2\" mv \"$5\" && find \"$1\" -depth -type d -exec rmdir -- {} +; "
        "else k_seen=$(k_list \"$1\"); k_merge \"$1\" \"$2\" cp \"$5\" && k_rid \"$1\"; fi || no \"$1\"; k_was=; k_seen=; }; ");
}

// What all commands about the Trash need: this user's number (k_u), and k_bins, which prints every Trash of theirs: the
// one in their home, and on each drive .Trash/<number> or .Trash-<number> at its top. A drive that is there under two
// names has one Trash.
QString bins()
{
    return QStringLiteral(
        "k_u=$(id -u); "
        "k_mounts() { awk '{ m = $2; gsub(/\\\\040/, \" \", m); gsub(/\\\\011/, \"\\t\", m); gsub(/\\\\134/, \"\\\\\\\\\", m); print m }' /proc/self/mounts 2>/dev/null; }; "
        "k_bins() { { printf '%s\\n' \"$HOME/.local/share/Trash\"; k_mounts | while IFS= read -r m; do m=${m%/}; "
        "[ -k \"$m/.Trash\" ] && [ ! -L \"$m/.Trash\" ] && printf '%s\\n' \"$m/.Trash/$k_u\"; printf '%s\\n' \"$m/.Trash-$k_u\"; done; } | "
        "{ k_seen=' '; while IFS= read -r t; do [ -d \"$t/info\" ] && [ -d \"$t/files\" ] || continue; "
        "[ ! -L \"$t\" ] || [ \"$t\" = \"$HOME/.local/share/Trash\" ] || continue; "
        "i=$(stat -L -c %d:%i -- \"$t\"); case \"$k_seen\" in *\" $i \"*) continue;; esac; k_seen=\"$k_seen$i \"; printf '%s\\n' \"$t\"; done; }; }; "
        // the items of one: the path of each .trashinfo whose item is there
        "k_infos() { find \"$1/info/\" -maxdepth 1 -type f -name '*.trashinfo' 2>/dev/null | while IFS= read -r i; do n=${i##*/}; n=${n%.trashinfo}; "
        "if [ -e \"$1/files/$n\" ] || [ -L \"$1/files/$n\" ]; then printf '%s\\n' \"$i\"; fi; done; }; ");
}

// An item's name in the Trash: its own, without what a line of a list can't hold, and short enough for ".trashinfo" and a
// number after it. (Its real name is in its .trashinfo.)
QString trashName(const QString& name)
{
    QString n = name;
    for (QChar& c : n)
        if (c.unicode() < 0x20 || c.unicode() == 0x7f) c = QLatin1Char('_');
    while (n.toUtf8().size() > 230) n.chop(n.size() > 1 && n.at(n.size() - 1).isLowSurrogate() ? 2 : 1);
    return n;
}

// The names an item gets in the Trash and in its .trashinfo, empty where they are its own.
struct TrashNames {
    QString there, written;
    explicit TrashNames(const QString& name) : there(trashName(name)), written(QString::fromLatin1(QUrl::toPercentEncoding(name)))
    {
        if (there == name) there.clear();
        if (written == name) written.clear();
    }
};
const QString kReplaced = QStringLiteral(" (Replaced Files)");

// The shell's part of the Trash (after doers()): k_from FOLDER, then k_trash NAME THERE WRITTEN for each item in it.
QString trashers(bool copying)
{
    return bins() + QStringLiteral(
        "LC_ALL=C; export LC_ALL; k_copying=%1; k_left=; k_i=; k_f=; k_home=\"$HOME/.local/share/Trash\"; k_all=$(k_mounts); k_nl='\n'; "
        // the .trashinfo of an item that didn't come
        "k_drop() { [ -z \"$k_i\" ] || [ -e \"$k_f\" ] || [ -L \"$k_f\" ] || rm -f -- \"$k_i\"; k_i=; }; "
        // stopped just after an item came there: it is said, or Undo would leave that one behind
        "k_late() { [ -z \"$k_i\" ] || [ -e \"$k_p\" ] || [ -L \"$k_p\" ] || { [ ! -e \"$k_f\" ] && [ ! -L \"$k_f\" ]; } || printf 'MOVED\\t%s\\t%s\\t%s\\n' \"$n\" \"$k_t\" \"$k_p\"; }; "
        "trap 'k_clean; k_late; k_drop; exit 143' TERM INT HUP; "
        "k_enc() { printf '%s' \"$1\" | od -An -v -tx1 | awk 'BEGIN { for (i = 33; i < 127; ++i) c[sprintf(\"%02x\", i)] = sprintf(\"%c\", i) } "
        "{ for (i = 1; i <= NF; ++i) printf \"%s\", (($i in c) && c[$i] ~ /[A-Za-z0-9._~\\/-]/ ? c[$i] : \"%\" toupper($i)) }'; }; "
        // A Trash at a drive's top is only used if it is this user's (or the drive's owner's: drives without owners, as
        // Windows' ones, show the same one for everything), and no link to somewhere else. (umask: mkdir -m fails on drives without rights.)
        "k_make() { [ -d \"$1\" ] || k_say=$(umask 077; mkdir -- \"$1\" 2>&1) || [ -d \"$1\" ]; }; "
        "k_ours() { [ ! -L \"$1\" ] && [ -w \"$1\" ] && [ -x \"$1\" ] && { [ -O \"$1\" ] || [ \"$(stat -c %u -- \"$1\")\" = \"$(stat -c %u -- \"$k_top/\")\" ]; }; }; "
        "k_bin() { k_make \"$1\" && k_ours \"$1\" && k_make \"$1/files\" && k_ours \"$1/files\" && k_make \"$1/info\" && k_ours \"$1/info\" && "
        "[ \"$(stat -c %d:%m -- \"$1/files/\")\" = \"$k_here\" ]; }; "
        // the folder the next items are in: which Trash is theirs (k_t), and their folder as its .trashinfo has it (k_rel)
        "k_from() { k_dir=${1%/}; k_t=; k_say=; k_now=$(date +%Y-%m-%dT%H:%M:%S); k_phys=$(cd -- \"$1\" && pwd -P) || return; k_phys=${k_phys%/}; "
        "k_here=$(stat -c %d:%m -- \"$k_phys/\"); k_top=${k_here#*:}; k_top=${k_top%/}; "
        "if [ -n \"$k_copying\" ] || [ \"$k_here\" = \"$(stat -c %d:%m -- \"$k_home/files/\")\" ]; then k_t=$k_home; k_rel=$(k_enc \"$k_dir/\"); return; fi; "
        "if [ -k \"$k_top/.Trash\" ] && [ -d \"$k_top/.Trash\" ] && [ ! -L \"$k_top/.Trash\" ] && k_bin \"$k_top/.Trash/$k_u\"; then k_t=\"$k_top/.Trash/$k_u\"; "
        "elif k_bin \"$k_top/.Trash-$k_u\"; then k_t=\"$k_top/.Trash-$k_u\"; else return; fi; k_rel=${k_phys#\"$k_top\"}/; k_rel=$(k_enc \"${k_rel#/}\"); }; "
        // It stays: its drive has no Trash. (Not for one that couldn't be taken out of its folder anyway.)
        "k_stay() { if [ -w \"$k_dir/\" ]; then printf 'NOTRASH\\t%s\\t%s\\n' \"$k_say\" \"$1\"; k_left=1; else printf 'nothing can be taken out of %s\\n' \"$k_dir/\" >&2; no \"$1\"; fi; }; "
        // only a new name on the same drive: 2 if the drive can't do that
        "k_name() { if [ -z \"$k_old\" ]; then k_e=$(mv --no-copy -f -T -- \"$1\" \"$2\" 2>&1) && return 0; "
        "case \"$k_e\" in *'ross-device link'|*'ross-device link (os error 18)') return 2;; *no-copy*) k_old=1;; *) printf '%s\\n' \"$k_e\" >&2; return 1;; esac; fi; "
        "mv -f -T -- \"$1\" \"$2\" || return 1; }; "
        // a copy: only of what can be taken away afterwards
        "k_far() { if [ -d \"$1\" ] && [ ! -L \"$1\" ] && [ -n \"$(find \"$1\" -type d ! -writable -print -quit)\" ]; then echo 'Permission denied' >&2; return 1; fi; k_move \"$1\" \"$2\" ''; }; "
        // name, name in the Trash, name as the .trashinfo has it (empty: the same)
        "k_trash() { k_p=\"$k_dir/$1\"; if [ ! -e \"$k_p\" ] && [ ! -L \"$k_p\" ]; then echo 'No such file' >&2; no \"$k_p\"; return; fi; "
        "if [ ! -L \"$k_p\" ]; then case \"$k_nl$k_all$k_nl\" in *\"$k_nl$k_phys/$1$k_nl\"*|*\"$k_nl$k_phys/$1/\"*) echo 'a drive is mounted there' >&2; no \"$k_p\"; return;; esac; fi; "
        "[ -n \"$k_t\" ] || { k_stay \"$k_p\"; return; }; "
        "n=${2:-$1}; i=1; while :; do if [ ! -e \"$k_t/files/$n\" ] && [ ! -L \"$k_t/files/$n\" ] && [ ! -e \"$k_t/info/$n.trashinfo\" ]; then "
        "k_e=$( (set -C; printf '[Trash Info]\\nPath=%s%s\\nDeletionDate=%s\\n' \"$k_rel\" \"${3:-$1}\" \"$k_now\" > \"$k_t/info/$n.trashinfo\") 2>&1) && break; "
        "case \"$k_e\" in *exist*) ;; *) i=9999; rm -f -- \"$k_t/info/$n.trashinfo\";; esac; fi; "
        "i=$((i+1)); n=\"${2:-$1}.$i\"; [ $i -lt 9999 ] || { printf '%s\\n' \"$k_e\" >&2; no \"$k_p\"; return; }; done; "
        "k_i=\"$k_t/info/$n.trashinfo\"; k_f=\"$k_t/files/$n\"; if [ -n \"$k_copying\" ]; then k_far \"$k_p\" \"$k_f\"; else k_name \"$k_p\" \"$k_f\"; fi; k_r=$?; "
        "case $k_r in 0) printf 'MOVED\\t%s\\t%s\\t%s\\n' \"$n\" \"$k_t\" \"$k_p\"; k_i=;; 2) k_drop; k_stay \"$k_p\";; *) k_drop; no \"$k_p\";; esac; }; "
        "[ -n \"$HOME\" ] && (umask 077; mkdir -p -- \"$k_home/files\" \"$k_home/info\") || exit 1; ")
        .replace(QLatin1String("%1"), copying ? QStringLiteral("1") : QString());
}

// Replace (after trashers()): what is there goes to the Trash of its drive just before the new one gets its name.
//   k_aside PATH THERE WRITTEN   a file, or a folder a file takes the place of; k_unaside puts it back when that fails
//   k_hold FOLDER NAME, k_held   a merge: one item "<folder> (Replaced Files)" in the Trash for what is in both, taken away
//                                again when nothing was
// A drive without a Trash: nothing is replaced, unless that was agreed to (forGood).
QString keepers(bool forGood)
{
    return QStringLiteral(
        "k_good=%1; k_was=; k_h=; k_at=; "
        "trap 'k_unaside; k_clean; k_held; k_late; k_drop; exit 143' TERM INT HUP; "
        "k_go() { [ \"$k_at\" = \"$1\" ] || { k_from \"$1\"; k_at=$1; }; }; "
        "k_none() { [ -n \"$k_good\" ] || { echo 'There is no Trash on that drive, so nothing was replaced.' >&2; return 1; }; }; "
        "k_aside() { { [ -e \"$1\" ] || [ -L \"$1\" ]; } || return 0; k_was=; k_left=; k_go \"${1%/*}/\"; "
        "k_quiet=1; k_trash \"${1##*/}\" \"$2\" \"$3\"; k_quiet=; "
        "if [ -e \"$1\" ] || [ -L \"$1\" ]; then [ -n \"$k_left\" ] && k_none; return; fi; "
        "k_to=$1; k_wasn=$n; k_wasi=\"$k_t/info/$n.trashinfo\"; k_was=$k_f; }; "
        "k_unaside() { [ -n \"$k_was\" ] || return 0; k_free \"$k_to\" 2>/dev/null && mv -T -- \"$k_was\" \"$k_to\" && rm -f -- \"$k_wasi\" && printf 'BACK\\t%s\\t%s\\n' \"$k_wasn\" \"$k_t\"; k_was=; }; "
        "k_hold() { k_h=; k_go \"$1/\"; [ -n \"$k_t\" ] || { k_none; return; }; n=$2; i=1; while :; do "
        "if [ ! -e \"$k_t/files/$n\" ] && [ ! -L \"$k_t/files/$n\" ] && [ ! -e \"$k_t/info/$n.trashinfo\" ]; then "
        "k_e=$( (set -C; printf '[Trash Info]\\nPath=%s%s\\nDeletionDate=%s\\n' \"${k_rel%/}\" \"$(k_enc ' (Replaced Files)')\" \"$k_now\" > \"$k_t/info/$n.trashinfo\") 2>&1) && break; "
        "case \"$k_e\" in *exist*) ;; *) printf '%s\\n' \"$k_e\" >&2; rm -f -- \"$k_t/info/$n.trashinfo\"; return 1;; esac; fi; "
        "i=$((i+1)); n=\"$2.$i\"; [ $i -lt 9999 ] || return 1; done; "
        "mkdir -- \"$k_t/files/$n\" || { rm -f -- \"$k_t/info/$n.trashinfo\"; return 1; }; k_hn=$n; k_hp=\"$1 (Replaced Files)\"; k_ht=$k_t; k_h=\"$k_t/files/$n\"; }; "
        "k_held() { [ -n \"$k_h\" ] || return 0; if [ -n \"$(find \"$k_h\" ! -type d -print -quit)\" ]; then printf 'MOVED\\t%s\\t%s\\t%s\\n' \"$k_hn\" \"$k_ht\" \"$k_hp\"; "
        "else find \"$k_h\" -depth -type d -exec rmdir -- {} +; [ -e \"$k_h\" ] || rm -f -- \"$k_ht/info/$k_hn.trashinfo\"; fi; k_h=; }; ")
        .arg(forGood ? QStringLiteral("1") : QString());
}

QString eachPair(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over, bool forGood, const char* plain, const char* replacing)
{
    QString out = doers();
    if (std::any_of(pairs.cbegin(), pairs.cend(), [&over](const auto& p) { return over.contains(p.second); })) out += trashers(false) + keepers(forGood);
    for (const auto& [from, to] : pairs) {
        const bool replaces = over.contains(to);
        out += QLatin1String(replaces ? replacing : plain) + QLatin1Char(' ') + q(from) + QLatin1Char(' ') + q(to);
        if (replaces) {
            const QString name = to.section(QLatin1Char('/'), -1);
            const TrashNames t(name);
            out += QLatin1Char(' ') + q(t.there) + QLatin1Char(' ') + q(t.written) + QLatin1Char(' ') + q(trashName(name + kReplaced));
        }
        out += QStringLiteral("; ");
    }
    return out + QStringLiteral("exit $s");
}
}  // namespace

QString copyPairsCommand(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over, bool forGood) { return eachPair(pairs, over, forGood, "copy_", "copyOver"); }

QString movePairsCommand(const QList<QPair<QString, QString>>& pairs, const QSet<QString>& over, bool forGood) { return eachPair(pairs, over, forGood, "move_", "moveOver"); }

QString sameDriveCommand(const QStringList& sources, const QString& destFolder)
{
    // (the same device can be there twice, as two mounts: a move between them is a copy)
    return QStringLiteral("d=$(stat -c %d:%m -- %1/ 2>/dev/null); n=1; for p in %2; do [ \"$(stat -c %d:%m -- \"${p%/*}/\" 2>/dev/null)\" = \"$d\" ] || n=0; done; printf 'NEAR\\t%s\\n' $n")
        .arg(q(destFolder), quoted(sources));
}

QString freeRoomCommand(const QString& folder)
{
    return QStringLiteral("df -kP -- %1 2>/dev/null | tail -n 1 | awk '{ printf \"FREE\\t%.0f\\t\", $4 * 1024; for (i = 6; i <= NF; ++i) printf \"%s%s\", (i > 6 ? \" \" : \"\"), $i; print \"\" }'")
        .arg(q(folder));
}

QString roomCommand(const QStringList& sources, const QString& destFolder, bool patient)
{
    const QString all = quoted(sources);
    return (patient ? QStringLiteral("t=; ") : QStringLiteral("t=; command -v timeout >/dev/null 2>&1 && t='timeout 20'; ")) +
           QStringLiteral("printf 'ALL\\t%s\\n' \"$($t du -sc --apparent-size -B1 -- %1 2>/dev/null | tail -n 1 | cut -f1)\"; "
                          "printf 'DISK\\t%s\\n' \"$($t du -sc -B1 -- %1 2>/dev/null | tail -n 1 | cut -f1)\"; ")
               .arg(all) +
           freeRoomCommand(destFolder);
}

Room parseRoom(const QString& output)
{
    Room r;
    const auto number = [](const QString& s) {
        bool ok = false;
        const qint64 n = s.trimmed().toLongLong(&ok);
        return ok ? n : -1;
    };
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        const QString tag = f.value(0);
        if (tag == QLatin1String("NEAR")) r.sameDrive = f.value(1).trimmed() == QLatin1String("1");
        else if (tag == QLatin1String("ALL")) r.bytes = number(f.value(1));
        else if (tag == QLatin1String("DISK")) r.needed = number(f.value(1));
        else if (tag == QLatin1String("FREE")) {
            r.free = number(f.value(1));
            r.mount = f.value(2).trimmed();
        }
    }
    if (r.bytes >= 0 && r.needed > r.bytes) r.needed = r.bytes;   // (many small files: another drive may pack them tighter)
    return r;
}

QString watched(const QString& command, const QString& destFolder, const QStringList& targets)
{
    // Stop ends the whole group: the one that looks goes at once, the command may still take its unfinished copy away.
    const QString look = QStringLiteral("$(du -sc --apparent-size -B1 -- %1 %2/.packrat-* 2>/dev/null | tail -n 1 | cut -f1)").arg(quoted(targets), q(destFolder));
    return QStringLiteral("k_b=") + look + QStringLiteral("; ( while sleep 1; do k_n=") + look +
           QStringLiteral("; printf 'AT\\t%s\\n' $((k_n - k_b)); done ) & k_w=$!; ( ") + command +
           QStringLiteral(" ) & k_c=$!; trap 'kill $k_w 2>/dev/null; wait $k_c; exit 143' TERM INT HUP; wait $k_c; k_s=$?; kill $k_w 2>/dev/null; exit $k_s");
}

qint64 lastAt(const QByteArray& output, qsizetype* from)
{
    const qsizetype end = output.lastIndexOf('\n');
    if (end < *from) return -1;
    qint64 at = -1;
    for (const QByteArray& line : output.mid(*from, end - *from).split('\n'))
        if (line.startsWith("AT\t")) at = line.mid(3).trimmed().toLongLong();
    *from = end + 1;
    return at;
}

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

namespace {
bool isTrashDir(const QString& dir)
{
    static const QRegularExpression known(QStringLiteral("^/.*(/\\.local/share/Trash|/\\.Trash-\\d+|/\\.Trash/\\d+)$|^/\\.Trash-\\d+$|^/\\.Trash/\\d+$"));
    return known.match(dir).hasMatch() && !dir.contains(QLatin1String("/../"));
}
}  // namespace

// As the freedesktop.org Trash spec says: what is on the home folder's drive goes to the home Trash, what is on another
// drive to a Trash at that drive's top (.Trash/<user's number> if the drive has a .Trash for everybody, else
// .Trash-<user's number>, made when it isn't there). Both are only a new name on the same drive: no time, no room, and the
// item is in one of the two places at any moment. An item whose drive has no Trash and gets none stays where it is
// (NOTRASH), unless copying was agreed to: then it is copied whole into the home Trash before the original goes.
QString trashCommand(const QStringList& paths, bool copying)
{
    QString out = doers() + trashers(copying);
    QString folder;
    for (const QString& p : paths) {
        const QString in = parentRemote(p), name = p.section(QLatin1Char('/'), -1);
        if (!p.startsWith(QLatin1Char('/')) || name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..")) continue;
        if (in != folder) out += QStringLiteral("k_from ") + q(folder = in) + QStringLiteral("; ");
        const TrashNames t(name);
        out += QStringLiteral("k_trash ") + q(name) + QLatin1Char(' ') + q(t.there) + QLatin1Char(' ') + q(t.written) + QStringLiteral("; ");
    }
    return out + QStringLiteral("if [ $s = 0 ] && [ -n \"$k_left\" ]; then echo 'There is no Trash on that drive, so nothing was deleted.' >&2; exit %1; fi; exit $s").arg(NoTrash);
}

QString hasTrashCommand(const QString& folder)
{
    return QStringLiteral(
        "k_u=$(id -u); k_a=$(stat -c %d:%m -- %1/); k_top=${k_a#*:}; k_top=${k_top%/}; k_yes=0; "
        "k_mine() { [ -d \"$1\" ] && [ ! -L \"$1\" ] && [ -w \"$1\" ] && { [ -O \"$1\" ] || [ \"$(stat -c %u -- \"$1\")\" = \"$(stat -c %u -- \"$k_top/\")\" ]; }; }; "
        "k_h=\"$HOME/.local/share/Trash/files/\"; [ -d \"$k_h\" ] || k_h=\"$HOME/\"; "
        "if [ \"$k_a\" = \"$(stat -c %d:%m -- \"$k_h\")\" ]; then k_yes=1; "
        "elif [ -k \"$k_top/.Trash\" ] && [ ! -L \"$k_top/.Trash\" ] && [ -w \"$k_top/.Trash\" ]; then k_yes=1; "
        "elif [ -e \"$k_top/.Trash-$k_u\" ] || [ -L \"$k_top/.Trash-$k_u\" ]; then k_mine \"$k_top/.Trash-$k_u\" && k_yes=1; "
        "elif [ -w \"$k_top/\" ]; then k_yes=1; fi; printf 'TRASH\\t%s\\n' $k_yes").arg(q(folder == QLatin1String("/") ? QString() : folder));
}

Trashed parseTrashed(const QString& output)
{
    Trashed t;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        if (line.startsWith(QLatin1String("MOVED\t"))) {
            TrashItem i;
            i.name = line.section(QLatin1Char('\t'), 1, 1);
            i.trashDir = line.section(QLatin1Char('\t'), 2, 2);
            i.originalPath = line.section(QLatin1Char('\t'), 3);
            if (!t.moved.isEmpty() && t.moved.last().name == i.name && t.moved.last().trashDir == i.trashDir) continue;   // (stopped right after it was said)
            t.moved << i;
        } else if (line.startsWith(QLatin1String("BACK\t"))) {   // (Replace: the new one couldn't get its place)
            const QString name = line.section(QLatin1Char('\t'), 1, 1), dir = line.section(QLatin1Char('\t'), 2);
            t.moved.removeIf([&](const TrashItem& i) { return i.name == name && i.trashDir == dir; });
        } else if (line.startsWith(QLatin1String("NOTRASH\t"))) {
            t.stayed << line.section(QLatin1Char('\t'), 2);
            if (t.why.isEmpty()) t.why = line.section(QLatin1Char('\t'), 1, 1);
        }
    }
    return t;
}

QString trashListCommand()
{
    return bins() + QStringLiteral(
        "k_bins | while IFS= read -r t; do k_infos \"$t\" | while IFS= read -r i; do n=${i##*/}; n=${n%.trashinfo}; f=\"$t/files/$n\"; "
        "o=$(sed -n 's/^Path=//p' \"$i\" | head -n 1); d=$(sed -n 's/^DeletionDate=//p' \"$i\" | head -n 1); "
        "if [ -d \"$f\" ] && [ ! -L \"$f\" ]; then k=d; s=$(du -sb -- \"$f\" 2>/dev/null | cut -f1); else k=f; s=$(stat -c %s -- \"$f\" 2>/dev/null); fi; "
        // (the date in the file is in the server's own time zone: as seconds, it is the same moment everywhere)
        "w=$(date -d \"$d\" +%s 2>/dev/null || stat -c %Y -- \"$i\" 2>/dev/null); "
        "printf 'TRASH\\t%s\\t%s\\t%s\\t%s\\t%s\\t%s\\t%s\\n' \"$t\" \"$n\" \"$o\" \"$d\" \"$s\" \"$k\" \"$w\"; done; done");
}

QString mountedInCommand(const QString& folder)
{
    return bins() + QStringLiteral("k_p=$(cd -- %1 && pwd -P) || exit 1; k_p=${k_p%/}; [ -r /proc/self/mounts ] || exit 1; "
                                   "k_mounts | while IFS= read -r m; do case \"${m%/}\" in \"$k_p\"|\"$k_p\"/*) printf 'MOUNT\\t%s\\n' \"$m\";; esac; done").replace(QLatin1String("%1"), q(folder));
}

QString mayNotEmptyCommand(const QString& folder)
{
    return bins() + QStringLiteral("k_p=%1; k_d=$(dirname -- \"$k_p\"); if [ ! -w \"$k_d\" ] || [ ! -x \"$k_d\" ]; then printf 'NO\\t%s\\n' \"$k_d\"; "
                                   "else find \"$k_p\" -type d ! \\( -readable -writable -executable \\) ! -empty -printf 'NO\\t%p\\n' -quit 2>/dev/null; fi; exit 0").replace(QLatin1String("%1"), q(folder));
}

QString parseMayNotEmpty(const QString& output)
{
    for (const QString& line : output.split(QLatin1Char('\n')))
        if (line.startsWith(QLatin1String("NO\t"))) return line.mid(3);
    return {};
}

QString staysPut(const QString& path, const QString& home)
{
    QString p = path;
    while (p.size() > 1 && p.endsWith(QLatin1Char('/'))) p.chop(1);
    if (p == QLatin1String("/")) return QStringLiteral("It is the whole server.");
    if (!home.isEmpty() && home != QLatin1String("/")) {
        if (p == home) return QStringLiteral("It is your own home folder: the key that signs you in is kept in it.");
        if (home.startsWith(p + QLatin1Char('/'))) return QStringLiteral("Your own home folder is in it.");
        if (p == home + QStringLiteral("/.ssh")) return QStringLiteral("The key that signs you in is kept in it.");
    }
    static const QStringList system = {QStringLiteral("bin"), QStringLiteral("boot"), QStringLiteral("dev"), QStringLiteral("etc"), QStringLiteral("home"), QStringLiteral("lib"), QStringLiteral("lib32"),
                                       QStringLiteral("lib64"), QStringLiteral("media"), QStringLiteral("mnt"), QStringLiteral("opt"), QStringLiteral("proc"), QStringLiteral("root"), QStringLiteral("run"),
                                       QStringLiteral("sbin"), QStringLiteral("srv"), QStringLiteral("sys"), QStringLiteral("tmp"), QStringLiteral("usr"), QStringLiteral("var")};
    if (p.count(QLatin1Char('/')) == 1 && system.contains(p.mid(1))) return QStringLiteral("It belongs to the server's system.");
    return {};
}

QStringList parseMountedIn(const QString& output)
{
    QStringList out;
    for (const QString& line : output.split(QLatin1Char('\n')))
        if (line.startsWith(QLatin1String("MOUNT\t"))) out << line.mid(6);
    return out;
}

QString trashCountCommand()
{
    return bins() + QStringLiteral("k_bins | while IFS= read -r t; do k_infos \"$t\"; done | wc -l");
}

QList<TrashItem> parseTrashList(const QString& output)
{
    QList<TrashItem> out;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.value(0) != QLatin1String("TRASH") || f.size() != 8) continue;   // (a name with a tab in it: never taken for another item)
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
    QString out = doers() + QStringLiteral("back() { if [ ! -e \"$2\" ] && [ ! -L \"$2\" ]; then echo 'not in the Trash any more' >&2; no \"$1\"; "
                                           "elif ! k_free \"$1\"; then printf 'EXISTS\\t%s\\n' \"$1\"; s=1; "
                                           "else mkdir -p -- \"${1%/*}/\" && k_move \"$2\" \"$1\" '' && rm -f -- \"$3\" || no \"$1\"; fi; }; ");
    for (const TrashItem& t : items)
        out += QStringLiteral("back %1 %2 %3; ").arg(q(t.originalPath), q(t.trashDir + QStringLiteral("/files/") + t.name),
                                                     q(t.trashDir + QStringLiteral("/info/") + t.name + QStringLiteral(".trashinfo")));
    return out + QStringLiteral("exit $s");
}

QString restoreBesideCommand(const QList<TrashItem>& items)
{
    QString out = doers() + QStringLiteral("beside() { k_from=$1; k_in=$2; k_info=$3; shift 3; "
                                           "if [ ! -e \"$k_in\" ] && [ ! -L \"$k_in\" ]; then echo 'not in the Trash any more' >&2; no \"$k_from\"; return; fi; "
                                           "for k_as; do if [ ! -e \"$k_as\" ] && [ ! -L \"$k_as\" ]; then "
                                           "if mkdir -p -- \"${k_as%/*}/\" && k_move \"$k_in\" \"$k_as\" ''; then rm -f -- \"$k_info\"; printf 'AS\\t%s\\t%s\\n' \"$k_from\" \"$k_as\"; "
                                           "else no \"$k_from\"; fi; return; fi; done; "
                                           "echo 'all the names for it are taken there' >&2; no \"$k_from\"; }; ");
    for (const TrashItem& t : items) {
        const QString folder = parentRemote(t.originalPath), name = t.originalPath.section(QLatin1Char('/'), -1);
        const QString first = freeName(name, {}, t.isDir, true);                     // "Film (Copy).mkv"
        QStringList names;
        for (int i = 1; i <= 20; ++i) {
            QString as = first;
            const qsizetype at = as.lastIndexOf(QLatin1String("(Copy)"));
            as.replace(at, 6, i == 1 ? QStringLiteral("(from the Trash)") : QStringLiteral("(from the Trash %1)").arg(i));
            names << q(joinRemote(folder, as));
        }
        out += QStringLiteral("beside %1 %2 %3 %4; ").arg(q(t.originalPath), q(t.trashDir + QStringLiteral("/files/") + t.name),
                                                         q(t.trashDir + QStringLiteral("/info/") + t.name + QStringLiteral(".trashinfo")), names.join(QLatin1Char(' ')));
    }
    return out + QStringLiteral("exit $s");
}

QString deleteFromTrashCommand(const QList<TrashItem>& items)
{
    // --one-file-system: a drive mounted inside a folder of the Trash isn't emptied with it.
    QString out;
    for (const TrashItem& t : items) {
        // Only ever inside a Trash folder's files/ and info/.
        if (!isTrashDir(t.trashDir) || t.name.isEmpty() || t.name.contains(QLatin1Char('/')) || t.name == QLatin1String("..") || t.name == QLatin1String(".")) continue;
        out += QStringLiteral("gone %1 %2; ").arg(q(t.trashDir + QStringLiteral("/files/") + t.name), q(t.trashDir + QStringLiteral("/info/") + t.name + QStringLiteral(".trashinfo")));
    }
    if (out.isEmpty()) return QStringLiteral("true");
    return QStringLiteral("s=0; k_one=; rm -f --one-file-system 2>/dev/null && k_one=--one-file-system; "
                          "gone() { { rm -rf $k_one -- \"$1\" && rm -f -- \"$2\"; } || { printf 'FAIL\\t%s\\n' \"$1\"; s=1; }; }; ") + out + QStringLiteral("exit $s");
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

QString rightsNowCommand(const QStringList& paths, bool recursive)
{
    return QStringLiteral("find %1%2 ! -type l -printf '%m\\t%U:%G\\t%p\\0' | head -z -n %3")
        .arg(quoted(paths), recursive ? QString() : QStringLiteral(" -maxdepth 0")).arg(kRightsKept + 1);
}

QString rightsBackCommand(const QByteArray& now)
{
    // (chown first: it takes some rights away by itself)
    QMap<QString, QStringList> owner, mode;
    int n = 0;
    for (const QByteArray& one : now.split('\0')) {
        const QStringList f = QString::fromUtf8(one).split(QLatin1Char('\t'));
        if (f.size() < 3) continue;
        const QString path = f.mid(2).join(QLatin1Char('\t'));
        if (path.contains(QChar::ReplacementCharacter)) return {};   // (a name that can't be said back)
        mode[f.at(0)] << path;
        owner[f.at(1)] << path;
        ++n;
    }
    if (n == 0 || n > kRightsKept) return {};
    QString out = QStringLiteral("s=0; ");
    const auto each = [&out](const QMap<QString, QStringList>& sorted, const QString& command) {
        for (auto it = sorted.cbegin(); it != sorted.cend(); ++it)
            for (qsizetype at = 0; at < it->size(); at += 200) out += command.arg(q(it.key()), quoted(it->mid(at, 200)));
    };
    // (only who has another owner now: giving a file to its own owner isn't allowed everywhere)
    each(owner, QStringLiteral("for p in %2; do [ \"$(stat -c %u:%g -- \"$p\")\" = %1 ] || chown -- %1 \"$p\" || s=1; done; "));
    each(mode, QStringLiteral("chmod -- %1 %2 || s=1; "));
    return out + QStringLiteral("exit $s");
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

QStringList searchPatterns(const QString& text)
{
    QStringList out;
    QString word;
    bool quotes = false;
    const auto take = [&] {
        if (word.isEmpty()) return;
        out << (word.contains(QLatin1Char('*')) || word.contains(QLatin1Char('?')) ? word : QLatin1Char('*') + word + QLatin1Char('*'));
        word.clear();
    };
    for (const QChar c : text) {
        if (c == QLatin1Char('"')) quotes = !quotes;
        else if (c.isSpace() && !quotes) take();
        else word += c;
    }
    take();
    return out;
}

// One pattern against a name, both in small letters: * is any letters, ? is one.
static bool matches(QStringView p, QStringView n)
{
    qsizetype i = 0, j = 0, star = -1, back = 0;
    while (j < n.size()) {
        if (i < p.size() && p.at(i) == QLatin1Char('*')) {
            star = i++;
            back = j;
        } else if (i < p.size() && (p.at(i) == QLatin1Char('?') || p.at(i) == n.at(j))) {
            ++i;
            ++j;
        } else if (star >= 0) {
            i = star + 1;
            j = ++back;
        } else {
            return false;
        }
    }
    while (i < p.size() && p.at(i) == QLatin1Char('*')) ++i;
    return i == p.size();
}

bool matchesAll(const QStringList& patterns, const QString& name)
{
    const QString n = name.toLower();
    for (const QString& p : patterns)
        if (!matches(p.toLower(), n)) return false;
    return true;
}

QList<QPair<int, int>> foundIn(const QStringList& patterns, const QString& name)
{
    QList<QPair<int, int>> out;
    for (const QString& p : patterns)
        for (const QString& part : p.split(QRegularExpression(QStringLiteral("[*?]")), Qt::SkipEmptyParts))
            if (const qsizetype at = name.indexOf(part, 0, Qt::CaseInsensitive); at >= 0) out << qMakePair(int(at), int(part.size()));
    return out;
}

QString searchCommand(const QString& folder, const QString& text, bool hidden, int limit)
{
    // [ and \ are only letters here.
    static const QRegularExpression glob(QStringLiteral("([\\[\\]\\\\])"));
    QString pattern;
    for (QString p : searchPatterns(text)) pattern += QStringLiteral("-iname ") + q(p.replace(glob, QStringLiteral("\\\\1"))) + QLatin1Char(' ');
    const QString skipHidden = hidden ? QString() : QStringLiteral("-name '.*' -prune -o ");
    // One line each: a name with a line break in it would look like two items, so it's left out.
    return QStringLiteral("cd -- %1 && find . -mindepth 1 %2! -path %5 %3-printf '%y\\t%s\\t%T@\\t%P\\n' 2>/dev/null | head -n %4")
        .arg(q(folder), skipHidden, pattern, QString::number(limit), q(QStringLiteral("*\n*")));   // together: a name may hold "%4"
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

// ---- Reasons ----

QString plainWhy(const QString& raw)
{
    static const QRegularExpression taken(QStringLiteral("something named (.+) is there now")), user(QStringLiteral("invalid (user|group): .([^:\u2018\u2019']+)"));
    if (const auto m = taken.match(raw); m.hasMatch()) return QStringLiteral("There is already something named %1 there.").arg(m.captured(1));
    if (const auto m = user.match(raw); m.hasMatch()) return QStringLiteral("There is no %1 %2 on this server.").arg(m.captured(1), m.captured(2));
    const std::pair<const char*, const char*> known[] = {
        {"nothing can be taken out of", "This user may not take anything out of that folder."},
        {"not in the Trash any more", "It isn't in the Trash any more."},
        {"no Trash on that drive", "That drive has no Trash, and none could be made there."},
        {"a drive is mounted there", "A drive of the server is in there, and that can't go to the Trash."},
        {"Permission denied", "This user has no right to do that on the server."},
        {"Operation not permitted", "Only root may do that on the server: run it with sudo in the Console."},
        {"No space left", "The drive is full."},
        {"Read-only file system", "The drive can only be read."},
        {"No such file", "It isn't there any more."},
        {"File name too long", "The name is too long."},
        {"Directory not empty", "The folder isn't empty."},
        {"cannot overwrite existing file", "There is already something with that name."},
        {"cannot create", "It couldn't be made there."},
    };
    for (const auto& [has, say] : known)
        if (raw.contains(QLatin1String(has), Qt::CaseInsensitive)) return QString::fromLatin1(say);
    return raw;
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

qint64 freeSpace(SshSession& s, QString folder, QString* drive)
{
    while (folder.size() > 1 && !s.stat(folder, nullptr, nullptr)) folder = parentRemote(folder);
    QByteArray said, bad;
    int code = -1;
    QString why;
    qint64 free = -1, all = -1;
    if (!s.look(freeSpaceCommand(folder), &said, &bad, &code, &why)) return -1;
    if (!parseFreeSpace(QString::fromUtf8(said), &free, &all)) return -1;
    if (drive) *drive = QString::fromUtf8(said).simplified().section(QLatin1Char(' '), 5);
    return free;
}

}  // namespace core::remote
