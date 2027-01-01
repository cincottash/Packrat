#include "Convert.h"

#include "Format.h"
#include "Ssh.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace core::convert {

namespace {

QString q(const char* s) { return QString::fromLatin1(s); }
QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }
QString folderOf(const QString& path) { return path.left(qMax(qsizetype(0), path.lastIndexOf(QLatin1Char('/')))); }
QString baseOf(const QString& name)
{
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    return dot > 0 && name.size() - dot <= 6 ? name.left(dot) : name;
}
QString quoted(const QStringList& l)
{
    QStringList out;
    for (const QString& s : l) out << shellQuote(s);
    return out.join(QLatin1Char(' '));
}

// The folder of all conversions, for every command here.
const QLatin1String kPlace("LC_ALL=C; export LC_ALL; b=\"${XDG_CACHE_HOME:-$HOME/.cache}/packrat/convert\"; ");
const QLatin1String kHalf(".packrat-convert");

// ---- how ffmpeg is started ----
struct Start {
    Load load = Load::Whole;
    bool gently = true;                       // everything else on the server goes first
    bool writes = false;                      // into the film's folder
    QString label;                            // by which its container is found
};
// "in" and "out" for ffmpeg: a file by its name, whatever signs are in it.
QString inside(const Host& h, const QString& path) { return q("file:") + (h.tool.kind == Tool::Image ? q("/work/") + nameOf(path) : path); }

// The command up to the program's own words. The image of Jellyfin is started once more, as a container of its own: without
// a network, with nothing in it but the film's folder, and gone when it ends. Nothing is ever downloaded for it.
QString program(const Host& h, const QString& name, const QString& folder, const Start& s)
{
    const Tool& t = h.tool;
    const int n = threads(s.load, h.cores);
    if (t.kind == Tool::Image) {
        QString mount = QStringLiteral("type=bind,\"source=%1\",target=/work").arg(QString(folder.isEmpty() ? q("/") : folder).replace(QLatin1Char('"'), q("\"\"")));
        if (!s.writes) mount += q(",readonly");
        QString c = t.docker + q(" run --rm --pull=never --network none --log-driver none --security-opt label=disable");
        if (!s.label.isEmpty()) c += q(" --label packrat=") + s.label;
        if (s.load != Load::Whole) c += QStringLiteral(" --cpus %1").arg(n);
        if (s.gently) c += q(" --cpu-shares 64");
        c += QStringLiteral(" -u %1").arg(h.rootless ? q("0:0") : QStringLiteral("%1:%2").arg(h.user).arg(h.group));
        return c + q(" -w /work --mount ") + shellQuote(mount) + q(" --entrypoint ") + shellQuote(t.folder + QLatin1Char('/') + name) + QLatin1Char(' ') + shellQuote(t.image);
    }
    QString c;
    if (s.gently) c += q("nice -n 19 ");
    if (s.load != Load::Whole && h.pins && h.cpus.size() > n) {
        QStringList l;
        for (const int i : h.cpus.last(n)) l << QString::number(i);
        c += q("taskset -c ") + l.join(QLatin1Char(',')) + QLatin1Char(' ');
    }
    return c + shellQuote(t.folder + QLatin1Char('/') + name);
}

// ---- words ----
QString codecOf(const Stream& s, const QString& container)
{
    const QString c = s.codec.toLower();
    if (c == QLatin1String("mpeg4") && container.contains(QLatin1String("avi"))) return q("Xvid");
    return jelly::codecName(c);
}
bool isHdr(const Stream& s) { return s.transfer == QLatin1String("smpte2084") || s.transfer == QLatin1String("arib-std-b67"); }
QString videoWords(const Stream& s, const QString& container)
{
    QString t = codecOf(s, container);
    if (s.bits > 8) t += QStringLiteral(" %1-bit").arg(s.bits);
    if (s.dolby >= 0) t += q(", Dolby Vision");
    else if (isHdr(s)) t += q(", HDR");
    return t;
}
QString channelWords(int n) { return n == 8 ? q("7.1") : n == 6 ? q("5.1") : n == 2 ? q("Stereo") : n == 1 ? q("Mono") : n > 0 ? QStringLiteral("%1 Channels").arg(n) : QString(); }
QString soundWords(const QString& codec, int channels) { return QStringList{codec, channelWords(channels)}.filter(QRegularExpression(q("."))).join(q(", ")); }
// Two of them, and how many more there are.
QString few(QStringList l)
{
    l.removeDuplicates();
    return l.size() <= 2 ? l.join(QStringLiteral("  ·  ")) : QStringLiteral("%1 and %2 more").arg(l.first()).arg(l.size() - 1);
}

jelly::Stream asJelly(const Stream& s)
{
    jelly::Stream j;
    j.codec = s.codec;
    j.bits = s.bits;
    j.range = s.dolby >= 0 ? q("DOVI") : s.transfer == QLatin1String("smpte2084") ? q("HDR10") : s.transfer == QLatin1String("arib-std-b67") ? q("HLG") : q("SDR");
    return j;
}
bool playsVideo(const Stream& s)
{
    return check::playsVideo(asJelly(s)) && (s.pixels.isEmpty() || s.pixels == QLatin1String("yuv420p") || s.pixels == QLatin1String("yuvj420p"));
}
bool isText(const QString& codec)
{
    static const QSet<QString> all{q("subrip"), q("srt"), q("mov_text"), q("webvtt"), q("text"), q("ass"), q("ssa")};
    return all.contains(codec);
}

// ---- sizes ----
// What the new picture may take, in bits a second: as much as the old one needs in H.264 for the same look, and no more
// than is any use at its size.
double wanted(const Stream& v, double now)
{
    const qint64 area = qint64(v.width) * v.height;
    double most = area <= 720 * 576 ? 3e6 : area <= 1280 * 720 ? 6e6 : area <= 1920 * 1088 ? 12e6 : area <= 2560 * 1440 ? 20e6 : 40e6;
    if (v.fps > 40) most *= 1.5;
    static const QHash<QString, double> more{{q("hevc"), 1.6}, {q("av1"), 1.8}, {q("vp9"), 1.5}, {q("mpeg2video"), 0.7}, {q("mpeg1video"), 0.7}, {q("mpeg4"), 1.1}, {q("msmpeg4v3"), 1.1},
                                             {q("msmpeg4v2"), 1.1}, {q("wmv3"), 1.1}, {q("vc1"), 1.1}};
    return now <= 0 ? most / 2 : qBound(3e5, now * more.value(v.codec, 1.0), most);
}

constexpr int kSoundMono = 96, kSoundStereo = 192, kSoundMore = 384;    // kbit/s
int soundRate(int channels) { return channels == 1 ? kSoundMono : channels > 2 ? kSoundMore : kSoundStereo; }

// ---- the program that converts one film ----
// It is told what to do by the lines put in front of it (jobText). Its states: waiting, converting, checking, ready,
// exchanging, and then done, failed or stopped. "half" is the only file of the library that it ever deletes.
const QLatin1String kJob(R"SH(
LC_ALL=C; export LC_ALL; umask 022
cd -- "$here" || exit 1
say() { printf '%s\n' "$*" > state.new && mv -f -- state.new state; }
is() { s=$(cat state 2>/dev/null); s=${s%% *}; [ "$s" = "$1" ]; }
left() { [ ! -e stop ] || { rm -f -- "$half"; say stopped; exit 0; }; }
fail() { left; rm -f -- "$half"; say "failed $*"; exit 0; }
same() { { [ -f "$old" ] && [ ! -L "$old" ] && [ "$(stat -c '%s %Y %d:%i' -- "$old" 2>/dev/null)" = "$was" ]; } || fail changed; }
room() { k=$(df -P -k -- "${old%/*}/" 2>/dev/null | awk 'END { print $4 }'); echo $(( ${k:-0} * 1024 )); }
# its own ffmpeg, here or in its container: the half file's name is among its words, or its label says so
mine() {
	if [ -n "$image" ]; then $docker ps -q --filter "label=packrat=$id" 2>/dev/null
	else for p in /proc/[0-9]*; do case "$(cat "$p/comm" 2>/dev/null)" in ffmpeg|ffprobe) ! tr '\0' ' ' 2>/dev/null < "$p/cmdline" | grep -qF -- "$id" || printf '%s\n' "${p#/proc/}";; esac; done; fi
}
tell() { m=$(mine); [ -n "$m" ] || return 1; if [ -n "$image" ]; then $docker $1 $m >/dev/null 2>&1; else kill -$2 $m 2>/dev/null; fi; }

case "$1" in
pause) is converting && tell pause STOP && : > paused; exit;;
resume) tell unpause CONT; rm -f -- paused; exit;;
stop) : > stop; [ ! -e paused ] || { tell unpause CONT; rm -f -- paused; }; tell kill KILL
	# (its ffmpeg may only just be starting: again and again until nobody works on it any more)
	exec 7>>lock; n=0; until flock -w 2 7; do n=$((n+1)); [ $n -lt 12 ] || exit 1; tell kill KILL; done
	for w in waiting converting checking ready; do ! is $w || { rm -f -- "$half"; say stopped; }; done
	is exchanging || exit 0;;
*) exec 7>>lock; flock -n 7 || exit 0;;
esac

# Is the film open in Jellyfin? 0: yes, 1: no, 2: that can't be told from here.
used() {
	i=${was##* }; seen=; dark=
	for p in /proc/[0-9]*; do
		read -r c 2>/dev/null < "$p/comm" || continue
		case "$c" in jellyfin|ffmpeg) ;; *) continue;; esac
		[ "$c" = ffmpeg ] || seen=1
		if [ -r "$p/fd" ]; then ! stat -L -c %d:%i -- "$p"/fd/* 2>/dev/null | grep -qxF -- "$i" || return 0
		else u=$(stat -c %u -- "$p" 2>/dev/null); case " $dark " in *" $u "*) ;; *) dark="$dark $u";; esac; fi
	done
	[ -n "$seen" ] || return 2
	for u in $dark; do
		[ -n "$jelly" ] || return 2
		f=$($docker exec -u "$u" "$jelly" sh -c 'stat -L -c %d:%i /proc/[0-9]*/fd/* 2>/dev/null' 2>/dev/null)
		[ -n "$f" ] || return 2
		! printf '%s\n' "$f" | grep -qxF -- "$i" || return 0
	done
	return 1
}

# The old file to the Trash, its name to the new one. Whatever stops it in between: the next start carries it on.
exchange() {
	say exchanging
	# (again, after the server went down in here: the old one can be in the Trash already, without the line that says so)
	if ! grep -q '^MOVED' trash 2>/dev/null && { [ "$1" != again ] || [ -e "$old" ] || [ ! -f "$half" ]; }; then
		same
		[ "$new" = "$old" ] || { [ ! -e "$new" ] && [ ! -L "$new" ]; } || fail taken
		chgrp --reference="$old" -- "$half" 2>/dev/null; chmod --reference="$old" -- "$half" 2>/dev/null
		sh trash.sh > trash 2> trash.err
	fi
	m=$(grep '^MOVED' trash | head -n 1)
	# (without that line but gone all the same, as when this drive is full: the new one stays, whatever is known of the old)
	[ -n "$m" ] || [ -e "$old" ] || [ ! -f "$half" ] || { [ ! -e "$new" ] && mv -n -T -- "$half" "$new" 2>> trash.err; [ -e "$half" ] || { say done "$(stat -c %s -- "$new")" "$(date +%s)"; exit 0; }; say "failed trashed"; exit 0; }
	[ -n "$m" ] || fail trash
	[ ! -e "$half" ] || mv -n -T -- "$half" "$new" 2>> trash.err
	if [ -e "$half" ] || [ ! -f "$new" ]; then
		n=$(printf '%s' "$m" | cut -f 2); t=$(printf '%s' "$m" | cut -f 3)
		if [ ! -e "$old" ] && mv -n -T -- "$t/files/$n" "$old" 2>> trash.err && [ -e "$old" ]; then rm -f -- "$t/info/$n.trashinfo"; fail name; fi
		say "failed trashed"; exit 0
	fi
	say done "$(stat -c %s -- "$new")" "$(date +%s)"
}

# Checked and ready: Packrat says when nobody watches the film. Without a word from it, it looks for itself, and where that
# can't be told, it waits for Packrat.
ready() {
	n=0; none=0
	while [ ! -e go ]; do
		left
		if [ -e hold ] && [ -n "$(find hold -mmin -3 2>/dev/null)" ]; then n=0; none=0
		elif [ $n -ge 30 ] && [ $((n % 15)) = 0 ]; then
			used; case $? in 1) none=$((none+1)); [ $none -lt 3 ] || break;; 2) none=0; say ready blind;; *) none=0; say ready;; esac
		fi
		n=$((n+1)); sleep 2
	done
	exchange
}

if is converting || is checking; then            # whoever worked on it is gone: the server was restarted
	tell kill KILL; left; fail restart
fi
if is ready || is exchanging; then
	if is ready; then ( exec 9>&-; ready ) > /dev/null 2>&1 < /dev/null & else exchange again; fi
	exit 0
fi
is waiting || exit 0

left; same
[ "$new" = "$old" ] || { [ ! -e "$new" ] && [ ! -L "$new" ]; } || fail taken
r=$(room); [ "$r" -ge "$need" ] || fail "room $r"
say converting
( conv ) > out 2> err < /dev/null; c=$?
rm -f -- paused
left
if [ $c != 0 ]; then
	r=$(room); if [ "$r" -lt 2000000 ] || grep -q 'No space left' err; then fail full; fi
	fail ffmpeg $c
fi
say checking
l=$( ( fp -v error -show_entries stream=codec_type:format=duration -of compact "$out" ) 2>> err < /dev/null )
v=$(printf '%s\n' "$l" | grep -c 'codec_type=video'); a=$(printf '%s\n' "$l" | grep -c 'codec_type=audio'); u=$(printf '%s\n' "$l" | grep -c 'codec_type=subtitle')
[ "$v $a $u" = "$want" ] || fail "tracks $v $a $u"
t=$(printf '%s\n' "$l" | sed -n 's/^format|duration=\([0-9.]*\).*/\1/p' | head -n 1)
awk -v a="$secs" -v b="${t:-0}" 'BEGIN { m = a * 0.005; if (m < 3) m = 3; exit !(a - b <= m) }' || fail "short ${t:-0}"
left
# all of it read once, to its end
e=$( ( ff -nostdin -hide_banner -nostats -v error -i "$out" -map 0:v -map '0:a?' -map '0:s?' -c copy -f null - ) 2>&1 < /dev/null ); c=$?
# (not Docker's words about the server, and not those about where nothing is written to: "times aren't in order")
e=$(printf '%s\n' "$e" | grep -v -e '^WARNING: ' -e '^\[null @' -e '^\[out#' -e 'Last message repeated')
if [ $c != 0 ] || [ -n "$e" ]; then left; printf '%s\n' "$e" | head -c 2000 >> err; fail broken; fi
# and pictures come out of it in the middle and at the end, where the old one has some
shows() { f=$1; shift; ( ff -nostdin -hide_banner -nostats -v quiet "$@" -i "$f" -map 0:v:0 -t 4 -progress pipe:1 -f null - ) 2>/dev/null < /dev/null | sed -n 's/^frame= *//p' | tail -n 1; }
for w in "-ss $half_way" "-sseof -8"; do
	x=$(shows "$out" $w)
	if [ "${x:-0}" -lt 1 ]; then x=$(shows "$in" $w); left; [ "${x:-0}" -lt 1 ] || fail "short picture"; fi
done
left
sync -- "$half" 2>/dev/null
same
say ready
( exec 9>&-; ready ) > /dev/null 2>&1 < /dev/null &
exit 0
)SH");

// Sees to all of them, one after the other. A second one waits until the first has nothing left to do, so none is forgotten
// that comes while the first one ends; a third isn't needed.
const QLatin1String kRun(R"SH(LC_ALL=C; export LC_ALL; trap '' HUP
cd -- "$(dirname -- "$0")" || exit 1
exec 8>>spare; flock -n 8 || exit 0
exec 9>>lock; flock 9; exec 8>&-
for j in */job.sh; do
	[ -f "$j" ] || continue
	read -r s 2>/dev/null < "${j%/*}/state" || continue
	case "${s%% *}" in converting|checking|ready|exchanging) sh "$j";; esac
done
while :; do
	next=
	for j in */job.sh; do
		[ -f "$j" ] || continue
		read -r s 2>/dev/null < "${j%/*}/state" || continue
		[ "${s%% *}" != waiting ] || { next=${j%/*}; break; }
	done
	[ -n "$next" ] || break
	sh "$next/job.sh"
	read -r s < "$next/state"
	[ "${s%% *}" != waiting ] || { sleep 1; read -r s < "$next/state"; }
	[ "${s%% *}" != waiting ] || echo 'failed start' > "$next/state"
done
)SH");

const QLatin1String kStart("setsid sh \"$b/run.sh\" </dev/null >/dev/null 2>&1 & ");

bool isId(const QString& id)
{
    static const QRegularExpression re(q("^\\d{14}-\\d{3}$"));
    return re.match(id).hasMatch();
}
// One of the job's own words ("stop"), where the job is.
QString toJob(const QString& id, const QString& word)
{
    if (!isId(id)) return q("false");
    return kPlace + QStringLiteral("cd -- \"$b/%1\" && sh job.sh %2").arg(id, word);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// What there is on the server

QString hostCommand()
{
    // k_can: what an ffmpeg can do. Whoever may use Docker only with sudo is asked for no password.
    return QStringLiteral(
        "LC_ALL=C; export LC_ALL; printf 'USER\\t%s\\t%s\\n' \"$(id -u)\" \"$(id -g)\"; "
        "printf 'CORES\\t%s\\t%s\\n' \"$(nproc 2>/dev/null || grep -c ^processor /proc/cpuinfo)\" \"$(sed -n 's/^Cpus_allowed_list:[^0-9]*//p' /proc/self/status 2>/dev/null)\"; "
        "for t in setsid flock stat awk mv; do command -v $t >/dev/null 2>&1 || printf 'LACKS\\t%s\\n' $t; done; command -v taskset >/dev/null 2>&1 && echo PINS; "
        "for t in apt-get dnf pacman zypper apk; do command -v $t >/dev/null 2>&1 && printf 'PACKAGES\\t%s\\n' $t; done; "
        "k_all='\"$1\" -hide_banner -encoders && \"$1\" -hide_banner -filters; \"$1\" -hide_banner -h long'; "
        "k_can() { k_e=$(\"$@\" 2>/dev/null </dev/null); case \"$k_e\" in *' libx264 '*) k_x=1;; *'Encoders:'*) k_x=0;; *) return 1;; esac; "
        "case \"$k_e\" in *' tonemapx '*) k_t=tonemapx;; *' zscale '*) k_t=zscale;; *) k_t=-;; esac; case \"$k_e\" in *-stats_period*) k_p=1;; *) k_p=0;; esac; }; "
        "k_own() { [ -x \"$1/ffmpeg\" ] && [ -x \"$1/ffprobe\" ] && k_can sh -c \"$k_all\" x \"$1/ffmpeg\" && printf 'OWN\\t%s\\t%s\\t%s\\t%s\\n' \"$1\" $k_x $k_t $k_p; }; "
        "k_own /usr/lib/jellyfin-ffmpeg; "
        "if command -v docker >/dev/null 2>&1; then k_d=docker; k_l=$($k_d ps -a --no-trunc --format '{{.ID}}|{{.Names}}|{{.Image}}|{{.State}}' 2>/dev/null) || "
        "{ k_d='sudo -n docker'; k_l=$($k_d ps -a --no-trunc --format '{{.ID}}|{{.Names}}|{{.Image}}|{{.State}}' 2>/dev/null); }; "
        "[ -z \"$k_l\" ] || case \"$($k_d info -f '{{.SecurityOptions}}' 2>/dev/null)\" in *rootless*) echo ROOTLESS;; esac; "
        // those that run first
        "for k_w in running ''; do k_o=$(printf '%s\\n' \"$k_l\" | grep -i jellyfin | grep -F \"|$k_w\" | while IFS='|' read -r k_i k_n k_m k_s; do "
        "k_g=$($k_d inspect -f '{{.Image}}' \"$k_i\" 2>/dev/null </dev/null) || continue; "
        "k_can $k_d run --rm --pull=never --network none --log-driver none --entrypoint sh \"$k_g\" -c \"$k_all\" x /usr/lib/jellyfin-ffmpeg/ffmpeg || continue; "
        "printf 'IMAGE\\t%s\\t%s\\t%s\\t%s\\t%s\\t%s\\t%s\\n' \"$k_d\" \"$k_g\" \"$k_n\" \"$k_s\" $k_x $k_t $k_p; break; done); [ -z \"$k_o\" ] || { printf '%s\\n' \"$k_o\"; break; }; done; fi; "
        "k_f=$(command -v ffmpeg) && k_own \"$(dirname -- \"$k_f\")\"; echo END");
}

Host parseHost(const QByteArray& output, const QString& server)
{
    Host h;
    QStringList lacks;
    QList<Tool> tools;
    const auto can = [](Tool& t, const QStringList& f, int from) {
        t.h264 = f.value(from) == QLatin1String("1");
        t.tone = f.value(from + 1) == QLatin1String("-") ? QString() : f.value(from + 1);
        t.often = f.value(from + 2) == QLatin1String("1");
    };
    for (const QString& line : QString::fromUtf8(output).split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char('\t'));
        const QString& w = f.first();
        if (w == QLatin1String("USER")) {
            h.user = f.value(1).toInt();
            h.group = f.value(2).toInt();
        } else if (w == QLatin1String("CORES")) {
            h.cores = qMax(1, f.value(1).toInt());
            for (const QString& part : f.value(2).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const int from = part.section(QLatin1Char('-'), 0, 0).toInt(), to = part.contains(QLatin1Char('-')) ? part.section(QLatin1Char('-'), 1).toInt() : from;
                for (int i = from; i <= to && h.cpus.size() < 4096; ++i) h.cpus << i;
            }
        } else if (w == QLatin1String("LACKS")) {
            lacks << f.value(1);
        } else if (w == QLatin1String("PINS")) {
            h.pins = true;
        } else if (w == QLatin1String("ROOTLESS")) {
            h.rootless = true;
        } else if (w == QLatin1String("PACKAGES") && h.packages.isEmpty()) {
            h.packages = f.value(1);
        } else if (w == QLatin1String("OWN") && f.size() >= 5) {
            Tool t;
            t.kind = Tool::Own;
            t.folder = f.at(1);
            can(t, f, 2);
            tools << t;
        } else if (w == QLatin1String("IMAGE") && f.size() >= 8) {
            Tool t;
            t.kind = Tool::Image;
            t.folder = q("/usr/lib/jellyfin-ffmpeg");
            t.docker = f.at(1);
            t.image = f.at(2);
            t.container = f.at(4) == QLatin1String("running") ? f.at(3) : QString();
            can(t, f, 5);
            tools << t;
        } else if (w == QLatin1String("END")) {
            h.ok = true;
        }
    }
    // (in the order they were looked for: Jellyfin's own, the one in its container, any other)
    for (const Tool& t : std::as_const(tools))
        if (h.tool.kind == Tool::None && t.h264) h.tool = t;
    for (const Tool& t : std::as_const(tools))
        if (h.tool.kind == Tool::Own && t.kind == Tool::Image) h.tool.container = t.container, h.tool.docker = t.docker;   // (to see whether the film is open there)
    if (!h.ok) return h;
    if (!lacks.isEmpty()) {
        h.problem = QStringLiteral("%1 lacks %2, which Packrat needs to convert something there.").arg(server, lacks.join(q(" and ")));
    } else if (h.tool.kind == Tool::None) {
        h.problem = tools.isEmpty() ? QStringLiteral("%1 has no ffmpeg, the program that converts films. Jellyfin brings its own along, but it wasn't found there either. Packrat doesn't install anything automatically.").arg(server)
                                    : QStringLiteral("The ffmpeg on %1 can't make H.264, the kind of video that every device plays. Another one is needed, and Packrat doesn't install anything automatically.").arg(server);
        const QString p = h.packages;
        if (tools.isEmpty())
            h.advice = p == QLatin1String("apt-get") ? q("sudo apt install ffmpeg") : p == QLatin1String("dnf") ? q("sudo dnf install ffmpeg") : p == QLatin1String("pacman") ? q("sudo pacman -S ffmpeg")
                       : p == QLatin1String("zypper") ? q("sudo zypper install ffmpeg") : p == QLatin1String("apk") ? q("sudo apk add ffmpeg") : QString();
    }
    return h;
}

// ---------------------------------------------------------------------------------------------------------------
// The file

QString probeCommand(const Host& h, const QString& path)
{
    const QString folder = folderOf(path), base = folder + QLatin1Char('/') + baseOf(nameOf(path));
    return QStringLiteral("LC_ALL=C; export LC_ALL; f=%1; if [ -f \"$f\" ] && [ ! -L \"$f\" ]; then printf 'FILE\\t%s\\n' \"$(stat -c '%s %Y %d:%i' -- \"$f\")\"; fi; "
                          "[ ! -w %2 ] || [ ! -x %2 ] || echo WRITABLE; printf 'ROOM\\t%s\\n' \"$(df -P -k -- %2 2>/dev/null | awk 'END { print $4 }')\"; "
                          "for e in mp4 mkv; do g=%3.$e; if [ -e \"$g\" ] || [ -L \"$g\" ]; then printf 'TAKEN\\t%s\\n' $e; fi; done; "
                          "k_probe() { %4 -v error -print_format json \"$@\" %5 </dev/null; }; echo ABOUT; k_probe -show_format -show_streams 2>/dev/null || { echo; echo ERROR; k_probe 2>&1 >/dev/null; }; echo; echo END")
        .arg(shellQuote(path), shellQuote(folder + QLatin1Char('/')), shellQuote(base), program(h, q("ffprobe"), folder, {.gently = false}), shellQuote(inside(h, path)));
}

Probe parseProbe(const QByteArray& output)
{
    Probe p;
    const qsizetype at = output.indexOf("ABOUT\n");
    for (const QString& line : QString::fromUtf8(output.left(qMax(qsizetype(0), at))).split(QLatin1Char('\n'))) {
        const QString w = line.section(QLatin1Char('\t'), 0, 0), v = line.section(QLatin1Char('\t'), 1);
        if (w == QLatin1String("FILE")) {
            p.there = true;
            p.was = v;
            p.size = v.section(QLatin1Char(' '), 0, 0).toLongLong();
        } else if (w == QLatin1String("WRITABLE")) {
            p.writable = true;
        } else if (w == QLatin1String("ROOM")) {
            p.free = v.isEmpty() ? -1 : v.toLongLong() * 1024;
        } else if (w == QLatin1String("TAKEN")) {
            p.taken << v;
        }
    }
    if (at < 0) return p;
    QByteArray json = output.mid(at + 6);
    const qsizetype end = json.lastIndexOf("END"), wrong = json.indexOf("\nERROR\n"), close = json.lastIndexOf('}');
    const QJsonObject o = wrong < 0 && close > 0 ? QJsonDocument::fromJson(json.left(close + 1)).object() : QJsonObject();
    if (!o.contains(q("streams"))) {
        // ("file:/srv/film.avi: Invalid data found when processing input": the last words are what counts)
        if (wrong >= 0) p.error = QString::fromUtf8(json.mid(wrong + 7, qMax(qsizetype(0), end - wrong - 7))).simplified().section(q(": "), -1);
        if (p.error.size() > 200) p.error = p.error.right(200);
        if (p.error.isEmpty()) p.error = q("ffmpeg said nothing about it");
        return p;
    }
    const auto number = [](const QJsonValue& v) { return v.isString() ? v.toString().toDouble() : v.toDouble(); };
    const QJsonObject f = o.value(q("format")).toObject();
    p.container = f.value(q("format_name")).toString();
    p.seconds = number(f.value(q("duration")));
    p.rate = qint64(number(f.value(q("bit_rate"))));
    for (const QJsonValue& x : o.value(q("streams")).toArray()) {
        const QJsonObject s = x.toObject(), tags = s.value(q("tags")).toObject(), is = s.value(q("disposition")).toObject();
        Stream t;
        t.index = s.value(q("index")).toInt();
        t.type = s.value(q("codec_type")).toString();
        t.codec = s.value(q("codec_name")).toString().toLower();
        t.pixels = s.value(q("pix_fmt")).toString();
        t.width = s.value(q("width")).toInt();
        t.height = s.value(q("height")).toInt();
        t.channels = s.value(q("channels")).toInt();
        t.bits = int(number(s.value(q("bits_per_raw_sample"))));
        static const QRegularExpression deep(q("(?:p|gray)(9|10|12|14|16)(?:le|be)"));
        if (const auto m = deep.match(t.pixels); m.hasMatch()) t.bits = m.captured(1).toInt();
        else if (t.type == QLatin1String("video") && !t.pixels.isEmpty()) t.bits = 8;
        t.field = s.value(q("field_order")).toString();
        t.transfer = s.value(q("color_transfer")).toString();
        t.rate = qint64(number(s.value(q("bit_rate"))));
        for (const char* tag : {"BPS", "BPS-eng"})
            if (t.rate <= 0) t.rate = qint64(number(tags.value(q(tag))));
        const QString fps = s.value(q("avg_frame_rate")).toString();
        if (const double under = fps.section(QLatin1Char('/'), 1).toDouble(); under > 0) t.fps = fps.section(QLatin1Char('/'), 0, 0).toDouble() / under;
        for (auto i = tags.begin(); i != tags.end(); ++i) {
            if (i.key().compare(QLatin1String("language"), Qt::CaseInsensitive) == 0) t.language = i.value().toString();
            if (i.key().compare(QLatin1String("title"), Qt::CaseInsensitive) == 0) t.title = i.value().toString();
        }
        t.cover = is.value(q("attached_pic")).toInt() == 1;
        for (const QJsonValue& d : s.value(q("side_data_list")).toArray()) {
            if (!d[q("side_data_type")].toString().startsWith(QLatin1String("DOVI"))) continue;
            t.dolby = d[q("dv_profile")].toInt();
            t.dolbyBase = d[q("dv_bl_signal_compatibility_id")].toInt();
        }
        p.streams << t;
    }
    return p;
}

// ---------------------------------------------------------------------------------------------------------------
// What will be done

QString loadText(Load l) { return l == Load::Quarter ? q("A Quarter of the Processor") : l == Load::Half ? q("Half the Processor") : q("The Whole Processor"); }
int threads(Load l, int cores) { return qMax(1, l == Load::Quarter ? cores / 4 : l == Load::Half ? cores / 2 : cores); }

QString timeText(double seconds)
{
    const auto m = qint64(std::ceil(seconds / 60));
    if (seconds <= 0) return {};
    if (m <= 1) return q("About a minute");
    if (m < 60) return QStringLiteral("About %1 min").arg(m < 10 ? m : (m + 2) / 5 * 5 == 60 ? 55 : m < 20 ? m : (m + 2) / 5 * 5);
    const qint64 quarters = (m + 7) / 15, h = quarters / 4, rest = quarters % 4 * 15;
    if (h >= 48) return QStringLiteral("About %1 days").arg((h + 12) / 24);
    return rest > 0 && h < 6 ? QStringLiteral("About %1 h %2 min").arg(h).arg(rest) : QStringLiteral("About %1 h").arg(h < 6 ? h : (m + 30) / 60);
}

QString codecsText(const Probe& p)
{
    QStringList l;
    for (const char* type : {"video", "audio"})
        for (const Stream& s : p.streams) {
            if (s.type != QLatin1String(type) || s.cover) continue;
            l << (l.isEmpty() && s.type == QLatin1String("video") ? videoWords(s, p.container) : s.type == QLatin1String("audio") ? check::soundCodec(s.codec) : jelly::codecName(s.codec));
            break;
        }
    return l.join(q(", "));
}

Plan plan(const Probe& p, const QString& path, const Host& h, const QString& id)
{
    Plan r;
    r.path = path;
    r.was = p.was;
    r.seconds = p.seconds;
    const QString name = nameOf(path), folder = folderOf(path), base = baseOf(name), ending = name.mid(base.size() + 1).toLower();
    const auto no = [&r](const QString& why) {
        r.problem = why;
        return r;
    };
    if (!p.there) return no(q("The file isn't there any more, or it is only a link to another one. Check again."));
    if (!check::isPlain(path)) return no(q("Its name has a line break or a character that can't be read, so Packrat leaves it alone."));
    if (path.contains(QLatin1String("/BDMV/")) || path.contains(QLatin1String("/VIDEO_TS/"))) return no(q("It is one part of a whole disc, and those belong together."));
    if (!p.error.isEmpty()) return no(QStringLiteral("The file can't be read: %1").arg(p.error));
    QList<Stream> videos, sounds, texts, fonts;
    for (const Stream& s : p.streams) {
        if (s.type == QLatin1String("video") && !s.cover) videos << s;
        else if (s.type == QLatin1String("audio")) sounds << s;
        else if (s.type == QLatin1String("subtitle")) texts << s;
        else if (s.type == QLatin1String("attachment")) fonts << s;
    }
    if (videos.isEmpty()) return no(q("There is no video in it."));
    if (p.seconds <= 1) return no(q("The file doesn't say how long it is, so the new one couldn't be checked."));
    const Stream& main = videos.first();

    // ---- into what: an MKV stays one, with all that is in it; the others become an MP4, if it can hold what they have
    const bool wasMkv = p.container.contains(QLatin1String("matroska")), wasMp4 = p.container.contains(QLatin1String("mp4"));
    const bool pictures = std::any_of(texts.cbegin(), texts.cend(), [](const Stream& s) { return !isText(s.codec) || s.codec == QLatin1String("ass") || s.codec == QLatin1String("ssa"); });
    const bool oldKind = std::any_of(videos.cbegin(), videos.cend(), [](const Stream& s) { return playsVideo(s) && s.codec != QLatin1String("h264"); });   // (VP8 and VP9)
    const bool mkv = wasMkv || pictures || oldKind;
    r.kind = mkv ? q("matroska") : q("mp4");
    const bool keepsName = mkv ? ending == QLatin1String("mkv") : ending == QLatin1String("mp4") || (wasMp4 && ending == QLatin1String("m4v"));
    r.next = keepsName ? path : folder + QLatin1Char('/') + base + (mkv ? q(".mkv") : q(".mp4"));
    r.half = folder + q("/.") + base.left(40) + QLatin1Char('.') + id + kHalf;

    // ---- the picture
    double about = 0, most = 0, known = 0;                 // bits a second
    for (const Stream& s : std::as_const(sounds)) known += s.rate > 0 ? double(s.rate) : 0;
    const double all = p.rate > 0 ? double(p.rate) : double(p.size) * 8 / p.seconds;
    QString lost;
    bool changes = false;
    for (int i = 0; i < videos.size(); ++i) {
        const Stream& s = videos.at(i);
        r.streams << q("-map") << QStringLiteral("0:%1").arg(s.index);
        const double now = s.rate > 0 ? double(s.rate) : i == 0 ? qMax(0.0, all - known) : 0;
        if (playsVideo(s)) {
            r.streams << QStringLiteral("-c:v:%1").arg(i) << q("copy");
            about += now;
            most += now;
            continue;
        }
        changes = r.video = true;
        QStringList filters;
        static const QSet<QString> laced{q("tt"), q("bb"), q("tb"), q("bt")};
        if (laced.contains(s.field)) filters << q("bwdif=mode=send_frame:deint=interlaced");
        if (isHdr(s) || s.dolby >= 0) {
            if (s.dolby == 5 || (s.dolby >= 0 && s.dolbyBase == 0)) return no(q("Its picture is Dolby Vision with nothing in it for other devices, so the colors would come out wrong."));
            if (isHdr(s)) {
                if (h.tool.tone.isEmpty()) return no(q("Its picture is HDR, and the ffmpeg on the server can't turn that into normal colors."));
                filters << (h.tool.tone == QLatin1String("tonemapx") ? q("tonemapx=tonemap=bt2390:desat=0:peak=100:t=bt709:m=bt709:p=bt709:format=yuv420p")
                                                                     : q("zscale=t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,tonemap=tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv"));
                lost = q("HDR becomes normal colors.");
            }
        }
        if (s.width % 2 || s.height % 2) filters << q("crop=trunc(iw/2)*2:trunc(ih/2)*2");
        filters << q("format=yuv420p");
        const double rate = wanted(s, now);
        about += rate;
        most += rate * 1.5;
        const auto opt = [&](const char* name) { return QStringLiteral("-%1:v:%2").arg(q(name)).arg(i); };
        const QString k = QString::number(qint64(rate * 1.5 / 1000)) + QLatin1Char('k'), buffer = QString::number(qint64(rate * 3 / 1000)) + QLatin1Char('k');
        r.streams << opt("c") << q("libx264") << opt("preset") << q("medium") << opt("crf") << q("20") << opt("maxrate") << k << opt("bufsize") << buffer << opt("filter") << filters.join(QLatin1Char(','));
        for (const char* tag : {"BPS", "BPS-eng", "NUMBER_OF_BYTES", "NUMBER_OF_BYTES-eng"}) r.streams << QStringLiteral("-metadata:s:v:%1").arg(i) << q(tag) + QLatin1Char('=');   // (true of the old one only)
    }
    // ---- the sound: an MKV keeps a track that doesn't play beside one that does, in the same language. (A commentary is
    // no stand-in for the film's sound.)
    const auto talks = [](const Stream& s) { return s.title.contains(QLatin1String("comment"), Qt::CaseInsensitive); };
    const auto stoodIn = [&](const Stream& s) {
        return std::any_of(sounds.cbegin(), sounds.cend(), [&](const Stream& o) { return check::playsSound(o.codec) && jelly::language(o.language) == jelly::language(s.language) && (!talks(o) || talks(s)); });
    };
    QStringList soundNow, soundAfter;
    bool soundMade = false;
    for (int i = 0; i < sounds.size(); ++i) {
        const Stream& s = sounds.at(i);
        static const QSet<QString> mp4{q("aac"), q("ac3"), q("eac3")};
        const bool stays = mkv ? check::playsSound(s.codec) || stoodIn(s) : mp4.contains(s.codec);
        r.streams << q("-map") << QStringLiteral("0:%1").arg(s.index);
        soundNow << soundWords(check::soundCodec(s.codec), s.channels);
        if (stays) {
            r.streams << QStringLiteral("-c:a:%1").arg(i) << q("copy");
            about += double(s.rate);
            most += s.rate > 0 ? double(s.rate) : 6.5e6;
            soundAfter << soundNow.last();
            continue;
        }
        changes = soundMade = true;
        const int channels = s.channels > 6 ? 6 : qMax(1, s.channels), rate = soundRate(channels);
        about += rate * 1000;
        most += rate * 1100;
        r.streams << QStringLiteral("-c:a:%1").arg(i) << q("aac") << QStringLiteral("-b:a:%1").arg(i) << QStringLiteral("%1k").arg(rate) << QStringLiteral("-ac:a:%1").arg(i) << QString::number(channels);
        static const QRegularExpression names(q("dts|true ?hd|atmos|dolby|pcm|flac|wma|mp3|\\bma\\b|kb/?p?s|[57]\\.1"), QRegularExpression::CaseInsensitiveOption);
        if (names.match(s.title).hasMatch()) r.streams << QStringLiteral("-metadata:s:a:%1").arg(i) << q("title=");
        for (const char* tag : {"BPS", "BPS-eng", "NUMBER_OF_BYTES", "NUMBER_OF_BYTES-eng"}) r.streams << QStringLiteral("-metadata:s:a:%1").arg(i) << q(tag) + QLatin1Char('=');
        soundAfter << soundWords(q("AAC"), channels);
        if (s.channels > 6 && lost.isEmpty()) lost = q("The sound becomes 5.1.");
    }
    // ---- subtitles and the fonts for them
    QStringList textNow, textAfter;
    int kept = 0;
    for (const Stream& s : std::as_const(texts)) {
        static const QSet<QString> inMkv{q("subrip"), q("srt"), q("ass"), q("ssa"), q("webvtt"), q("hdmv_pgs_subtitle"), q("dvd_subtitle"), q("dvb_subtitle"), q("hdmv_text_subtitle")};
        const QString as = !mkv ? (s.codec == QLatin1String("mov_text") ? q("copy") : isText(s.codec) ? q("mov_text") : QString()) : inMkv.contains(s.codec) ? q("copy") : isText(s.codec) ? q("srt") : QString();
        const QString lang = jelly::language(s.language);
        textNow << (lang == QLatin1String("Unknown") ? jelly::codecName(s.codec) : lang);
        if (as.isEmpty()) continue;
        r.streams << q("-map") << QStringLiteral("0:%1").arg(s.index) << QStringLiteral("-c:s:%1").arg(kept++) << as;
        textAfter << textNow.last();
        about += 200;
        most += 100000;                                        // (subtitles that are pictures)
    }
    if (mkv)
        for (int i = 0; i < fonts.size(); ++i) r.streams << q("-map") << QStringLiteral("0:%1").arg(fonts.at(i).index) << QStringLiteral("-c:t:%1").arg(i) << q("copy");
    r.want = QStringLiteral("%1 %2 %3").arg(videos.size()).arg(sounds.size()).arg(kept);
    if (!changes && keepsName)
        return no(!texts.isEmpty() && std::none_of(texts.cbegin(), texts.cend(), [](const Stream& s) { return isText(s.codec); })
                      ? q("Only its subtitles can't be shown everywhere: they are pictures, and those can't be turned into text. Find Subtitles gets them as text.")
                      : q("Most devices can play it as it is, so there is nothing to convert."));

    // ---- how large
    r.about = qint64(about * p.seconds / 8 * 1.01);
    r.most = qint64(most * p.seconds / 8 * 1.02) + 10 * 1024 * 1024;
    if (!r.video) {                                            // copied for the most part: it can't be far from the old one
        r.most = qMax(r.most, p.size + p.size / 50 + qint64(sounds.size() * kSoundMore * 1100 / 8 * p.seconds));
        if (about < all / 2) r.about = p.size;
    }

    // ---- the window's rows
    const QString container = p.container;
    r.facts << Fact{q("File"), name, keepsName ? q("Keeps Its Name") : nameOf(r.next)};
    const bool showSize = main.width >= 1200;
    const auto size = [&main] { return main.width >= 3200 ? q("4K") : main.width >= 1800 ? q("1080p") : q("720p"); };
    const QString videoNow = videoWords(main, container);
    r.facts << Fact{q("Video"), r.video && showSize ? videoNow + q(", ") + size() : videoNow, !r.video ? q("As it is") : showSize ? q("H.264, ") + size() : q("H.264"), true, isHdr(main) ? lost : QString()};
    if (!sounds.isEmpty()) r.facts << Fact{q("Sound"), few(soundNow), soundMade ? few(soundAfter) : q("As it is"), true, !isHdr(main) ? lost : QString()};
    if (!texts.isEmpty()) r.facts << Fact{q("Subtitles"), few(textNow), textAfter.size() == textNow.size() ? q("As they are") : textAfter.isEmpty() ? q("None") : few(textAfter), textAfter.size() == textNow.size(),
                                          textAfter.size() == textNow.size() ? QString() : q("Teletext can't be taken along.")};
    // (a browser plays neither AC-3 nor E-AC-3)
    const bool notInBrowsers = std::any_of(sounds.cbegin(), sounds.cend(), [](const Stream& s) { return s.codec == QLatin1String("ac3") || s.codec == QLatin1String("eac3"); });
    r.facts << Fact{q("Plays on Most Devices"), q("No"), q("Yes"), true, notInBrowsers ? q("In a browser the server still converts the sound, which is little work.") : QString()};
    r.facts << Fact{q("Size"), fmt::size(p.size), QStringLiteral("About %1").arg(fmt::size(r.about))};

    // ---- what stands in the way of it
    if (!p.writable) return no(q("Your user on the server may not write into its folder, so the new file can't be put there."));
    if (!keepsName && p.taken.contains(mkv ? q("mkv") : q("mp4"))) return no(QStringLiteral("There is a file named %1 beside it already.").arg(nameOf(r.next)));
    if (p.free >= 0 && p.free < r.most) return no(QStringLiteral("There isn't enough room: the new file can take up to %1, and %2 are free.").arg(fmt::size(r.most), fmt::size(p.free)));

    // ---- ffmpeg's own words
    static const QStringList untimed{q("avi"), q("mpeg"), q("mpegts"), q("asf"), q("flv")};
    if (std::any_of(untimed.cbegin(), untimed.cend(), [&](const QString& c) { return container.split(QLatin1Char(',')).contains(c); })) r.before << q("-fflags") << q("+genpts");
    return r;
}

namespace {

// Everything after "ffmpeg" for a plan; out: ffmpeg's name for the new file, "" for a trial.
QStringList words(const Host& h, const Plan& p, Load load, const QString& in, const QString& out, double from, double length)
{
    const QString n = QString::number(threads(load, h.cores));
    QStringList l{q("-nostdin"), q("-hide_banner"), q("-nostats"), q("-v"), q("warning"), q("-progress"), q("pipe:1")};
    if (h.tool.often) l << q("-stats_period") << (out.isEmpty() ? q("0.5") : q("1"));
    l << p.before;
    if (load != Load::Whole) l << q("-threads") << n;
    if (from > 0) l << q("-ss") << QString::number(from, 'f', 1);
    l << q("-i") << in << p.streams;
    if (load != Load::Whole) l << q("-threads") << n;
    if (length > 0) l << q("-t") << QString::number(length, 'f', 1);
    if (out.isEmpty()) return l << q("-f") << q("null") << q("-");
    l << q("-map_metadata") << q("0") << q("-map_chapters") << q("0") << q("-max_muxing_queue_size") << q("4096");
    if (p.kind == QLatin1String("mp4")) l << q("-movflags") << q("+faststart");
    return l << q("-f") << p.kind << q("-n") << out;
}

// "out_time=00:01:02.500000" of the last lines it wrote: seconds; -1: none yet
double timeIn(const QString& t)
{
    static const QRegularExpression re(q("out_time=(-?\\d+):(\\d+):(\\d+(?:\\.\\d+)?)"));
    double at = -1;
    for (auto i = re.globalMatch(t); i.hasNext();) {
        const auto m = i.next();
        at = m.captured(1).startsWith(QLatin1Char('-')) ? 0 : m.captured(1).toDouble() * 3600 + m.captured(2).toDouble() * 60 + m.captured(3).toDouble();
    }
    return at;
}
double speedIn(const QString& t)
{
    static const QRegularExpression re(q("speed= *([0-9.]+(?:e[+-]?\\d+)?)x"));
    double s = 0;
    for (auto i = re.globalMatch(t); i.hasNext();) s = i.next().captured(1).toDouble();
    return s;
}

}  // namespace

QString trialCommand(const Host& h, const Plan& p, Load load)
{
    const double length = qMin(24.0, p.seconds / 3), from = qMax(0.0, p.seconds / 2 - length / 2);
    Start s{.load = load};
    if (h.tool.kind == Tool::Image) s.label = q("try-") + nameOf(p.half).section(QLatin1Char('.'), -2, -2);
    const QString run = program(h, q("ffmpeg"), folderOf(p.path), s) + QLatin1Char(' ') + quoted(words(h, p, load, inside(h, p.path), {}, from, length));
    // A quarter of a minute at the most: a slow server has shown by then how slow it is.
    if (h.tool.kind != Tool::Image) return QStringLiteral("LC_ALL=C; export LC_ALL; timeout -k 2 15 %1 2>/dev/null </dev/null; echo END").arg(run);
    return QStringLiteral("LC_ALL=C; export LC_ALL; ( sleep 15; %1 kill $(%1 ps -q --filter label=packrat=%2) ) >/dev/null 2>&1 </dev/null & k=$!; %3 2>/dev/null </dev/null; kill $k 2>/dev/null; echo END").arg(h.tool.docker, s.label, run);
}

double trialSpeed(const QByteArray& output)
{
    // Each of its reports has the time in the film and how fast it went since the start, so also how long that took. The
    // start itself doesn't count, when there are two reports to go by.
    double at = 0, took = 0, first = 0, firstTook = 0;
    for (const QString& part : QString::fromUtf8(output).split(q("progress="))) {
        const double t = timeIn(part), s = speedIn(part);
        if (t <= 0 || s <= 0) continue;
        at = t;
        took = t / s;
        if (first <= 0) first = at, firstTook = took;
    }
    if (took <= 0) return 0;
    return at - first >= 2 && took - firstTook >= 0.4 ? (at - first) / (took - firstTook) : at / took;
}

// ---------------------------------------------------------------------------------------------------------------
// On the server

QString newId(const QDateTime& now, int number) { return now.toUTC().toString(q("yyyyMMddHHmmss")) + QStringLiteral("-%1").arg(number % 1000, 3, 10, QLatin1Char('0')); }

QString addCommand(const Host& h, const Plan& p, const Job& j, Load load)
{
    const QString folder = folderOf(p.path);
    QString job = q("# Made by Packrat: one film that is converted. \"job.sh stop\" ends it.\n");
    const auto set = [&job](const char* name, const QString& value) { job += q(name) + QLatin1Char('=') + shellQuote(value) + QLatin1Char('\n'); };
    set("id", j.id);
    set("old", p.path);
    set("half", p.half);
    set("new", p.next);
    set("was", p.was);
    set("need", QString::number(p.most));
    set("secs", QString::number(p.seconds, 'f', 3));
    set("half_way", QString::number(p.seconds / 2, 'f', 1));
    set("want", p.want);
    set("in", inside(h, p.path));
    set("out", inside(h, p.half));
    set("image", h.tool.kind == Tool::Image ? h.tool.image : QString());
    set("docker", h.tool.docker.isEmpty() ? q("docker") : h.tool.docker);
    set("jelly", h.tool.container);
    job += q("here=$(dirname -- \"$0\")\n");
    job += q("conv() { exec ") + program(h, q("ffmpeg"), folder, {.load = load, .writes = true, .label = j.id}) + QLatin1Char(' ') + quoted(words(h, p, load, inside(h, p.path), inside(h, p.half), 0, 0)) + q("; }\n");
    job += q("ff() { exec ") + program(h, q("ffmpeg"), folder, {.load = load, .label = j.id}) + q(" \"$@\"; }\n");
    job += q("fp() { exec ") + program(h, q("ffprobe"), folder, {.load = load, .label = j.id}) + q(" \"$@\"; }\n");
    job += kJob;
    QJsonObject o{{q("id"), j.id}, {q("title"), j.title}, {q("path"), p.path}, {q("half"), p.half}, {q("next"), p.next}, {q("item"), j.item}, {q("version"), j.version}, {q("jellyfin"), j.jellyfin},
                  {q("seconds"), p.seconds}, {q("size"), j.size}, {q("most"), p.most}, {q("added"), j.added.toUTC().toString(Qt::ISODate)}, {q("finding"), j.finding}};
    const QString about = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    if (!isId(j.id)) return q("false");
    // The state comes last: without it, nobody touches the folder.
    return kPlace + QStringLiteral("umask 077; mkdir -p -- \"$b\" && printf '%s' %1 > \"$b/run.new\" && mv -f -- \"$b/run.new\" \"$b/run.sh\" && d=\"$b/%2\" && mkdir -- \"$d\" && printf '%s\\n' %3 > \"$d/about\" && "
                                   "printf '%s' %4 > \"$d/job.sh\" && printf '%s\\n' %5 > \"$d/trash.sh\" && echo waiting > \"$d/state\" || exit 1; %6 echo ADDED")
                        .arg(shellQuote(kRun), j.id, shellQuote(about), shellQuote(job), shellQuote(remote::trashCommand({p.path})), kStart);
}

bool wasAdded(const QByteArray& output) { return output.contains("ADDED"); }

QString statusCommand()
{
    return kPlace + q("for j in \"$b\"/*/state; do [ -f \"$j\" ] || continue; d=${j%/state}; printf 'JOB\\t%s\\n' \"${d##*/}\"; printf 'ABOUT\\t'; head -n 1 \"$d/about\"; printf 'STATE\\t'; head -n 1 \"$j\"; "
                      "if [ -e \"$d/lock\" ] && ! flock -n \"$d/lock\" true; then echo ALIVE; fi; [ ! -e \"$d/paused\" ] || echo PAUSED; [ ! -e \"$d/hold\" ] || [ -z \"$(find \"$d/hold\" -mmin -3)\" ] || echo HELD; [ ! -e \"$d/seen\" ] || echo SEEN; "
                      "printf 'OUT\\t%s\\n' \"$(tail -c 700 \"$d/out\" 2>/dev/null | tr '\\n\\t' '  ')\"; "
                      "case \"$(cat \"$j\")\" in failed*) printf 'SAID\\t%s\\n' \"$(tail -n 2 \"$d/err\" 2>/dev/null | tail -c 500 | tr '\\n\\t' '  ')\"; printf 'TRASHSAID\\t%s\\n' \"$(tail -c 400 \"$d/trash.err\" 2>/dev/null | tr '\\n\\t' '  ')\";; "
                      "done*) grep '^MOVED' \"$d/trash\" 2>/dev/null | head -n 1;; esac; done; "
                      "if [ -e \"$b/lock\" ] && ! flock -n \"$b/lock\" true; then echo WORKS; fi; echo END");
}

double State::share() const
{
    if (step == Step::Done) return 1;
    if (step == Step::Checking || step == Step::Ready || step == Step::Exchanging) return 0.99;
    return step != Step::Converting || at < 0 || job.seconds <= 0 ? -1 : qBound(0.0, at / job.seconds, 1.0) * 0.98;
}

qint64 State::left() const
{
    return step != Step::Converting || paused || speed <= 0 || at <= 0 || job.seconds <= at ? -1 : qint64((job.seconds - at) / speed);
}

bool Status::stuck() const
{
    for (const State& s : jobs) {
        if (s.over()) continue;
        if (s.step == Step::Waiting ? !works : !s.alive) return true;
    }
    return false;
}

Status parseStatus(const QByteArray& output)
{
    Status r;
    static const QHash<QString, Step> steps{{q("waiting"), Step::Waiting}, {q("converting"), Step::Converting}, {q("checking"), Step::Checking}, {q("ready"), Step::Ready},
                                            {q("exchanging"), Step::Exchanging}, {q("done"), Step::Done}, {q("failed"), Step::Failed}, {q("stopped"), Step::Stopped}};
    for (const QString& line : QString::fromUtf8(output).split(QLatin1Char('\n'))) {
        const QString w = line.section(QLatin1Char('\t'), 0, 0), v = line.section(QLatin1Char('\t'), 1);
        if (w == QLatin1String("END")) r.ok = true;
        else if (w == QLatin1String("WORKS")) r.works = true;
        else if (w == QLatin1String("JOB")) {
            r.jobs << State{};
            r.jobs.last().job.id = v;
        }
        if (r.jobs.isEmpty()) continue;
        State& s = r.jobs.last();
        if (w == QLatin1String("ABOUT")) {
            const QJsonObject o = QJsonDocument::fromJson(v.toUtf8()).object();
            s.job.title = o.value(q("title")).toString();
            s.job.path = o.value(q("path")).toString();
            s.job.half = o.value(q("half")).toString();
            s.job.next = o.value(q("next")).toString();
            s.job.item = o.value(q("item")).toString();
            s.job.version = o.value(q("version")).toString();
            s.job.jellyfin = o.value(q("jellyfin")).toString();
            s.job.seconds = o.value(q("seconds")).toDouble();
            s.job.size = o.value(q("size")).toInteger();
            s.job.most = o.value(q("most")).toInteger();
            s.job.added = QDateTime::fromString(o.value(q("added")).toString(), Qt::ISODate);
            s.job.finding = o.value(q("finding")).toObject();
        } else if (w == QLatin1String("STATE")) {
            const QString word = v.section(QLatin1Char(' '), 0, 0);
            s.step = steps.value(word, Step::Failed);
            s.blind = v == QLatin1String("ready blind");
            if (s.step == Step::Failed) {
                s.why = v.section(QLatin1Char(' '), 1, 1);
                s.more = v.section(QLatin1Char(' '), 2);
            } else if (s.step == Step::Done) {
                s.newSize = v.section(QLatin1Char(' '), 1, 1).toLongLong();
                s.ended = QDateTime::fromSecsSinceEpoch(v.section(QLatin1Char(' '), 2, 2).toLongLong());
            }
        } else if (w == QLatin1String("ALIVE")) {
            s.alive = true;
        } else if (w == QLatin1String("PAUSED")) {
            s.paused = true;
        } else if (w == QLatin1String("SEEN")) {
            s.seen = true;
        } else if (w == QLatin1String("HELD")) {
            s.watched = s.step == Step::Ready;
            s.blind = false;
        } else if (w == QLatin1String("OUT")) {
            s.at = timeIn(v);
            s.speed = speedIn(v);
        } else if (w == QLatin1String("SAID")) {
            if (s.why == QLatin1String("ffmpeg") || s.why == QLatin1String("broken")) s.more = v.simplified();
        } else if (w == QLatin1String("TRASHSAID")) {
            if (s.why == QLatin1String("trash") || s.why == QLatin1String("name")) s.more = v.simplified();
        } else if (w == QLatin1String("MOVED")) {
            const remote::Trashed t = remote::parseTrashed(line);
            if (!t.moved.isEmpty()) s.old = t.moved.first();
        }
    }
    // (one whose folder can't be understood isn't one of ours)
    r.jobs.removeIf([](const State& s) { return !isId(s.job.id) || s.job.path.isEmpty(); });
    return r;
}

QString goOnCommand() { return kPlace + QStringLiteral("[ -f \"$b/run.sh\" ] || exit 0; %1 sleep 1").arg(kStart); }
QString stopCommand(const QString& id) { return toJob(id, q("stop")); }
QString pauseCommand(const QString& id, bool on) { return toJob(id, on ? q("pause") : q("resume")); }
QString goCommand(const QString& id) { return isId(id) ? kPlace + QStringLiteral("cd -- \"$b/%1\" && rm -f -- hold && : > go").arg(id) : q("false"); }
QString holdCommand(const QString& id) { return isId(id) ? kPlace + QStringLiteral("cd -- \"$b/%1\" && : > hold").arg(id) : q("false"); }
QString seenCommand(const QString& id) { return isId(id) ? kPlace + QStringLiteral("cd -- \"$b/%1\" && : > seen").arg(id) : q("false"); }

QString takeBackCommand(const State& s)
{
    const QString other = s.job.next == s.job.path ? QString() : QStringLiteral(" && [ ! -e %1 ] && [ ! -L %1 ]").arg(shellQuote(s.job.path));
    return QStringLiteral("LC_ALL=C; export LC_ALL; if [ -f %1 ] && [ ! -L %1 ] && [ \"$(stat -c %s -- %1)\" = %2 ]%3; then %4\nelse echo OTHER; fi")
        .arg(shellQuote(s.job.next), QString::number(s.newSize), other, remote::trashCommand({s.job.next}));
}

QString forgetCommand(const QString& id)
{
    // Only what was made there, each by its name, and only of one that has ended.
    if (!isId(id)) return q("false");
    return kPlace + QStringLiteral("cd -- \"$b/%1\" || exit 0; case \"$(cat state)\" in done*|failed*|stopped*) ;; *) exit 1;; esac; "
                                   "rm -f -- about job.sh trash.sh trash trash.err out err paused go hold stop seen lock state.new state; cd .. && rmdir -- %1").arg(id);
}

QString stepText(const State& s)
{
    switch (s.step) {
    case Step::Waiting: return q("Waiting");
    case Step::Converting: return s.paused ? q("Paused") : q("Converting");
    case Step::Checking: return q("Checking the new file");
    case Step::Ready: return s.watched ? q("Somebody is watching it: the files are exchanged afterwards") : s.blind ? q("The new file is ready, and waits because it can't be told whether somebody is watching the film")
                                          : s.job.jellyfin.isEmpty() ? q("The new file is ready. For two minutes the server looks whether somebody is watching the film") : q("The new file is ready, and takes the old one's place in a minute or two, if nobody is watching the film");
    case Step::Exchanging: return q("The old file goes to the Trash");
    case Step::Done: return q("Converted");
    case Step::Failed: return q("Not converted");
    case Step::Stopped: return q("Stopped");
    }
    return {};
}

QString failText(const State& s)
{
    if (s.step != Step::Failed) return {};
    const QString& w = s.why;
    const QString as = q(" The old file is as it was.");
    if (w == QLatin1String("changed")) return q("The film's file was changed, moved or renamed meanwhile, so the new one was thrown away.");
    if (w == QLatin1String("taken")) return QStringLiteral("There is a file named %1 beside it now.").arg(nameOf(s.job.next)) + as;
    if (w == QLatin1String("room")) return QStringLiteral("There isn't enough room for it: up to %1 are needed, and %2 are free.").arg(fmt::size(s.job.most), fmt::size(s.more.toLongLong())) + as;
    if (w == QLatin1String("full")) return q("The drive became full. The half file was taken away.") + as;
    if (w == QLatin1String("tracks")) return q("The new file didn't have all of the picture, sound and subtitles.") + as;
    if (w == QLatin1String("short")) {
        const double t = s.more.toDouble();
        return (t > 0 ? QStringLiteral("The new file was too short: %1 of %2. The old one may be damaged at that place.").arg(fmt::length(int(t)), fmt::length(int(s.job.seconds))) : q("The new file's picture ended too early.")) + as;
    }
    if (w == QLatin1String("broken")) return q("The new file couldn't be read to its end.") + as;
    if (w == QLatin1String("restart")) return q("The server was restarted meanwhile. The half file was taken away.") + as;
    if (w == QLatin1String("trash")) return (s.more.isEmpty() ? q("The old file couldn't be moved to the Trash, so the new one was thrown away.") : QStringLiteral("The old file couldn't be moved to the Trash (%1), so the new one was thrown away.").arg(s.more)) + as;
    if (w == QLatin1String("name")) return q("The new file couldn't get its name, so the old one was put back.");
    if (w == QLatin1String("trashed")) return QStringLiteral("Something else has the name %1 now. The old file is in the Trash, and the new one is beside it under a hidden name.").arg(nameOf(s.job.next));
    if (w == QLatin1String("start")) return q("It couldn't be started on the server.") + as;
    return (s.more.isEmpty() || s.more.size() < 4 ? q("The server's ffmpeg couldn't convert it.") : QStringLiteral("The server's ffmpeg couldn't convert it: %1").arg(s.more)) + as;
}

}  // namespace core::convert
