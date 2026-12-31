#include "Library.h"

#include "CheckTimes.h"
#include "Naming.h"
#include "Nfo.h"
#include "SyncDisk.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUrl>

namespace core {

QString kindKey(Kind k)
{
    switch (k) {
    case Kind::Short: return QStringLiteral("short");
    case Kind::Stream: return QStringLiteral("stream");
    default: return QStringLiteral("video");
    }
}

Kind kindFromKey(const QString& key)
{
    if (key == QLatin1String("short")) return Kind::Short;
    if (key == QLatin1String("stream")) return Kind::Stream;
    return Kind::Video;
}

QString kindName(Kind k)
{
    switch (k) {
    case Kind::Short: return QStringLiteral("Shorts");
    case Kind::Stream: return QStringLiteral("Live Streams");
    default: return QStringLiteral("Videos");
    }
}

QString statusKey(Status s)
{
    switch (s) {
    case Status::Done: return QStringLiteral("done");
    case Status::Failed: return QStringLiteral("failed");
    case Status::Unavailable: return QStringLiteral("unavailable");
    case Status::Deleted: return QStringLiteral("deleted");
    default: return QStringLiteral("none");   // waiting and downloading aren't kept between runs
    }
}

Status statusFromKey(const QString& key)
{
    if (key == QLatin1String("done")) return Status::Done;
    if (key == QLatin1String("failed")) return Status::Failed;
    if (key == QLatin1String("unavailable")) return Status::Unavailable;
    if (key == QLatin1String("deleted")) return Status::Deleted;
    return Status::None;
}

QJsonObject ChannelOptions::toJson() const
{
    QJsonObject o;
    o[QLatin1String("folder")] = folder;
    o[QLatin1String("quality")] = quality;
    o[QLatin1String("format")] = format;
    o[QLatin1String("new_kinds")] = QJsonArray::fromStringList(newKinds);
    o[QLatin1String("subtitles")] = subtitles;
    o[QLatin1String("sponsors")] = sponsors;
    o[QLatin1String("keep_newest")] = keepNewest;
    o[QLatin1String("naming")] = naming;
    return o;
}

ChannelOptions ChannelOptions::fromJson(const QJsonObject& o, const ChannelOptions& d)
{
    ChannelOptions c = d;
    auto str = [&](const char* k, QString& v) { if (o.value(QLatin1String(k)).isString()) v = o.value(QLatin1String(k)).toString(); };
    str("folder", c.folder);
    str("quality", c.quality);
    str("format", c.format);
    str("subtitles", c.subtitles);
    str("sponsors", c.sponsors);
    str("naming", c.naming);
    if (c.naming != QLatin1String("title") && c.naming != QLatin1String("tv")) c.naming = d.naming;
    if (o.value(QLatin1String("new_kinds")).isArray()) {
        c.newKinds.clear();
        for (const QJsonValue& v : o.value(QLatin1String("new_kinds")).toArray()) c.newKinds << v.toString();
    }
    // The one option that deletes files: only a whole number from 1 on counts, and only the channel's own (never a default's).
    // Whatever else stands there means: every video stays.
    const int keep = o.value(QLatin1String("keep_newest")).toInt(0);
    c.keepNewest = keep >= 1 && keep <= 100000 ? keep : 0;
    static const QStringList qualities = {QStringLiteral("best"), QStringLiteral("2160"), QStringLiteral("1440"), QStringLiteral("1080"),
                                          QStringLiteral("720"), QStringLiteral("480"), QStringLiteral("audio")};
    if (!qualities.contains(c.quality)) c.quality = d.quality;
    if (c.format != QLatin1String("mkv") && c.format != QLatin1String("mp4")) c.format = d.format;
    if (c.sponsors != QLatin1String("keep") && c.sponsors != QLatin1String("chapters") && c.sponsors != QLatin1String("cut"))
        c.sponsors = d.sponsors;
    return c;
}

int Channel::count(Status s) const
{
    int n = 0;
    for (const Video& v : videos) n += v.status == s;
    return n;
}

int Channel::chosenCount() const
{
    int n = 0;
    for (const Video& v : videos) n += v.chosen && options.includes(v.kind);
    return n;
}

bool Channel::wants(const Video& v) const
{
    return v.chosen && options.includes(v.kind) && v.status != Status::Done && v.status != Status::Unavailable;
}

int Channel::toDownload() const
{
    int n = 0;
    for (const Video& v : videos) n += wants(v);
    return n;
}

qint64 Channel::bytesToDownload() const
{
    qint64 n = 0;
    for (const Video& v : videos)
        if (wants(v)) n += v.bytes;
    return n;
}

int Channel::leftOut(Kind k) const
{
    if (options.includes(k)) return 0;
    int n = 0;
    for (const Video& v : videos) n += v.kind == k;
    return n;
}

int setIncluded(Channel& c, const QStringList& kinds)
{
    const ChannelOptions before = c.options;
    c.options.newKinds = kinds;
    int n = 0;
    for (Video& v : c.videos) {
        const bool was = before.includes(v.kind), now = c.options.includes(v.kind);
        if (was == now || v.status == Status::Done || v.status == Status::Waiting || v.status == Status::Downloading) continue;
        bool chosen = v.chosen;
        if (now && (v.status == Status::None || v.status == Status::Failed)) chosen = v.byHand >= 0;
        else if (!now) chosen = false;
        if (chosen != v.chosen) {
            v.chosen = chosen;
            ++n;
        }
    }
    return n;
}

bool clearStatus(Video& v)
{
    if (v.status != Status::Failed && v.status != Status::Unavailable && v.status != Status::Deleted) return false;
    v.status = Status::None;
    v.note.clear();
    return true;
}

Video* Channel::find(const QString& videoId)
{
    for (Video& v : videos)
        if (v.id == videoId) return &v;
    return nullptr;
}

QString Channel::folder() const
{
    if (options.folder.isEmpty()) return {};
    return QDir(options.folder).filePath(naming::safeName(name.isEmpty() ? channelLabel(url) : name, 80));
}

MergeResult mergeUploads(Channel& c, const QList<Video>& uploads, bool markNew)
{
    MergeResult r;
    QHash<QString, Video> known;
    for (const Video& v : c.videos) known.insert(v.id, v);
    QList<Video> merged;
    for (Video v : uploads) {
        if (known.contains(v.id)) {
            Video k = known.take(v.id);
            if (!v.title.isEmpty()) k.title = v.title;   // titles change; what the app knows about the video stays
            if (!k.uploaded.isValid() || (k.status != Status::Done && v.uploaded.isValid())) k.uploaded = v.uploaded;
            if (k.seconds == 0) k.seconds = v.seconds;
            k.isNew = false;
            merged << k;
        } else {
            v.isNew = markNew;
            if (v.bytes <= 0) v.bytes = estimateBytes(v.seconds, c.options.quality);
            v.chosen = c.options.newKinds.contains(kindKey(v.kind));
            ++r.added;
            r.chosen += v.chosen;
            merged << v;
        }
    }
    for (const Video& gone : std::as_const(known)) merged << gone;   // gone from YouTube: kept in the list
    std::stable_sort(merged.begin(), merged.end(), [](const Video& a, const Video& b) { return a.uploaded > b.uploaded; });
    c.videos = merged;
    return r;
}

QStringList sinceLastCheck(const Channel& c, const QList<Video>& uploads)
{
    if (!c.lastChecked.isValid()) return {};
    QSet<QString> known;
    for (const Video& v : c.videos) known.insert(v.id);
    const QDate from = c.lastChecked.toLocalTime().date().addDays(-2);       // (dates are the uploader's, and days only)
    QStringList ids;
    for (qsizetype i = 0; i < uploads.size(); ++i) {
        const Video& v = uploads.at(i);
        if (known.contains(v.id)) continue;
        bool fresh = v.uploaded.isValid() && v.uploaded >= from;
        if (!v.uploaded.isValid())                                           // (Shorts have no date): listed before one that was known
            for (qsizetype n = i + 1; n < uploads.size() && !fresh; ++n) fresh = uploads.at(n).kind == v.kind && known.contains(uploads.at(n).id);
        if (fresh) ids << v.id;
    }
    return ids;
}

int findExisting(Channel& c)
{
    const QString dir = c.folder();
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) return 0;
    static const QStringList kVideoExts = {QStringLiteral("mkv"), QStringLiteral("mp4"), QStringLiteral("webm"),
                                           QStringLiteral("m4a"), QStringLiteral("mp3"), QStringLiteral("opus"),
                                           QStringLiteral("mov"), QStringLiteral("avi")};
    static const QRegularExpression idInName(QStringLiteral("\\[([A-Za-z0-9_-]{11})\\]"));
    QHash<QString, QString> found;   // id -> file
    QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo fi(it.next());
        if (!kVideoExts.contains(fi.suffix().toLower())) continue;
        QRegularExpressionMatchIterator all = idInName.globalMatch(fi.completeBaseName());
        QString id;
        while (all.hasNext()) id = all.next().captured(1);   // the last [id] in the name
        // A file named by its title only: its .nfo tells the id.
        if (id.isEmpty()) id = nfo::youtubeIdOf(fi.absoluteDir().filePath(fi.completeBaseName() + QStringLiteral(".nfo")));
        if (!id.isEmpty()) found.insert(id, fi.absoluteFilePath());
    }
    int changed = 0;
    for (Video& v : c.videos) {
        const auto f = found.constFind(v.id);
        if (f == found.cend()) continue;
        if (v.status != Status::Done || v.file != *f) {
            v.status = Status::Done;
            v.file = *f;
            v.note.clear();
            v.chosen = true;
            v.bytes = QFileInfo(*f).size();
            ++changed;
        }
    }
    return changed;
}

int findMissing(Channel& c)
{
    // The library folder itself out of reach (a drive unplugged, a share offline) isn't a deletion: nothing changes.
    const QString root = c.options.folder;
    if (root.isEmpty() || !QFileInfo(root).isDir()) return 0;
    int n = 0;
    for (Video& v : c.videos) {
        if (v.status != Status::Done) continue;
        if (!v.file.isEmpty() && QFileInfo::exists(v.file)) continue;
        v.note = v.file.isEmpty() ? QStringLiteral("Deleted from the library folder. Tick it to download it again.")
                                  : QStringLiteral("Deleted from the library folder (it was %1). Tick it to download it again.")
                                        .arg(QDir::toNativeSeparators(v.file));
        v.status = Status::Deleted;
        v.chosen = false;
        v.byHand = -1;
        v.file.clear();
        ++n;
    }
    return n;
}

void applyOutcome(Channel& c, const QString& videoId, const Outcome& o)
{
    Video* v = c.find(videoId);
    if (!v) return;
    switch (o.code) {
    case Outcome::Ok:
        v->status = Status::Done;
        v->note.clear();
        if (!o.file.isEmpty()) v->file = o.file;
        if (!o.title.isEmpty()) v->title = o.title;
        if (o.uploaded.isValid()) v->uploaded = o.uploaded;
        if (o.seconds > 0) v->seconds = o.seconds;
        if (o.bytes > 0) v->bytes = o.bytes;
        break;
    default:
        // Download Again that failed: the file from before is still there, so the video stays downloaded.
        if (!v->file.isEmpty() && QFileInfo::exists(v->file)) {
            v->status = Status::Done;
            v->note = QStringLiteral("It couldn't be downloaded again, so the file from before stays. %1").arg(o.error);
            break;
        }
        v->status = o.code == Outcome::Unavailable ? Status::Unavailable : Status::Failed;
        v->note = o.error;
        if (o.code == Outcome::Unavailable) v->chosen = false;   // it can't be downloaded: a tick would say it's coming
    }
}

void choose(Video& v, bool on)
{
    v.chosen = on;
    v.byHand = on ? 1 : -1;
    if (on) clearStatus(v);
}

std::function<bool(const QString&, bool)>& remover()
{
    static std::function<bool(const QString&, bool)> r = [](const QString& file, bool orForGood) { return QFile::moveToTrash(file) || (orForGood && QFile::remove(file)); };
    return r;
}

namespace {
// "<folder>/<name without extension>": what a video and the files beside it share.
QString stemOf(const QString& file)
{
    const QFileInfo fi(file);
    return QDir::cleanPath(fi.absolutePath()) + QLatin1Char('/') + fi.completeBaseName();
}

// Only a video inside the channel's own folder that is surely this one: named with its id, or (named by the title only) with
// its id in the .nfo beside it.
bool surelyOwn(const Video& v, const QString& root)
{
    const QFileInfo fi(v.file);
    if (root.isEmpty() || v.id.isEmpty() || !fi.isFile() || !QDir::cleanPath(fi.absoluteFilePath()).startsWith(root + QLatin1Char('/'))) return false;
    const QString base = fi.completeBaseName();
    return base.contains(QLatin1Char('[') + v.id + QLatin1Char(']')) || nfo::youtubeIdOf(fi.absoluteDir().filePath(base + QStringLiteral(".nfo"))) == v.id;
}

// What was saved beside a video: "<name>.nfo", "<name>.en.srt", "<name>-thumb.jpg"... Never "<name>.5.mkv" or
// "<name> (2024-06-12).mkv", which are other videos.
QStringList filesBeside(const QString& video)
{
    static const QRegularExpression own(QStringLiteral("^(\\.nfo|\\.info\\.json|\\.description|(-thumb)?\\.(jpe?g|png|webp)|"
                                                       "(\\.[a-z]{2,3}([-_][a-z0-9]+)*)?\\.(srt|vtt|ass|ssa|lrc|ttml))$"),
                                        QRegularExpression::CaseInsensitiveOption);
    const QFileInfo fi(video);
    const QString base = fi.completeBaseName();
    QStringList out;
    for (const QFileInfo& sib : fi.absoluteDir().entryInfoList(QDir::Files))
        if (sib.fileName().startsWith(base) && own.match(sib.fileName().mid(base.size())).hasMatch()) out << sib.absoluteFilePath();
    return out;
}
}  // namespace

QList<const Video*> pastNewest(const Channel& c, int keep)
{
    if (keep <= 0) return {};
    QList<const Video*> done;
    for (const Video& v : c.videos)
        if (v.status == Status::Done && !v.file.isEmpty() && v.uploaded.isValid()) done << &v;   // (no date: it may be a new one)
    std::stable_sort(done.begin(), done.end(), [](const Video* a, const Video* b) { return a->uploaded > b->uploaded; });
    const QString root = c.folder().isEmpty() ? QString() : QDir::cleanPath(c.folder());
    QList<const Video*> past;
    QSet<QString> staying;
    int there = 0;
    for (const Video* v : std::as_const(done)) {
        if (there < keep) {
            staying << stemOf(v->file);
            there += QFileInfo::exists(v->file);   // one deleted by hand takes nobody's place
        } else if (!staying.contains(stemOf(v->file)) && surelyOwn(*v, root)) {
            past << v;
        }
    }
    return past;
}

QStringList keepNewest(Channel& c, QStringList* stuck)
{
    QStringList deleted;
    const int keep = c.options.keepNewest;
    const QString root = QDir::cleanPath(c.folder());
    qint64 binned = 0;                                       // (Windows deletes for good what is too big for the Recycle Bin)
    for (const Video* old : pastNewest(c, keep)) {
        Video* v = c.find(old->id);
        if (v != old) continue;
        const QFileInfo fi(v->file);
        const QStringList beside = filesBeside(v->file);
        // The video first: while it can't go (a player has it open), everything of it stays, for the next time.
        qint64 size = fi.size();
        for (const QString& f : beside) size += QFileInfo(f).size();
        const qint64 room = sync::binRoom()(fi.absoluteFilePath());
        if ((room >= 0 && binned + size > room) || !remover()(fi.absoluteFilePath(), false)) {
            if (stuck) *stuck << v->title;
            continue;
        }
        binned += size;
        for (const QString& f : beside) remover()(f, false);
        // A video in a folder of its own (title naming): its poster goes too, and the folder once it's empty.
        const QDir dir = fi.absoluteDir();
        if (dir.dirName() == fi.completeBaseName() && QDir::cleanPath(dir.absolutePath()) != root) {
            if (const QString poster = dir.filePath(QStringLiteral("poster.jpg")); QFileInfo::exists(poster)) remover()(poster, false);
            QDir().rmdir(dir.absolutePath());   // (only an empty one)
        }
        deleted << v->title;
        v->status = Status::None;
        v->chosen = false;
        v->byHand = -1;
        v->file.clear();
        v->note = keep == 1 ? QStringLiteral("Deleted to keep only the newest video.") : QStringLiteral("Deleted to keep only the newest %1 videos.").arg(keep);
    }
    return deleted;
}

QJsonObject Channel::toJson() const
{
    QJsonObject o;
    o[QLatin1String("id")] = id;
    o[QLatin1String("name")] = name;
    o[QLatin1String("handle")] = handle;
    o[QLatin1String("url")] = url;
    o[QLatin1String("description")] = description;
    o[QLatin1String("avatar_url")] = avatarUrl;
    o[QLatin1String("banner_url")] = bannerUrl;
    o[QLatin1String("options")] = options.toJson();
    if (lastChecked.isValid()) o[QLatin1String("last_checked")] = lastChecked.toUTC().toString(Qt::ISODate);
    if (lastFound >= 0) o[QLatin1String("last_found")] = lastFound;
    if (!checkPlan.isEmpty()) o[QLatin1String("check")] = checkPlan;
    if (checkSince.isValid()) o[QLatin1String("check_since")] = checkSince.toUTC().toString(Qt::ISODate);
    if (newVideos != NewVideos::AsBefore) o[QLatin1String("new_videos")] = newVideos == NewVideos::Download ? QStringLiteral("download") : QStringLiteral("tick");
    if (!toLoad.isEmpty()) o[QLatin1String("to_load")] = QJsonArray::fromStringList(toLoad);
    QJsonArray vs;
    for (const Video& v : videos) {
        QJsonObject x;
        x[QLatin1String("id")] = v.id;
        x[QLatin1String("title")] = v.title;
        x[QLatin1String("uploaded")] = v.uploaded.toString(Qt::ISODate);
        x[QLatin1String("seconds")] = v.seconds;
        x[QLatin1String("kind")] = kindKey(v.kind);
        x[QLatin1String("bytes")] = double(v.bytes);
        x[QLatin1String("chosen")] = v.chosen;
        x[QLatin1String("status")] = statusKey(v.status);
        if (v.byHand) x[QLatin1String("by_hand")] = v.byHand > 0;
        if (!v.note.isEmpty()) x[QLatin1String("note")] = v.note;
        if (!v.file.isEmpty()) x[QLatin1String("file")] = v.file;
        vs.append(x);
    }
    o[QLatin1String("videos")] = vs;
    return o;
}

Channel Channel::fromJson(const QJsonObject& o, const ChannelOptions& defaults)
{
    Channel c;
    c.id = o.value(QLatin1String("id")).toString();
    c.name = o.value(QLatin1String("name")).toString();
    c.handle = o.value(QLatin1String("handle")).toString();
    c.url = o.value(QLatin1String("url")).toString();
    c.description = o.value(QLatin1String("description")).toString();
    c.avatarUrl = o.value(QLatin1String("avatar_url")).toString();
    c.bannerUrl = o.value(QLatin1String("banner_url")).toString();
    c.options = ChannelOptions::fromJson(o.value(QLatin1String("options")).toObject(), defaults);
    c.lastChecked = QDateTime::fromString(o.value(QLatin1String("last_checked")).toString(), Qt::ISODate);
    c.lastFound = o.value(QLatin1String("last_found")).toInt(-1);
    c.checkPlan = times::Plan::of(o.value(QLatin1String("check")).toString()).text();
    c.checkSince = QDateTime::fromString(o.value(QLatin1String("check_since")).toString(), Qt::ISODate);
    const QString news = o.value(QLatin1String("new_videos")).toString();
    c.newVideos = news == QLatin1String("download") ? NewVideos::Download : news == QLatin1String("tick") ? NewVideos::Tick : NewVideos::AsBefore;
    for (const QJsonValue& x : o.value(QLatin1String("to_load")).toArray())
        if (const QString one = x.toString(); !one.isEmpty()) c.toLoad << one;
    for (const QJsonValue& xv : o.value(QLatin1String("videos")).toArray()) {
        const QJsonObject x = xv.toObject();
        Video v;
        v.id = x.value(QLatin1String("id")).toString();
        if (v.id.isEmpty()) continue;
        v.title = x.value(QLatin1String("title")).toString();
        v.uploaded = QDate::fromString(x.value(QLatin1String("uploaded")).toString(), Qt::ISODate);
        v.seconds = x.value(QLatin1String("seconds")).toInt();
        v.kind = kindFromKey(x.value(QLatin1String("kind")).toString());
        v.bytes = qint64(x.value(QLatin1String("bytes")).toDouble());
        v.chosen = x.value(QLatin1String("chosen")).toBool();
        v.status = statusFromKey(x.value(QLatin1String("status")).toString());
        if (x.contains(QLatin1String("by_hand"))) v.byHand = x.value(QLatin1String("by_hand")).toBool() ? 1 : -1;
        if (v.status == Status::Unavailable) v.chosen = false;   // (lists saved before 2026-12-30 kept the tick)
        v.note = x.value(QLatin1String("note")).toString();
        v.file = x.value(QLatin1String("file")).toString();
        c.videos << v;
    }
    return c;
}

QList<Channel> loadChannels(const QString& path, const ChannelOptions& defaults)
{
    QList<Channel> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return out;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    for (const QJsonValue& v : root.value(QLatin1String("channels")).toArray()) {
        Channel c = Channel::fromJson(v.toObject(), defaults);
        if (!c.id.isEmpty()) out << c;
    }
    return out;
}

bool saveChannels(const QString& path, const QList<Channel>& channels)
{
    QJsonArray list;
    for (const Channel& c : channels) list.append(c.toJson());
    QJsonObject root;
    root[QLatin1String("version")] = 1;
    root[QLatin1String("channels")] = list;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return f.commit();
}

qint64 estimateBytes(int seconds, const QString& quality)
{
    double bps = 520000;   // 1080p, bytes per second
    if (quality == QLatin1String("best") || quality == QLatin1String("2160")) bps = 2100000;
    else if (quality == QLatin1String("1440")) bps = 1100000;
    else if (quality == QLatin1String("720")) bps = 260000;
    else if (quality == QLatin1String("480")) bps = 140000;
    else if (quality == QLatin1String("audio")) bps = 16000;
    return qint64(qMax(0, seconds) * bps);
}

QString channelUrl(const QString& pasted)
{
    QString t = pasted.trimmed();
    if (t.isEmpty()) return {};
    static const QRegularExpression bareHandle(QStringLiteral("^@[A-Za-z0-9._-]{3,30}$"));
    if (bareHandle.match(t).hasMatch()) return QStringLiteral("https://www.youtube.com/") + t;
    if (!t.contains(QLatin1String("://"))) t.prepend(QStringLiteral("https://"));
    const QUrl u(t);
    const QString host = u.host().toLower();
    if (host != QLatin1String("youtube.com") && !host.endsWith(QLatin1String(".youtube.com"))) return {};
    const QStringList parts = u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return {};
    const QString first = parts.first();
    static const QRegularExpression handle(QStringLiteral("^@[A-Za-z0-9._%-]{1,100}$"));
    static const QRegularExpression channelId(QStringLiteral("^UC[A-Za-z0-9_-]{22}$"));
    if (handle.match(first).hasMatch()) return QStringLiteral("https://www.youtube.com/") + first;
    if (parts.size() >= 2) {
        if (first == QLatin1String("channel") && channelId.match(parts.at(1)).hasMatch())
            return QStringLiteral("https://www.youtube.com/channel/") + parts.at(1);
        if (first == QLatin1String("c") || first == QLatin1String("user"))
            return QStringLiteral("https://www.youtube.com/%1/%2").arg(first, parts.at(1));
    }
    return {};
}

QString channelLabel(const QString& url)
{
    const QStringList parts = QUrl(url).path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    return parts.isEmpty() ? QString() : parts.last();
}

}  // namespace core
