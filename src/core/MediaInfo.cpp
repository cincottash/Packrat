#include "MediaInfo.h"

#include "FileKinds.h"
#include "Format.h"
#include "Ssh.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>

namespace core::media {

namespace {

QString q(const char* s) { return QString::fromLatin1(s); }

// ffprobe writes most numbers as texts ("62000000"), and "N/A" for what it doesn't know. Nonsense is 0.
double number(const QJsonValue& v)
{
    bool ok = true;
    const double d = v.isString() ? v.toString().toDouble(&ok) : v.toDouble();
    return ok && std::isfinite(d) && d > 0 ? d : 0;
}
qint64 whole(const QJsonValue& v)
{
    if (v.isString()) {                       // (not through a double: it has too few digits for all of them)
        bool ok = false;
        const qint64 n = v.toString().toLongLong(&ok);
        if (ok) return qMax<qint64>(0, n);
    }
    const double d = number(v);
    return d < 9.0e18 ? qint64(d) : 0;
}
int small(const QJsonValue& v) { return int(qMin<qint64>(whole(v), std::numeric_limits<int>::max())); }

// "24000/1001"
double fraction(const QString& t)
{
    const double a = t.section(QLatin1Char('/'), 0, 0).toDouble(), b = t.contains(QLatin1Char('/')) ? t.section(QLatin1Char('/'), 1).toDouble() : 1;
    const double f = b > 0 ? a / b : 0;
    return std::isfinite(f) && f > 0 && f < 1001 ? f : 0;
}

// A tag by its name, however its letters are written; with its language too ("BPS-eng").
QString tag(const QJsonObject& tags, const char* name)
{
    const QString want = q(name);
    QString near;
    for (auto it = tags.constBegin(); it != tags.constEnd(); ++it) {
        if (it.key().compare(want, Qt::CaseInsensitive) == 0) return it.value().toVariant().toString().trimmed();
        if (near.isEmpty() && it.key().startsWith(want + QLatin1Char('-'), Qt::CaseInsensitive)) near = it.value().toVariant().toString().trimmed();
    }
    return near;
}

int bitsOf(const QJsonObject& s)
{
    if (const int raw = small(s.value(q("bits_per_raw_sample"))); raw > 0 && raw <= 16) return raw;
    static const QRegularExpression re(q("(?:p|^p0|^y2)(9|10|12|14|16)(?:le|be)?$"));   // "yuv420p10le", "p010le"
    const QString pix = s.value(q("pix_fmt")).toString();
    const auto m = re.match(pix);
    return m.hasMatch() ? m.captured(1).toInt() : pix.isEmpty() ? 0 : 8;
}

// As Jellyfin names it, so that the same rules read it: "SDR", "HDR10", "HLG", "DOVI", "DOVIWithHDR10"...
QString rangeOf(const QJsonObject& s)
{
    const QString transfer = s.value(q("color_transfer")).toString();
    const QString plain = transfer == QLatin1String("smpte2084") ? q("HDR10") : transfer == QLatin1String("arib-std-b67") ? q("HLG") : q("SDR");
    bool plus = false;
    for (const QJsonValue& x : s.value(q("side_data_list")).toArray()) {
        const QJsonObject d = x.toObject();
        const QString type = d.value(q("side_data_type")).toString();
        if (type.contains(QLatin1String("HDR10+")) || type.contains(QLatin1String("2094-40"))) plus = true;
        if (!type.contains(QLatin1String("DOVI")) && !type.contains(QLatin1String("Dolby Vision"), Qt::CaseInsensitive)) continue;
        const int profile = d.value(q("dv_profile")).toInt(), beside = d.value(q("dv_bl_signal_compatibility_id")).toInt();
        if (profile == 7 || beside == 1 || beside == 6) return q("DOVIWithHDR10");
        if (beside == 2) return q("DOVIWithSDR");
        if (beside == 4) return q("DOVIWithHLG");
        return q("DOVI");
    }
    static const QStringList signs = {q("dvh1"), q("dvhe"), q("dva1"), q("dvav"), q("dav1")};   // an ffprobe that doesn't know more of it
    if (signs.contains(s.value(q("codec_tag_string")).toString().toLower())) return plain == QLatin1String("SDR") ? q("DOVI") : q("DOVIWith") + plain;
    return plus && plain == QLatin1String("HDR10") ? q("HDR10Plus") : plain;
}

bool isTextSubtitle(const QString& codec)
{
    static const QStringList pictures = {q("hdmv_pgs_subtitle"), q("pgssub"), q("dvd_subtitle"), q("dvdsub"), q("dvb_subtitle"), q("dvbsub"), q("xsub")};
    return !pictures.contains(codec);
}

QString plainError(int code, const QString& said)
{
    switch (code) {
    case -13: return q("This user isn't allowed to read the file.");
    case -2: return q("The file isn't there any more.");
    default: break;
    }
    Q_UNUSED(said);
    return q("What is in it can't be read. The file may be damaged, or only a part of it is there.");
}

QString padded(const QString& t, int to) { return t + QString(qMax(qsizetype(2), to - t.size()), QLatin1Char(' ')); }
QString orDash(const QString& t) { return t.isEmpty() ? QStringLiteral("\u2013") : t; }

}  // namespace

const Track* Info::picture() const
{
    for (const Track& t : tracks)
        if (t.kind == Track::Picture) return &t;
    return nullptr;
}

const Track* Info::sound() const
{
    const Track* first = nullptr;
    for (const Track& t : tracks) {
        if (t.kind != Track::Sound) continue;
        if (t.s.first) return &t;
        if (!first) first = &t;
    }
    return first;
}

QList<Track> Info::of(Track::Kind k) const
{
    QList<Track> l;
    for (const Track& t : tracks)
        if (t.kind == k) l << t;
    return l;
}

check::Version Info::version() const
{
    check::Version v;
    v.paths = {path};
    v.container = container;
    v.size = size;
    v.bitRate = bitRate;
    v.ticks = qint64(seconds * 1e7);
    for (const Track& t : tracks)
        if (t.kind != Track::Cover) v.streams << t.s;
    return v;
}

QStringList arguments()
{
    return {q("-v"), q("quiet"), q("-show_error"), q("-show_format"), q("-show_streams"), q("-show_entries"), q("chapter=start_time:chapter_tags=title"), q("-of"), q("json")};
}

Info parse(const QByteArray& json, const QString& path, qint64 size)
{
    Info i;
    i.path = path;
    i.size = size;
    if (json.trimmed().isEmpty()) {
        i.why = q("Reading it took too long, or it was stopped.");
        return i;
    }
    const QJsonObject all = QJsonDocument::fromJson(json).object();
    if (all.isEmpty()) {
        i.why = plainError(0, {});
        return i;
    }
    if (const QJsonObject e = all.value(q("error")).toObject(); !e.isEmpty()) {
        i.why = plainError(e.value(q("code")).toInt(), e.value(q("string")).toString());
        return i;
    }
    const QJsonObject f = all.value(q("format")).toObject(), tags = f.value(q("tags")).toObject();
    jelly::Item file;                         // (its ending says which one of "mov,mp4,m4a" it is)
    file.path = path;
    file.container = f.value(q("format_name")).toString();
    if (file.container.startsWith(QLatin1String("matroska")) && !path.endsWith(QLatin1String(".webm"), Qt::CaseInsensitive)) file.container = q("mkv");
    i.container = jelly::kindOfFile(file);
    i.seconds = qMin(number(f.value(q("duration"))), 3.0e7);
    i.bitRate = whole(f.value(q("bit_rate")));
    if (i.size <= 0) i.size = whole(f.value(q("size")));
    i.title = tag(tags, "title");
    if (const QDateTime t = QDateTime::fromString(tag(tags, "creation_time"), Qt::ISODateWithMs); t.isValid() && t.date().year() > 1980) i.made = t.toLocalTime();   // (1904 and 1970: the clock's zero)

    for (const QJsonValue& x : all.value(q("streams")).toArray()) {
        const QJsonObject s = x.toObject(), t = s.value(q("tags")).toObject(), how = s.value(q("disposition")).toObject();
        const QString type = s.value(q("codec_type")).toString();
        const auto is = [&how](const char* k) { return how.value(q(k)).toInt() == 1; };
        Track one;
        one.s.codec = s.value(q("codec_name")).toString().toLower();
        one.s.language = tag(t, "language").toLower().left(40);
        one.s.title = tag(t, "title");
        one.s.index = s.value(q("index")).toInt(-1);
        one.s.first = is("default");
        one.s.forced = is("forced");
        one.comment = is("comment");
        one.forDeaf = is("hearing_impaired");
        one.profile = s.value(q("profile")).toString();
        if (one.profile == QLatin1String("unknown")) one.profile.clear();
        // Matroska's own numbers: ffprobe has none of its own there.
        one.s.bitRate = whole(s.value(q("bit_rate")));
        if (one.s.bitRate <= 0) one.s.bitRate = whole(QJsonValue(tag(t, "BPS")));
        if (type == QLatin1String("video")) {
            one.s.width = small(s.value(q("width")));
            one.s.height = small(s.value(q("height")));
            one.fps = fraction(s.value(q("avg_frame_rate")).toString());
            if (one.fps <= 0) one.fps = fraction(s.value(q("r_frame_rate")).toString());
            static const QStringList stills = {q("png"), q("bmp"), q("gif"), q("webp"), q("tiff")};
            const bool still = is("attached_pic") || stills.contains(one.s.codec) || (one.s.codec == QLatin1String("mjpeg") && fraction(s.value(q("avg_frame_rate")).toString()) <= 0);
            one.kind = still ? Track::Cover : Track::Picture;
            one.s.type = q("Video");
            one.s.bits = bitsOf(s);
            one.s.range = still ? QString() : rangeOf(s);
            const QString order = s.value(q("field_order")).toString();
            one.interlaced = !still && !order.isEmpty() && order != QLatin1String("progressive") && order != QLatin1String("unknown");
        } else if (type == QLatin1String("audio")) {
            one.kind = Track::Sound;
            one.s.type = q("Audio");
            one.s.channels = small(s.value(q("channels")));
            one.layout = s.value(q("channel_layout")).toString();
        } else if (type == QLatin1String("subtitle")) {
            one.kind = Track::Subtitles;
            one.s.type = q("Subtitle");
            one.s.text = isTextSubtitle(one.s.codec);
        } else {
            i.attached += type == QLatin1String("attachment");
            continue;
        }
        i.tracks << one;
    }
    // The picture, the sound, the subtitles; a cover last. In the file's own order within each.
    std::stable_sort(i.tracks.begin(), i.tracks.end(), [](const Track& a, const Track& b) { return a.kind < b.kind; });
    for (const QJsonValue& x : all.value(q("chapters")).toArray()) {
        const QJsonObject c = x.toObject();
        i.chapters << Chapter{int(qMin(number(c.value(q("start_time"))), 3.0e7)), tag(c.value(q("tags")).toObject(), "title")};
    }
    if (!i.picture() && !i.sound()) i.why = q("There is no picture and no sound in it.");
    return i;
}

// ---------------------------------------------------------------------------------------------------------------
// In words

QString hdr(const Track& t)
{
    const QString& r = t.s.range;
    return r.startsWith(QLatin1String("DOVI")) ? q("Dolby Vision") : r == QLatin1String("HDR10Plus") ? q("HDR10+") : r == QLatin1String("HDR10") || r == QLatin1String("HLG") ? r : QString();
}

QString framesText(double fps)
{
    if (fps <= 0) return {};
    QString n = QString::number(fps, 'f', fps >= 100 ? 0 : 3);
    if (n.contains(QLatin1Char('.'))) {
        while (n.endsWith(QLatin1Char('0'))) n.chop(1);
        if (n.endsWith(QLatin1Char('.'))) n.chop(1);
    }
    return QStringLiteral("%1 fps").arg(n.replace(QLatin1Char('.'), QLocale().decimalPoint()));
}

QString channels(const Track& t, bool title)
{
    switch (t.s.channels) {
    case 0: return {};
    case 1: return title ? q("Mono") : q("mono");
    case 2: return title ? q("Stereo") : q("stereo");
    default: break;
    }
    static const QRegularExpression named(q("^(\\d\\.\\d(?:\\.\\d)?)"));
    if (const auto m = named.match(t.layout); m.hasMatch()) return m.captured(1);
    return t.s.channels == 6 ? q("5.1") : t.s.channels == 7 ? q("6.1") : t.s.channels == 8 ? q("7.1") : (title ? QStringLiteral("%1 Channels") : QStringLiteral("%1 channels")).arg(t.s.channels);
}

QString codec(const Track& t)
{
    if (t.s.codec.isEmpty()) return q("Unknown");
    if (t.kind == Track::Cover) return t.s.codec == QLatin1String("mjpeg") ? q("JPEG") : t.s.codec.toUpper();
    if (t.kind == Track::Picture) return jelly::codecName(t.s.codec);
    if (t.kind == Track::Subtitles) return t.s.codec.contains(QLatin1String("dvb")) ? q("DVB") : jelly::codecName(t.s.codec);
    if (t.s.codec == QLatin1String("dts") && t.profile.startsWith(QLatin1String("DTS-HD"))) return q("DTS-HD");
    return check::soundCodec(t.s.codec);
}

QString dimensions(const Track& t) { return t.s.width > 0 && t.s.height > 0 ? QStringLiteral("%1 \u00d7 %2").arg(t.s.width).arg(t.s.height) : QString(); }

QString pictureShort(const Info& i)
{
    const Track* t = i.picture();
    if (!t) return {};
    QStringList l{jelly::pictureSize(t->s.width, t->s.height)};
    if (l.first().isEmpty()) l = {codec(*t)};
    if (const QString h = hdr(*t); !h.isEmpty()) l << h;
    else if (t->fps > 47) l << QStringLiteral("%1 fps").arg(qRound(t->fps));
    return l.join(q(", "));
}

QString soundShort(const Info& i)
{
    const Track* t = i.sound();
    return t ? QStringLiteral("%1 %2").arg(codec(*t), channels(*t, true)).trimmed() : QString();
}

Brief brief(const Info& i)
{
    Brief b;
    b.ok = i.ok();
    if (!b.ok) return b;
    b.picture = pictureShort(i);
    b.sound = soundShort(i);
    if (const Track* t = i.picture()) b.pixels = qint64(t->s.width) * t->s.height;
    const QList<check::Plays> all = i.plays();
    b.of = int(all.size());
    b.playing = check::playing(all);
    return b;
}

QString languageOf(const Track& t) { return jelly::language(t.s.language); }

QString trackName(const Track& t)
{
    return t.kind == Track::Picture ? q("Picture") : t.kind == Track::Sound ? q("Sound") : t.kind == Track::Subtitles ? q("Subtitles") : q("Cover");
}

QString trackText(const Info& i, const Track& t)
{
    QStringList l;
    const QString name = t.kind == Track::Picture && t.s.codec == QLatin1String("mpeg4") ? check::pictureCodec(t.s, i.container) : codec(t);
    if (t.kind == Track::Subtitles) l << QStringLiteral("%1 (%2)").arg(t.s.text ? q("Text") : q("Pictures"), name);
    else l << name;
    if (t.kind == Track::Picture || t.kind == Track::Cover) {
        if (const QString d = dimensions(t); !d.isEmpty()) l << d;
        if (t.kind == Track::Picture) {
            if (const QString f = framesText(t.fps); !f.isEmpty()) l << f;
            if (t.interlaced) l << q("interlaced");
            if (t.s.bits > 0) l << QStringLiteral("%1-bit").arg(t.s.bits);
            if (const QString h = hdr(t); !h.isEmpty()) l << (t.s.range == QLatin1String("DOVIWithHDR10") ? q("Dolby Vision with HDR10") : t.s.range == QLatin1String("DOVIWithHLG") ? q("Dolby Vision with HLG") : h);
        }
    }
    if (t.kind == Track::Sound) {
        if (const QString c = channels(t, false); !c.isEmpty()) l << c;
        if (t.profile.contains(QLatin1String("Atmos"))) l << q("Dolby Atmos");
        else if (t.profile.contains(QLatin1String("DTS:X"))) l << q("DTS:X");
    }
    if (t.s.first && t.kind != Track::Picture && t.kind != Track::Cover && i.of(t.kind).size() > 1) l << q("first choice");
    if (t.s.forced) l << q("forced");
    if (t.comment || t.s.title.contains(QLatin1String("commentary"), Qt::CaseInsensitive)) l << q("commentary");
    if (t.forDeaf || t.s.title.contains(QLatin1String("SDH"))) l << q("for the hard of hearing");
    return l.join(q(", "));
}

qint64 pictureRate(const Info& i)
{
    const Track* p = i.picture();
    if (!p) return 0;
    if (p->s.bitRate > 0) return p->s.bitRate;
    // What the sound leaves of the whole, where that is known of all of it.
    qint64 rest = i.bitRate;
    for (const Track& t : i.tracks) {
        if (t.kind == Track::Sound && t.s.bitRate <= 0) return 0;
        if (t.kind == Track::Sound) rest -= t.s.bitRate;
        if (t.kind == Track::Picture && &t != p) return 0;
    }
    return qMax<qint64>(0, rest);
}

Facts facts(const Info& i)
{
    Facts l;
    if (i.size > 0) l << qMakePair(q("Size"), fmt::size(i.size));
    if (i.seconds > 0) l << qMakePair(q("Length"), fmt::length(qMax(1, int(i.seconds + 0.5))));
    if (i.bitRate > 0) l << qMakePair(q("Bit Rate"), jelly::rate(i.bitRate));
    if (!i.container.isEmpty()) l << qMakePair(q("Container"), i.container);
    if (!i.chapters.isEmpty()) l << qMakePair(q("Chapters"), fmt::count(i.chapters.size()));
    if (i.attached > 0) l << qMakePair(q("Attached"), fmt::countOf(i.attached, q("file"), q("files")));
    if (i.made.isValid()) l << qMakePair(q("Made"), QLocale().toString(i.made.date(), q("MMMM d, yyyy")));
    return l;
}

QString kindWord(const QString& name, bool sound)
{
    if (sound) return q("Music");
    static const QRegularExpression episode(q("(?<![\\p{L}\\p{N}])(?:S\\d{1,3}[ ._-]?E\\d{1,4}|\\d{1,2}x\\d{2,3})(?!\\d)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression year(q("[\\(\\[](?:18|19|20)\\d\\d[\\)\\]]"));
    return episode.match(name).hasMatch() ? q("Episode") : year.match(name).hasMatch() ? q("Film") : q("Video");
}

QString shortName(const QString& name)
{
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    const QString plain = dot > 0 && name.size() - dot <= 6 ? name.left(dot) : name;
    if (kindWord(plain, false) != QLatin1String("Film")) return plain;
    static const QRegularExpression upTo(q("^.+?[\\(\\[](?:18|19|20)\\d\\d[\\)\\]]"));
    const auto m = upTo.match(plain);
    return m.hasMatch() ? m.captured(0) : plain;
}

QString asText(const Info& i, const QString& name)
{
    QString out = QStringLiteral("Media Info: %1\n\n").arg(name);
    if (!i.ok()) return out + i.why + QLatin1Char('\n');
    if (!i.title.isEmpty()) out += padded(q("Title"), 14) + i.title + QLatin1Char('\n');
    for (const auto& [label, value] : facts(i)) out += padded(label, 14) + value + QLatin1Char('\n');
    int languages = 10, texts = 12;
    for (const Track& t : i.tracks) {
        languages = qMax(languages, int(languageOf(t).size()) + 2);
        texts = qMax(texts, int(trackText(i, t).size()) + 2);
    }
    out += QStringLiteral("\nTracks\n");
    for (const Track& t : i.tracks) {
        const bool plain = t.kind == Track::Picture || t.kind == Track::Cover;
        QString line = padded(trackName(t), 14) + padded(plain && t.s.language.isEmpty() ? orDash({}) : languageOf(t), languages) + padded(trackText(i, t), texts)
                       + orDash(jelly::rate(t.kind == Track::Picture ? (t.s.bitRate > 0 ? t.s.bitRate : pictureRate(i)) : t.s.bitRate));
        if (!t.s.title.isEmpty()) line += QStringLiteral("  \u201c%1\u201d").arg(t.s.title);
        out += line + QLatin1Char('\n');
    }
    if (const QList<check::Plays> all = i.plays(); !all.isEmpty()) {
        out += QStringLiteral("\nPlays Directly On\n");
        for (const check::Plays& p : all) out += padded(check::deviceName(p.device), 14) + (p.whole() ? q("Yes") : p.why().at(0).toUpper() + p.why().mid(1)) + QLatin1Char('\n');
    }
    if (!i.chapters.isEmpty()) {
        out += QStringLiteral("\nChapters\n");
        int n = 0;
        for (const Chapter& c : i.chapters) out += padded(fmt::length(c.at), 14) + (c.name.isEmpty() ? QStringLiteral("Chapter %1").arg(n + 1) : c.name) + QLatin1Char('\n'), ++n;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Asking a server

QString findCommand()
{
    // The container's folders twice where one of them is a link: files are shown by their real place.
    return QStringLiteral(
        "at='/usr/lib/jellyfin-ffmpeg/ffprobe /usr/share/jellyfin-ffmpeg/ffprobe'; "
        "d=docker; docker ps >/dev/null 2>&1 || d='sudo -n docker'; "
        "for c in $($d ps --format '{{.ID}} {{.Image}} {{.Names}}' 2>/dev/null | grep -i jellyfin | cut -d' ' -f1); do "
        "p=$($d exec \"$c\" sh -c \"for p in $at; do [ -x \\$p ] && echo \\$p && exit; done; command -v ffprobe\" </dev/null 2>/dev/null); "
        "[ -n \"$p\" ] || continue; printf 'IN\\t%s\\t%s\\t%s\\n' \"$d\" \"$c\" \"$p\"; "
        "$d inspect --format '{{range .Mounts}}{{.Destination}}|{{.Source}}{{println}}{{end}}' \"$c\" 2>/dev/null | "
        "while IFS='|' read -r to from; do [ -n \"$from\" ] || continue; printf 'SEES\\t%s|%s\\n' \"$to\" \"$from\"; "
        "r=$(readlink -f -- \"$from\" 2>/dev/null); [ -z \"$r\" ] || [ \"$r\" = \"$from\" ] || printf 'SEES\\t%s|%s\\n' \"$to\" \"$r\"; done; done; "
        "for p in $at \"$(command -v ffprobe)\"; do [ -n \"$p\" ] && [ -x \"$p\" ] && printf 'HERE\\t%s\\n' \"$p\" && break; done; echo END");
}

Tools parseTools(const QString& output)
{
    Tools t;
    for (const QString& raw : output.split(QLatin1Char('\n'))) {
        const QString line = raw.endsWith(QLatin1Char('\r')) ? raw.chopped(1) : raw;
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.first() == QLatin1String("IN") && f.size() == 4) t.containers << Tools::Container{f.at(1), f.at(2), f.at(3).trimmed(), {}};
        else if (f.first() == QLatin1String("SEES") && !t.containers.isEmpty()) t.containers.last().folders += line.mid(5) + QLatin1Char('\n');
        else if (f.first() == QLatin1String("HERE") && t.program.isEmpty()) t.program = line.mid(5);
        else if (line == QLatin1String("END")) t.asked = true;
    }
    return t;
}

QString inContainer(const QString& path, const QString& folders)
{
    // The same as from its folders to the server's, the other way round.
    QString turned;
    for (const QString& line : folders.split(QLatin1Char('\n'), Qt::SkipEmptyParts))
        turned += line.section(QLatin1Char('|'), 1) + QLatin1Char('|') + line.section(QLatin1Char('|'), 0, 0) + QLatin1Char('\n');
    return jelly::onServer(path, turned);
}

QString readCommand(const Tools& t, const QStringList& paths, QHash<QString, QString>* cannot)
{
    // A name can have anything in it, so what is a file's answer is told by its number; a control character is never part of
    // JSON. ffprobe reads a file's head (and an MP4's end): on a drive that sleeps or hangs it gets 20 seconds.
    const QString loop = QStringLiteral(
        "p=$1; shift; r=; command -v timeout >/dev/null 2>&1 && r='timeout 20'; command -v nice >/dev/null 2>&1 && r=\"nice -n 19 $r\"; "
        "command -v ionice >/dev/null 2>&1 && ionice -c 3 true >/dev/null 2>&1 && r=\"ionice -c 3 $r\"; "
        "while [ $# -gt 1 ]; do printf '\\036%s\\n' \"$1\"; $r \"$p\" %1 -- \"$2\" </dev/null 2>/dev/null; shift 2; done").arg(arguments().join(QLatin1Char(' ')));
    QStringList commands;
    QHash<int, QString> of;                   // the container's number, or -1: the server's own; and its files
    QList<int> order;
    for (qsizetype i = 0; i < paths.size(); ++i) {
        int by = -2;
        QString seen;
        for (int c = 0; c < t.containers.size() && by < 0; ++c)
            if (seen = inContainer(paths.at(i), t.containers.at(c).folders); !seen.isEmpty()) by = c;
        if (by < 0 && !t.program.isEmpty()) {
            by = -1;
            seen = paths.at(i);
        }
        if (by == -2) {
            if (cannot) cannot->insert(paths.at(i), t.none() ? noTools() : q("Jellyfin can't see this folder, and only Jellyfin can look into films on this server."));
            continue;
        }
        if (!of.contains(by)) order << by;
        of[by] += QStringLiteral(" %1 %2").arg(QString::number(i), shellQuote(seen));
    }
    for (int by : std::as_const(order)) {
        const QString start = by < 0 ? QString() : QStringLiteral("%1 exec %2 ").arg(t.containers.at(by).docker, shellQuote(t.containers.at(by).id));
        commands << QStringLiteral("%1sh -c %2 x %3%4").arg(start, shellQuote(loop), shellQuote(by < 0 ? t.program : t.containers.at(by).program), of.value(by));
    }
    return commands.join(q("; "));
}

QHash<QString, QByteArray> answers(const QByteArray& output, const QStringList& paths)
{
    QHash<QString, QByteArray> h;
    for (qsizetype at = output.indexOf('\036'); at >= 0;) {
        const qsizetype next = output.indexOf('\036', at + 1), line = output.indexOf('\n', at);
        if (line > at) {
            bool ok = false;
            const int n = output.mid(at + 1, line - at - 1).trimmed().toInt(&ok);
            if (ok && n >= 0 && n < paths.size()) h.insert(paths.at(n), output.mid(line + 1, next < 0 ? -1 : next - line - 1));
        }
        at = next;
    }
    return h;
}

QString noTools() { return q("Nothing on this server can look into films. Jellyfin brings a program for that along, and so does ffmpeg: neither was found."); }

}  // namespace core::media
