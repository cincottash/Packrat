#include "Jellyfin.h"

#include "Format.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace core::jelly {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString str(const QJsonObject& o, const char* key) { return o.value(QLatin1String(key)).toString(); }
int num(const QJsonObject& o, const char* key, int none = 0) { return o.value(QLatin1String(key)).toInt(none); }
qint64 big(const QJsonObject& o, const char* key) { return qint64(o.value(QLatin1String(key)).toDouble()); }
bool yes(const QJsonObject& o, const char* key, bool none = false) { return o.value(QLatin1String(key)).toBool(none); }
QStringList texts(const QJsonValue& v)
{
    QStringList l;
    for (const QJsonValue& x : v.toArray())
        if (!x.toString().isEmpty()) l << x.toString();
    return l;
}
QJsonArray rows(const QJsonDocument& d) { return d.isArray() ? d.array() : d.object().value(QLatin1String("Items")).toArray(); }

QString many(qint64 n, const char* one, const char* more) { return core::fmt::countOf(n, q(one), q(more)); }

// "2160p" and the like, by the picture's width: a wide film has fewer lines than its name says.
QString sizeName(int width, int height)
{
    if (width <= 0) return {};
    if (width > 3400 || height > 1900) return q("4K");
    if (width > 2200 || height > 1300) return q("1440p");
    if (width > 1700 || height > 900) return q("1080p");
    if (width > 1100 || height > 680) return q("720p");
    if (height > 500) return q("576p");
    return q("480p");
}

QString soundOf(const Stream& s)
{
    const QString channels = s.channels == 1 ? q("Mono") : s.channels == 2 ? q("Stereo") : s.channels == 6 ? q("5.1") : s.channels == 8 ? q("7.1") : s.channels == 7 ? q("6.1") : QString();
    QStringList l;
    if (!s.language.isEmpty() && s.language != QLatin1String("und")) l << language(s.language) + QLatin1Char(',');
    l << codecName(s.codec);
    if (!channels.isEmpty()) l << channels;
    return l.join(QLatin1Char(' '));
}

const Stream* videoOf(const Item& i)
{
    for (const Stream& s : i.streams)
        if (s.type == QLatin1String("Video")) return &s;
    return nullptr;
}

QString joined(const QStringList& l)          // "HEVC video and DTS sound"
{
    if (l.size() < 2) return l.join(QString());
    return QStringLiteral("%1 and %2").arg(l.mid(0, l.size() - 1).join(q(", ")), l.last());
}

// "2:00 AM": as this computer writes a time.
QString timeOfDay(qint64 ticks)
{
    const int minutes = int(ticks / kTicks / 60) % (24 * 60);
    return QLocale::system().toString(QTime(minutes / 60, minutes % 60), QLocale::ShortFormat);
}

// "Early Films (1902)": "Early Films". A show or movie that wasn't matched is called like its folder; its year is told beside it.
QString withoutYear(const QString& name, int year)
{
    static const QRegularExpression end(q("\\s*\\(((?:18|19|20)\\d\\d)\\)$"));
    const auto m = end.match(name);
    return m.hasMatch() && m.capturedStart() > 0 && (year <= 0 || m.captured(1).toInt() == year) ? name.left(m.capturedStart()) : name;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Reading

QDateTime parseDate(const QString& text)
{
    if (text.size() < 19) return {};
    QDateTime t = QDateTime::fromString(text.left(19), Qt::ISODate);       // (seven digits of a second: not needed)
    if (!t.isValid() || t.date().year() < 1880) return {};
    t.setTimeZone(QTimeZone::utc());
    return t;
}

bool Item::plays() const
{
    return !folder && (type == QLatin1String("Movie") || type == QLatin1String("Episode") || type == QLatin1String("Video") || type == QLatin1String("MusicVideo")
                       || type == QLatin1String("Audio") || type == QLatin1String("Trailer") || type == QLatin1String("Recording") || type == QLatin1String("AudioBook"));
}

Stream parseStream(const QJsonObject& s)
{
    Stream one;
    one.type = str(s, "Type");
    one.codec = str(s, "Codec").toLower();
    one.language = str(s, "Language").toLower();
    one.title = str(s, "Title");
    one.range = str(s, "VideoRangeType");
    if (one.range.isEmpty() || one.range == QLatin1String("Unknown")) one.range = str(s, "VideoRange");
    one.width = num(s, "Width");
    one.height = num(s, "Height");
    one.channels = num(s, "Channels");
    one.bits = num(s, "BitDepth");
    one.bitRate = big(s, "BitRate");
    one.frames = s.value(QLatin1String("RealFrameRate")).toDouble();
    if (one.frames <= 0) one.frames = s.value(QLatin1String("AverageFrameRate")).toDouble();
    one.text = yes(s, "IsTextSubtitleStream");
    one.external = yes(s, "IsExternal");
    one.forced = yes(s, "IsForced");
    one.first = yes(s, "IsDefault");
    one.index = s.value(QLatin1String("Index")).toInt(-1);
    one.address = str(s, "DeliveryUrl");
    return one;
}

Item parseItem(const QJsonObject& o)
{
    Item i;
    i.id = str(o, "Id");
    i.type = str(o, "Type");
    i.name = str(o, "Name");
    i.series = str(o, "SeriesName");
    i.seriesId = str(o, "SeriesId");
    i.seasonId = str(o, "SeasonId");
    i.album = str(o, "Album");
    i.albumId = str(o, "AlbumId");
    i.artist = str(o, "AlbumArtist");
    if (i.artist.isEmpty()) i.artist = texts(o.value(QLatin1String("Artists"))).join(q(", "));
    i.year = num(o, "ProductionYear");
    if (i.type == QLatin1String("Series") || i.type == QLatin1String("Movie")) i.name = withoutYear(i.name, i.year);
    i.series = withoutYear(i.series, 0);
    i.season = num(o, "ParentIndexNumber", -1);
    i.episode = num(o, "IndexNumber", -1);
    i.episodeEnd = num(o, "IndexNumberEnd", -1);
    i.ticks = big(o, "RunTimeTicks");
    i.folder = yes(o, "IsFolder");
    i.children = num(o, "ChildCount");
    i.rating = o.value(QLatin1String("CommunityRating")).toDouble();
    i.age = str(o, "OfficialRating");
    i.overview = str(o, "Overview").trimmed();
    i.path = str(o, "Path");
    i.container = str(o, "Container");
    i.status = str(o, "Status");
    i.collection = str(o, "CollectionType");
    i.genres = texts(o.value(QLatin1String("Genres")));
    i.added = parseDate(str(o, "DateCreated"));
    i.premiered = parseDate(str(o, "PremiereDate"));
    const QJsonObject own = o.value(QLatin1String("UserData")).toObject();
    i.at = big(own, "PlaybackPositionTicks");
    i.empty = i.type == QLatin1String("BoxSet") && o.contains(QLatin1String("ChildCount")) && i.children == 0;
    i.played = yes(own, "Played") && !i.empty;
    i.favorite = yes(own, "IsFavorite");
    i.unplayed = num(own, "UnplayedItemCount");
    i.lastPlayed = parseDate(str(own, "LastPlayedDate"));
    for (const QJsonValue& v : o.value(QLatin1String("People")).toArray()) {
        const QJsonObject p = v.toObject();
        const QString kind = str(p, "Type"), name = str(p, "Name");
        if (name.isEmpty()) continue;
        const QString pictureTag = str(p, "PrimaryImageTag"), id = str(p, "Id");
        i.people << Person{id, name, str(p, "Role").isEmpty() ? kind : str(p, "Role"), pictureTag.isEmpty() ? Picture() : Picture{id, q("Primary"), pictureTag}};
        if (kind == QLatin1String("Director") && !i.directors.contains(name)) i.directors << name;
        if ((kind == QLatin1String("Actor") || kind == QLatin1String("GuestStar")) && !i.cast.contains(name)) i.cast << name;
    }
    for (const QJsonValue& v : o.value(QLatin1String("Studios")).toArray()) i.studios << str(v.toObject(), "Name");
    const QJsonObject ids = o.value(QLatin1String("ProviderIds")).toObject();
    for (auto it = ids.begin(); it != ids.end(); ++it)
        if (!it.value().toString().isEmpty()) i.ids.insert(it.key(), it.value().toString());

    QJsonArray streams = o.value(QLatin1String("MediaStreams")).toArray();
    const QJsonArray sources = o.value(QLatin1String("MediaSources")).toArray();
    if (!sources.isEmpty()) {
        const QJsonObject s = sources.first().toObject();
        i.size = big(s, "Size");
        i.bitRate = big(s, "Bitrate");
        if (i.container.isEmpty()) i.container = str(s, "Container");
        if (streams.isEmpty()) streams = s.value(QLatin1String("MediaStreams")).toArray();
        if (i.path.isEmpty()) i.path = str(s, "Path");
    }
    for (const QJsonValue& v : std::as_const(streams)) {
        i.streams << parseStream(v.toObject());
    }

    // Its pictures: a poster, and a wide one. What it has none of itself is its series' or album's.
    const QJsonObject tags = o.value(QLatin1String("ImageTags")).toObject();
    const QString primary = str(tags, "Primary");
    const QStringList backdrops = texts(o.value(QLatin1String("BackdropImageTags")));
    const Picture own1 = primary.isEmpty() ? Picture() : Picture{i.id, q("Primary"), primary};
    i.posterShape = o.value(QLatin1String("PrimaryImageAspectRatio")).toDouble();
    const QString seriesTag = str(o, "SeriesPrimaryImageTag"), albumTag = str(o, "AlbumPrimaryImageTag");
    const Picture ofSeries = seriesTag.isEmpty() || i.seriesId.isEmpty() ? Picture() : Picture{i.seriesId, q("Primary"), seriesTag};
    const bool episode = i.type == QLatin1String("Episode");
    i.poster = episode && !ofSeries.isNull() ? ofSeries : own1;
    if (i.poster.isNull() && !albumTag.isEmpty() && !i.albumId.isEmpty()) i.poster = {i.albumId, q("Primary"), albumTag};
    if (i.poster.isNull()) i.poster = ofSeries;
    const QStringList parentBackdrops = texts(o.value(QLatin1String("ParentBackdropImageTags")));
    if (episode && !own1.isNull()) i.wide = own1;
    else if (const QString thumb = str(tags, "Thumb"); !thumb.isEmpty()) i.wide = {i.id, q("Thumb"), thumb};
    else if (!backdrops.isEmpty()) i.wide = {i.id, q("Backdrop"), backdrops.first()};
    else if (const QString parent = str(o, "ParentThumbImageTag"); !parent.isEmpty()) i.wide = {str(o, "ParentThumbItemId"), q("Thumb"), parent};
    else if (!parentBackdrops.isEmpty()) i.wide = {str(o, "ParentBackdropItemId"), q("Backdrop"), parentBackdrops.first()};
    else i.wide = i.poster;
    return i;
}

Items parseItems(const QJsonDocument& d)
{
    Items l;
    for (const QJsonValue& v : rows(d)) {
        const Item i = parseItem(v.toObject());
        if (!i.id.isEmpty()) l.items << i;
    }
    l.total = qMax(int(l.items.size()), num(d.object(), "TotalRecordCount"));
    return l;
}

Session parseSession(const QJsonObject& o)
{
    Session s;
    s.id = str(o, "Id");
    s.user = str(o, "UserName");
    s.userId = str(o, "UserId");
    s.client = str(o, "Client");
    s.version = str(o, "ApplicationVersion");
    s.device = str(o, "DeviceName");
    s.deviceId = str(o, "DeviceId");
    s.address = str(o, "RemoteEndPoint");
    s.active = parseDate(str(o, "LastActivityDate"));
    s.control = yes(o, "SupportsRemoteControl");
    s.message = texts(o.value(QLatin1String("SupportedCommands"))).contains(QLatin1String("DisplayMessage"));
    s.playsVideo = texts(o.value(QLatin1String("PlayableMediaTypes"))).contains(QLatin1String("Video"));
    const QJsonObject playing = o.value(QLatin1String("NowPlayingItem")).toObject();
    s.on = !playing.isEmpty();
    if (!s.on) return s;
    s.item = parseItem(playing);
    const QJsonObject state = o.value(QLatin1String("PlayState")).toObject();
    s.at = big(state, "PositionTicks");
    s.paused = yes(state, "IsPaused");
    s.method = str(state, "PlayMethod");
    const QJsonObject t = o.value(QLatin1String("TranscodingInfo")).toObject();
    if (!t.isEmpty()) {
        s.reasons = texts(t.value(QLatin1String("TranscodeReasons")));
        s.videoAsIs = yes(t, "IsVideoDirect", true);
        s.soundAsIs = yes(t, "IsAudioDirect", true);
        s.toVideo = str(t, "VideoCodec");
        s.toSound = str(t, "AudioCodec");
        s.bitRate = big(t, "Bitrate");
        s.card = str(t, "HardwareAccelerationType");
        if (s.card == QLatin1String("none")) s.card.clear();
        if (t.value(QLatin1String("CompletionPercentage")).isDouble()) s.converted = t.value(QLatin1String("CompletionPercentage")).toDouble() / 100;
    }
    return s;
}

QList<Session> parseSessions(const QJsonDocument& d)
{
    QList<Session> l;
    for (const QJsonValue& v : rows(d)) l << parseSession(v.toObject());
    std::stable_sort(l.begin(), l.end(), [](const Session& a, const Session& b) { return a.on != b.on ? a.on : a.on ? a.id < b.id : a.active > b.active; });
    return l;
}

User parseUser(const QJsonObject& o)
{
    User u;
    u.id = str(o, "Id");
    u.name = str(o, "Name");
    u.password = yes(o, "HasPassword");
    u.seen = parseDate(str(o, "LastActivityDate"));
    if (!u.seen.isValid()) u.seen = parseDate(str(o, "LastLoginDate"));
    const QJsonObject p = o.value(QLatin1String("Policy")).toObject();
    u.admin = yes(p, "IsAdministrator");
    u.off = yes(p, "IsDisabled");
    u.hidden = yes(p, "IsHidden");
    u.everyLibrary = yes(p, "EnableAllFolders", true);
    u.libraries = texts(p.value(QLatin1String("EnabledFolders")));
    u.all = o;
    return u;
}

QList<User> parseUsers(const QJsonDocument& d)
{
    QList<User> l;
    for (const QJsonValue& v : rows(d)) l << parseUser(v.toObject());
    std::sort(l.begin(), l.end(), [](const User& a, const User& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return l;
}

QList<Library> parseLibraries(const QJsonDocument& d)
{
    QList<Library> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject();
        Library x;
        x.id = str(o, "ItemId");
        x.name = str(o, "Name");
        x.kind = str(o, "CollectionType");
        x.folders = texts(o.value(QLatin1String("Locations")));
        // (RefreshProgress comes only while it is scanned)
        if (o.value(QLatin1String("RefreshProgress")).isDouble() && str(o, "RefreshStatus") != QLatin1String("Idle")) x.progress = o.value(QLatin1String("RefreshProgress")).toDouble() / 100;
        x.options = o.value(QLatin1String("LibraryOptions")).toObject();
        l << x;
    }
    std::sort(l.begin(), l.end(), [](const Library& a, const Library& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return l;
}

QList<Task> parseTasks(const QJsonDocument& d)
{
    QList<Task> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject();
        if (yes(o, "IsHidden")) continue;
        Task t;
        t.id = str(o, "Id");
        t.key = str(o, "Key");
        t.name = str(o, "Name");
        t.about = str(o, "Description");
        t.group = str(o, "Category");
        t.running = str(o, "State") != QLatin1String("Idle");
        t.stopping = str(o, "State") == QLatin1String("Cancelling");
        if (o.value(QLatin1String("CurrentProgressPercentage")).isDouble()) t.progress = o.value(QLatin1String("CurrentProgressPercentage")).toDouble() / 100;
        const QJsonObject last = o.value(QLatin1String("LastExecutionResult")).toObject();
        t.ended = str(last, "Status");
        t.error = str(last, "ErrorMessage");
        t.from = parseDate(str(last, "StartTimeUtc"));
        t.to = parseDate(str(last, "EndTimeUtc"));
        t.triggers = o.value(QLatin1String("Triggers")).toArray();
        l << t;
    }
    std::stable_sort(l.begin(), l.end(), [](const Task& a, const Task& b) { return a.group != b.group ? a.group < b.group : a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return l;
}

QList<Device> parseDevices(const QJsonDocument& d)
{
    QList<Device> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject();
        Device x;
        x.id = str(o, "Id");
        x.name = str(o, "CustomName").isEmpty() ? str(o, "Name") : str(o, "CustomName");
        x.app = str(o, "AppName");
        x.version = str(o, "AppVersion");
        x.user = str(o, "LastUserName");
        x.userId = str(o, "LastUserId");
        x.seen = parseDate(str(o, "DateLastActivity"));
        l << x;
    }
    std::stable_sort(l.begin(), l.end(), [](const Device& a, const Device& b) { return a.seen > b.seen; });
    return l;
}

QList<Event> parseEvents(const QJsonDocument& d)
{
    QList<Event> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject();
        Event e;
        e.id = big(o, "Id");
        e.text = str(o, "Name");
        e.more = str(o, "ShortOverview").isEmpty() ? str(o, "Overview") : str(o, "ShortOverview");
        e.type = str(o, "Type");
        e.userId = str(o, "UserId");
        e.item = str(o, "ItemId");
        e.level = str(o, "Severity");
        e.at = parseDate(str(o, "Date"));
        l << e;
    }
    return l;
}

QList<Plugin> parsePlugins(const QJsonDocument& d)
{
    QList<Plugin> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject();
        l << Plugin{str(o, "Id"), str(o, "Name"), str(o, "Version"), str(o, "Description"), str(o, "Status"), yes(o, "CanUninstall")};
    }
    std::sort(l.begin(), l.end(), [](const Plugin& a, const Plugin& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return l;
}

QList<Package> parsePackages(const QJsonDocument& d)
{
    QList<Package> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject();
        Package p;
        p.id = str(o, "guid");
        p.name = str(o, "name");
        p.about = str(o, "overview").trimmed();
        p.more = str(o, "description").trimmed();
        p.owner = str(o, "owner");
        p.group = str(o, "category");
        for (const QJsonValue& x : o.value(QLatin1String("versions")).toArray()) {
            const QJsonObject w = x.toObject();
            p.versions << Package::Version{str(w, "version"), str(w, "targetAbi"), str(w, "changelog").trimmed(), str(w, "repositoryName"), str(w, "repositoryUrl"), parseDate(str(w, "timestamp"))};
        }
        if (!p.versions.isEmpty()) l << p;
    }
    std::sort(l.begin(), l.end(), [](const Package& a, const Package& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return l;
}

QList<Repository> parseRepositories(const QJsonDocument& d)
{
    QList<Repository> l;
    for (const QJsonValue& v : rows(d)) l << Repository{str(v.toObject(), "Name"), str(v.toObject(), "Url"), yes(v.toObject(), "Enabled", true)};
    return l;
}

QList<Key> parseKeys(const QJsonDocument& d)
{
    QList<Key> l;
    for (const QJsonValue& v : rows(d)) l << Key{str(v.toObject(), "AccessToken"), str(v.toObject(), "AppName"), parseDate(str(v.toObject(), "DateCreated"))};
    std::stable_sort(l.begin(), l.end(), [](const Key& a, const Key& b) { return a.made > b.made; });
    return l;
}

QList<LogFile> parseLogs(const QJsonDocument& d)
{
    QList<LogFile> l;
    for (const QJsonValue& v : rows(d)) l << LogFile{str(v.toObject(), "Name"), big(v.toObject(), "Size"), parseDate(str(v.toObject(), "DateModified"))};
    std::stable_sort(l.begin(), l.end(), [](const LogFile& a, const LogFile& b) { return a.changed > b.changed; });
    return l;
}

QList<Backup> parseBackups(const QJsonDocument& d)
{
    QList<Backup> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject(), w = o.value(QLatin1String("Options")).toObject();
        Backup b;
        b.path = str(o, "Path");
        b.version = str(o, "ServerVersion");
        b.made = parseDate(str(o, "DateCreated"));
        if (yes(w, "Database")) b.holds << q("Settings and Users");
        if (yes(w, "Metadata")) b.holds << q("Pictures and Facts");
        if (yes(w, "Subtitles")) b.holds << q("Subtitles");
        if (yes(w, "Trickplay")) b.holds << q("Preview Pictures");
        l << b;
    }
    std::stable_sort(l.begin(), l.end(), [](const Backup& a, const Backup& b) { return a.made > b.made; });
    return l;
}

QList<Drive> parseStorage(const QJsonDocument& d)
{
    // One line for each drive. In a container every folder calls itself a device of its own: then the numbers tell that two
    // are on the same drive (they are asked one after the other, so the free room may differ a little).
    QList<Drive> l;
    QStringList known;                        // each drive's id
    constexpr qint64 kNear = 256LL << 20;
    const auto add = [&](const QJsonObject& f, const QString& holds) {
        if (str(f, "Path").isEmpty()) return;
        const qint64 used = big(f, "UsedSpace"), free = big(f, "FreeSpace");
        if (used < 0 || free < 0 || used + free <= 0) return;      // (a folder that isn't there: -1)
        const QString device = str(f, "DeviceId");
        qsizetype at = device.isEmpty() ? -1 : known.indexOf(device);
        for (qsizetype k = 0; k < l.size() && at < 0; ++k)
            if (l.at(k).used + l.at(k).free == used + free && qAbs(l.at(k).free - free) < kNear) at = k;
        if (at < 0) {
            at = known.size();
            known << device;
            l << Drive{.used = used, .free = free};
        }
        if (!l[at].holds.contains(holds)) l[at].holds << holds;
        if (!l[at].folders.contains(str(f, "Path"))) l[at].folders << str(f, "Path");
    };
    const QJsonObject o = d.object();
    // (its cache and what it converts are told apart only when they are on a drive of their own)
    const QString mine = q("Jellyfin's Own Files"), cache = q("Pictures It Keeps Ready"), video = q("Converted Video");
    for (const auto& [own, holds] : std::initializer_list<QPair<const char*, QString>>{{"ProgramDataFolder", mine}, {"InternalMetadataFolder", mine}, {"LogFolder", mine}, {"CacheFolder", cache}, {"ImageCacheFolder", cache}, {"TranscodingTempFolder", video}})
        add(o.value(QLatin1String(own)).toObject(), holds);
    for (const QJsonValue& v : o.value(QLatin1String("Libraries")).toArray())
        for (const QJsonValue& f : v.toObject().value(QLatin1String("Folders")).toArray()) add(f.toObject(), str(v.toObject(), "Name"));
    for (Drive& x : l) {
        if (x.holds.contains(mine)) x.holds.removeAll(cache);
        if (x.holds.contains(mine) || x.holds.contains(cache)) x.holds.removeAll(video);
    }
    return l;
}

Info parseInfo(const QJsonObject& o)
{
    Info i;
    i.id = str(o, "Id");
    i.name = str(o, "ServerName");
    i.version = str(o, "Version");
    i.system = str(o, "OperatingSystemDisplayName").isEmpty() ? str(o, "OperatingSystem") : str(o, "OperatingSystemDisplayName");
    i.package = str(o, "PackageName");
    // Newer ones don't tell their system. In Jellyfin's own Docker image its files are always there, and only there.
    if (i.system.isEmpty() && str(o, "ProgramDataPath") == QLatin1String("/config")) i.system = q("Linux, in Docker");
    else if (i.system.isEmpty() && str(o, "ProgramDataPath").startsWith(QLatin1Char('/'))) i.system = q("Linux");
    else if (i.system.isEmpty() && str(o, "ProgramDataPath").contains(QLatin1String(":\\"))) i.system = q("Windows");
    i.address = str(o, "LocalAddress");
    i.wizardDone = yes(o, "StartupWizardCompleted", true);
    i.restartNeeded = yes(o, "HasPendingRestart");
    i.updateAvailable = yes(o, "HasUpdateAvailable");
    i.canRestart = yes(o, "CanSelfRestart");
    i.stopping = yes(o, "IsShuttingDown");
    return i;
}

Counts parseCounts(const QJsonObject& o)
{
    return {num(o, "MovieCount"), num(o, "SeriesCount"), num(o, "EpisodeCount"), num(o, "AlbumCount"), num(o, "SongCount"), num(o, "BookCount"), num(o, "MusicVideoCount"), num(o, "BoxSetCount")};
}

QList<Match> parseMatches(const QJsonDocument& d)
{
    QList<Match> l;
    for (const QJsonValue& v : rows(d)) {
        const QJsonObject o = v.toObject();
        if (str(o, "Name").isEmpty()) continue;
        Match m{str(o, "Name"), str(o, "Overview").trimmed(), str(o, "SearchProviderName"), num(o, "ProductionYear"), o};
        if (m.year == 0) m.year = parseDate(str(o, "PremiereDate")).date().year();
        l << m;
    }
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// In words

QString length(qint64 ticks)
{
    const qint64 s = ticks / kTicks;
    if (s <= 0) return {};
    if (s < 60) return QStringLiteral("%1 s").arg(s);
    const qint64 m = (s + 30) / 60;
    if (m < 60) return QStringLiteral("%1 min").arg(m);
    return m % 60 == 0 ? QStringLiteral("%1 h").arg(m / 60) : QStringLiteral("%1 h %2 min").arg(m / 60).arg(m % 60);
}

QString clock(qint64 ticks) { return core::fmt::length(int(qMax<qint64>(0, ticks) / kTicks)); }

double share(const Item& i) { return i.at > 0 && i.ticks > 0 ? qBound(0.0, double(i.at) / double(i.ticks), 1.0) : -1; }

QString left(const Item& i) { return share(i) < 0 ? QString() : QStringLiteral("%1 left").arg(length(qMax(i.ticks - i.at, 60 * kTicks))); }

QString heading(const Item& i) { return i.type == QLatin1String("Episode") && !i.series.isEmpty() ? i.series : i.name; }

QString kindName(const Item& i)
{
    static const QHash<QString, QString> h = {
        {q("Movie"), q("Movie")}, {q("Series"), q("Show")}, {q("Season"), q("Season")}, {q("Episode"), q("Episode")}, {q("MusicAlbum"), q("Album")}, {q("Audio"), q("Song")},
        {q("MusicArtist"), q("Artist")}, {q("BoxSet"), q("Collection")}, {q("Playlist"), q("Playlist")}, {q("Video"), q("Video")}, {q("MusicVideo"), q("Music Video")}, {q("Book"), q("Book")},
        {q("AudioBook"), q("Audiobook")}, {q("Person"), q("Person")}, {q("Trailer"), q("Trailer")}, {q("Photo"), q("Photo")}, {q("PhotoAlbum"), q("Photo Album")}};
    return h.value(i.type, i.folder ? q("Folder") : q("File"));
}

QString under(const Item& i)
{
    if (i.type == QLatin1String("Episode")) {
        const QString last = i.episodeEnd > i.episode ? QStringLiteral(" to %1").arg(i.episodeEnd) : QString();
        const QString episode = i.episode < 0 ? QString() : last.isEmpty() ? QStringLiteral("Episode %1").arg(i.episode) : QStringLiteral("Episodes %1%2").arg(i.episode).arg(last);
        const QString season = i.season < 0 ? QString() : i.season == 0 ? q("Special") : QStringLiteral("Season %1").arg(i.season);
        if (season.isEmpty() && episode.isEmpty()) return i.series.isEmpty() ? QString() : i.name;
        return season.isEmpty() || episode.isEmpty() ? season + episode : QStringLiteral("%1, %2").arg(season, episode);
    }
    if (i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Audio")) return i.artist;
    if (i.type == QLatin1String("Season")) return i.children > 0 ? many(i.children, "episode", "episodes") : i.year > 0 ? QString::number(i.year) : QString();
    if (i.type == QLatin1String("BoxSet") || i.type == QLatin1String("Playlist")) return i.children > 0 ? many(i.children, "title", "titles") : QString();
    return i.year > 0 ? QString::number(i.year) : QString();
}

QString fullName(const Item& i)
{
    if (i.type == QLatin1String("Episode") && !i.series.isEmpty()) {
        const QString which = under(i);
        return which == i.name || i.name.isEmpty() ? QStringLiteral("%1, %2").arg(i.series, which) : QStringLiteral("%1, %2: %3").arg(i.series, which, i.name);
    }
    if (i.type == QLatin1String("Season") && !i.series.isEmpty()) return QStringLiteral("%1, %2").arg(i.series, i.name);
    if (i.type == QLatin1String("Audio") && !i.artist.isEmpty()) return QStringLiteral("%1, %2").arg(i.name, i.artist);
    return i.name;
}

QString facts(const Item& i)
{
    QStringList l;
    if (i.plays() && i.ticks > 0) l << length(i.ticks);
    if (!i.age.isEmpty()) l << i.age;
    if (i.rating > 0) l << QStringLiteral("★ %1").arg(QLocale().toString(i.rating, 'f', 1));
    if (!i.genres.isEmpty()) l << i.genres.mid(0, 3).join(q(", "));
    if (i.type == QLatin1String("Series") && !i.status.isEmpty()) l << (i.status == QLatin1String("Ended") ? q("Ended") : q("Still Running"));
    return l.join(q(" · "));
}

QString kindOfFile(const Item& i)
{
    // Jellyfin names all the kinds that its reader can open ("mov,mp4,m4a,3gp"): the file's own ending says which one it is.
    const QStringList all = i.container.toLower().split(QLatin1Char(','), Qt::SkipEmptyParts);
    const QString name = i.path.section(QLatin1Char('/'), -1).section(QLatin1Char('\\'), -1), end = name.contains(QLatin1Char('.')) ? name.section(QLatin1Char('.'), -1).toLower() : QString();
    if (all.isEmpty()) return !i.folder && end.size() > 1 && end.size() < 6 ? end.toUpper() : QString();
    if (all.contains(end)) return end.toUpper();
    for (const char* usual : {"mp4", "mkv", "webm"})
        if (all.contains(QLatin1String(usual))) return q(usual).toUpper();
    return all.first() == QLatin1String("matroska") ? q("MKV") : all.first().toUpper();
}

QString language(const QString& code)
{
    if (code.isEmpty() || code == QLatin1String("und") || code == QLatin1String("mis") || code == QLatin1String("mul") || code == QLatin1String("zxx")) return q("Unknown");
    // (Qt knows the other three-letter codes; these are the older ones that DVDs and many files have)
    static const QHash<QString, QString> old = {{q("ger"), q("deu")}, {q("fre"), q("fra")}, {q("dut"), q("nld")}, {q("chi"), q("zho")}, {q("cze"), q("ces")}, {q("gre"), q("ell")}, {q("per"), q("fas")},
                                                {q("rum"), q("ron")}, {q("slo"), q("slk")}, {q("ice"), q("isl")}, {q("mac"), q("mkd")}, {q("may"), q("msa")}, {q("alb"), q("sqi")}, {q("arm"), q("hye")},
                                                {q("baq"), q("eus")}, {q("bur"), q("mya")}, {q("geo"), q("kat")}, {q("wel"), q("cym")}, {q("tib"), q("bod")}, {q("mao"), q("mri")}};
    const QString plain = code.section(QLatin1Char('-'), 0, 0).toLower();
    if (plain == QLatin1String("no") || plain == QLatin1String("nb") || plain == QLatin1String("nor") || plain == QLatin1String("nob")) return q("Norwegian");
    const QLocale::Language l = QLocale::codeToLanguage(old.value(plain, plain));
    return l == QLocale::AnyLanguage || l == QLocale::C ? code : QLocale::languageToString(l);
}

QString pictureSize(int width, int height) { return sizeName(width, height); }

QString codecName(const QString& codec)
{
    static const QHash<QString, QString> h = {
        {q("h264"), q("H.264")}, {q("avc"), q("H.264")}, {q("hevc"), q("HEVC")}, {q("h265"), q("HEVC")}, {q("av1"), q("AV1")}, {q("vp9"), q("VP9")}, {q("vp8"), q("VP8")}, {q("mpeg4"), q("MPEG-4")},
        {q("msmpeg4v3"), q("DivX 3")}, {q("msmpeg4v2"), q("MPEG-4")}, {q("mpeg2video"), q("MPEG-2")}, {q("mpeg1video"), q("MPEG-1")}, {q("vc1"), q("VC-1")}, {q("wmv3"), q("WMV")}, {q("wmv2"), q("WMV")}, {q("wmv1"), q("WMV")}, {q("theora"), q("Theora")}, {q("mjpeg"), q("Motion JPEG")}, {q("aac"), q("AAC")},
        {q("ac3"), q("Dolby Digital")}, {q("eac3"), q("Dolby Digital Plus")}, {q("truehd"), q("Dolby TrueHD")}, {q("dts"), q("DTS")}, {q("dca"), q("DTS")}, {q("flac"), q("FLAC")}, {q("mp3"), q("MP3")},
        {q("mp2"), q("MP2")}, {q("opus"), q("Opus")}, {q("vorbis"), q("Vorbis")}, {q("alac"), q("ALAC")}, {q("wmav2"), q("WMA")}, {q("wmav1"), q("WMA")}, {q("wmapro"), q("WMA")}, {q("subrip"), q("SRT")}, {q("srt"), q("SRT")}, {q("ass"), q("ASS")},
        {q("ssa"), q("SSA")}, {q("webvtt"), q("WebVTT")}, {q("mov_text"), q("MP4 text")}, {q("pgssub"), q("PGS")}, {q("dvdsub"), q("VobSub")}, {q("dvd_subtitle"), q("VobSub")}, {q("hdmv_pgs_subtitle"), q("PGS")}};
    const QString c = codec.toLower();
    if (c.startsWith(QLatin1String("pcm"))) return q("PCM");
    return h.value(c, codec.toUpper());
}

QString rate(qint64 bits)
{
    if (bits <= 0) return {};
    const double m = double(bits) / 1e6;
    return m >= 9.95 ? QStringLiteral("%1 Mbit/s").arg(qRound(m)) : m >= 0.95 ? QStringLiteral("%1 Mbit/s").arg(QLocale().toString(m, 'f', 1)) : QStringLiteral("%1 kbit/s").arg(qRound(double(bits) / 1e3));
}

QString videoText(const Item& i)
{
    const Stream* v = videoOf(i);
    if (!v) return {};
    QStringList l;
    l << QStringLiteral("%1 %2").arg(sizeName(v->width, v->height), codecName(v->codec)).trimmed();
    if (v->range.startsWith(QLatin1String("DOVI"))) l << q("Dolby Vision");
    else if (v->range.startsWith(QLatin1String("HDR")) || v->range == QLatin1String("HLG")) l << q("HDR");
    else if (v->bits > 8) l << QStringLiteral("%1-bit").arg(v->bits);
    if (const QString r = rate(v->bitRate > 0 ? v->bitRate : i.bitRate); !r.isEmpty()) l << r;
    return l.join(q(", "));
}

QString soundText(const Item& i)
{
    QStringList l;
    for (const Stream& s : i.streams)
        if (s.type == QLatin1String("Audio")) l << soundOf(s);
    if (l.size() > 3) l = l.mid(0, 2) << QStringLiteral("%1 more").arg(l.size() - 2);
    return l.join(q("; "));
}

QString subtitleText(const Item& i)
{
    QStringList l;
    int nameless = 0;                         // the file has them, and doesn't say in which language
    for (const Stream& s : i.streams) {
        if (s.type != QLatin1String("Subtitle")) continue;
        const QString name = language(s.language);
        if (name == q("Unknown")) ++nameless;
        else if (!l.contains(name)) l << name;
    }
    if (nameless > 0) l << (l.isEmpty() ? q("Yes, language not given") : q("one without a language"));
    if (l.size() > 5) l = l.mid(0, 4) << QStringLiteral("%1 more").arg(l.size() - 4);
    return l.isEmpty() ? q("None") : l.join(q(", "));
}

QStringList heavy(const Item& i)
{
    QStringList l;
    if (const Stream* v = videoOf(i)) {
        static const QStringList common = {q("h264"), q("avc"), q("vp8"), q("vp9")};
        if (v->range.startsWith(QLatin1String("DOVI"))) l << q("Dolby Vision video");
        else if (v->range.startsWith(QLatin1String("HDR")) || v->range == QLatin1String("HLG")) l << q("HDR video");
        else if (!common.contains(v->codec)) l << QStringLiteral("%1 video").arg(codecName(v->codec));
        else if (v->bits > 8 && !v->codec.startsWith(QLatin1String("vp"))) l << QStringLiteral("%1-bit H.264 video").arg(v->bits);
    }
    bool anySound = false, easy = false;
    QString hard;
    for (const Stream& s : i.streams) {
        if (s.type != QLatin1String("Audio")) continue;
        anySound = true;
        if (s.codec == QLatin1String("dts") || s.codec == QLatin1String("dca") || s.codec == QLatin1String("truehd") || s.codec.startsWith(QLatin1String("pcm")) || s.codec.startsWith(QLatin1String("wma"))) {
            if (hard.isEmpty()) hard = QStringLiteral("%1 sound").arg(codecName(s.codec));
        } else {
            easy = true;                      // another track that plays: Jellyfin takes that one
        }
    }
    if (anySound && !easy) l << hard;
    return l;
}

QList<Check> checks(const Item& i)
{
    QList<Check> l;
    static const QList<QPair<QString, QString>> sites = {{q("Imdb"), q("IMDb")}, {q("Tmdb"), q("TheMovieDB")}, {q("Tvdb"), q("TheTVDB")}, {q("MusicBrainzAlbum"), q("MusicBrainz")}, {q("MusicBrainzTrack"), q("MusicBrainz")}};
    QString site;
    for (const auto& s : sites)
        if (site.isEmpty() && i.ids.contains(s.first)) site = s.second;
    if (!site.isEmpty()) l << Check{true, QStringLiteral("Matched on %1").arg(site), q("Jellyfin knows which title this is.")};
    else l << Check{false, q("Not matched"), q("Jellyfin didn't find out which title this is. Fix Match lets you choose it.")};
    const bool poster = !i.poster.isNull(), about = !i.overview.isEmpty();
    l << Check{poster && about, poster && about ? q("Poster and facts found") : poster ? q("No description found") : about ? q("No poster found") : q("No poster or facts found"),
               poster && about ? QString() : q("Refresh looks for them again. If the match is wrong, use Fix Match first.")};
    if (!i.streams.isEmpty()) {
        const QStringList h = heavy(i);
        bool pictures = false;
        for (const Stream& s : i.streams) pictures = pictures || (s.type == QLatin1String("Subtitle") && !s.text);
        const QString note = pictures ? q(" Its picture subtitles (PGS or VobSub) make most devices need converting when they are turned on.") : QString();
        if (h.isEmpty()) l << Check{true, q("Plays without converting"), q("Nearly every device plays this video and sound as they are.") + note};
        else l << Check{false, q("Some devices need converting"), QStringLiteral("Not every device can play %1. For those Jellyfin converts it while they play.").arg(joined(h)) + note};
    }
    static const QStringList films{q("Movie"), q("Episode"), q("Video"), q("MusicVideo")};
    if (i.size > 0 && films.contains(i.type) && std::none_of(i.streams.cbegin(), i.streams.cend(), [](const Stream& s) { return s.type == QLatin1String("Video"); }))
        l << Check{false, q("No video was found in this file"), q("Jellyfin found no picture in it. The file may be damaged, or only a part of it is there."), true};
    return l;
}

QString countsText(const Counts& c, bool all)
{
    QStringList l;
    if (c.movies) l << many(c.movies, "movie", "movies");
    if (c.shows) l << many(c.shows, "show", "shows");
    if (c.episodes && all) l << many(c.episodes, "episode", "episodes");
    if (c.albums) l << many(c.albums, "album", "albums");
    if (c.songs && all) l << many(c.songs, "song", "songs");
    if (c.musicVideos) l << many(c.musicVideos, "music video", "music videos");
    if (c.books) l << many(c.books, "book", "books");
    if (c.collections && all) l << many(c.collections, "collection", "collections");
    return l.join(q(", "));
}

QString libraryCount(const Library& l, const Counts& c, int sameKind)
{
    if (sameKind != 1) return {};             // the server only counts them together
    if (l.kind == QLatin1String("movies")) return many(c.movies, "movie", "movies");
    if (l.kind == QLatin1String("tvshows")) return QStringLiteral("%1, %2").arg(many(c.shows, "show", "shows"), many(c.episodes, "episode", "episodes"));
    if (l.kind == QLatin1String("music")) return QStringLiteral("%1, %2").arg(many(c.albums, "album", "albums"), many(c.songs, "song", "songs"));
    if (l.kind == QLatin1String("books")) return many(c.books, "book", "books");
    if (l.kind == QLatin1String("musicvideos")) return many(c.musicVideos, "music video", "music videos");
    return {};
}

QString libraryKind(const QString& kind)
{
    for (const auto& k : libraryKinds())
        if (k.second == kind) return k.first;
    if (kind == QLatin1String("boxsets")) return q("Collections");
    if (kind == QLatin1String("playlists")) return q("Playlists");
    if (kind == QLatin1String("livetv")) return q("Live TV");
    return q("Mixed");
}

QList<QPair<QString, QString>> libraryKinds()
{
    return {{q("Movies"), q("movies")},       {q("Shows"), q("tvshows")}, {q("Music"), q("music")},           {q("Music Videos"), q("musicvideos")},
            {q("Home Videos and Photos"), q("homevideos")}, {q("Books"), q("books")},   {q("Mixed Movies and Shows"), q("mixed")}};
}

QString libraryIcon(const QString& kind)
{
    static const QHash<QString, QString> h = {{q("movies"), q("video")}, {q("tvshows"), q("tv")}, {q("music"), q("music")}, {q("musicvideos"), q("music")}, {q("homevideos"), q("picture")},
                                              {q("books"), q("guide")}, {q("boxsets"), q("grid")}, {q("playlists"), q("list")}, {q("livetv"), q("tv")}};
    return h.value(kind, q("folder"));
}

QString how(const Session& s)
{
    if (s.method != QLatin1String("Transcode")) return q("Plays directly");
    return s.videoAsIs && s.soundAsIs ? q("Repacking") : s.videoAsIs ? q("Converting the sound") : q("Converting");
}

QString why(const Session& s)
{
    if (s.method != QLatin1String("Transcode")) return videoText(s.item).isEmpty() ? soundText(s.item) : videoText(s.item);
    const Stream* v = videoOf(s.item);
    QString sound;
    for (const Stream& x : s.item.streams)
        if (x.type == QLatin1String("Audio") && (sound.isEmpty() || x.first)) sound = codecName(x.codec);
    const QString video = v ? codecName(v->codec) : QString();
    QStringList cant;
    QString limit, other;
    const auto add = [&cant](const QString& what) { if (!cant.contains(what)) cant << what; };
    for (const QString& r : s.reasons) {
        if (r == QLatin1String("VideoCodecNotSupported") || r == QLatin1String("VideoProfileNotSupported") || r == QLatin1String("VideoLevelNotSupported") || r == QLatin1String("VideoCodecTagNotSupported") || r == QLatin1String("RefFramesNotSupported")) add(video.isEmpty() ? q("its video") : QStringLiteral("its %1 video").arg(video));
        else if (r == QLatin1String("VideoBitDepthNotSupported")) add(v && v->bits > 0 ? QStringLiteral("%1-bit video").arg(v->bits) : q("its video"));
        else if (r == QLatin1String("VideoRangeTypeNotSupported")) add(q("HDR video"));
        else if (r == QLatin1String("VideoResolutionNotSupported")) add(v ? QStringLiteral("%1 video").arg(sizeName(v->width, v->height)) : q("such large video"));
        else if (r == QLatin1String("VideoFramerateNotSupported") || r == QLatin1String("AnamorphicVideoNotSupported") || r == QLatin1String("InterlacedVideoNotSupported")) add(q("its kind of video"));
        else if (r == QLatin1String("AudioCodecNotSupported") || r == QLatin1String("AudioProfileNotSupported") || r == QLatin1String("AudioIsExternal") || r == QLatin1String("SecondaryAudioNotSupported") || r == QLatin1String("AudioSampleRateNotSupported") || r == QLatin1String("AudioBitDepthNotSupported") || r == QLatin1String("AudioBitrateNotSupported")) add(sound.isEmpty() ? q("its sound") : QStringLiteral("its %1 sound").arg(sound));
        else if (r == QLatin1String("AudioChannelsNotSupported")) add(q("so many sound channels"));
        else if (r == QLatin1String("SubtitleCodecNotSupported")) add(q("its subtitles"));
        else if (r == QLatin1String("ContainerNotSupported")) add(s.item.container.isEmpty() ? q("this kind of file") : QStringLiteral("%1 files").arg(kindOfFile(s.item)));
        else if (r == QLatin1String("ContainerBitrateExceedsLimit") || r == QLatin1String("VideoBitrateNotSupported")) limit = q("The file needs more than the speed limit that is set for it");
        else if (r == QLatin1String("DirectPlayError")) other = q("Playing the file as it is failed");
        else if (other.isEmpty()) other = q("Jellyfin couldn't tell whether the device plays it");
    }
    if (!cant.isEmpty()) return QStringLiteral("%1 can't play %2").arg(s.device.isEmpty() ? q("The device") : s.device, joined(cant.mid(0, 3)));
    if (!limit.isEmpty()) return limit;
    if (!other.isEmpty()) return other;
    const QString to = codecName(s.toVideo);
    return to.isEmpty() ? QString() : s.bitRate > 0 ? QStringLiteral("To %1, %2").arg(to, rate(s.bitRate)) : QStringLiteral("To %1").arg(to);
}

QString triggerText(const QJsonObject& t)
{
    const QString type = str(t, "Type");
    const QString at = timeOfDay(big(t, "TimeOfDayTicks"));
    if (type == QLatin1String("DailyTrigger")) return QStringLiteral("Every day at %1").arg(at);
    if (type == QLatin1String("WeeklyTrigger")) return QStringLiteral("Every %1 at %2").arg(str(t, "DayOfWeek").isEmpty() ? q("Sunday") : str(t, "DayOfWeek"), at);
    if (type == QLatin1String("StartupTrigger")) return q("When Jellyfin starts");
    if (type == QLatin1String("IntervalTrigger")) {
        const qint64 minutes = big(t, "IntervalTicks") / kTicks / 60;
        if (minutes <= 0) return q("At intervals");
        if (minutes % (24 * 60) == 0) return minutes == 24 * 60 ? q("Every 24 hours") : QStringLiteral("Every %1 days").arg(minutes / 24 / 60);
        if (minutes % 60 == 0) return minutes == 60 ? q("Every hour") : QStringLiteral("Every %1 hours").arg(minutes / 60);
        return QStringLiteral("Every %1 minutes").arg(minutes);
    }
    return type;
}

QString nextTask(const QList<Task>& tasks, QString* at)
{
    // Only those at a time of day: when an interval's next run comes isn't told by the server. The earliest one of a
    // night is what comes next for somebody who looks in the evening, whatever the server's clock is.
    QString name;
    qint64 best = -1;
    for (const Task& t : tasks) {
        if (t.running) continue;
        for (const QJsonValue& v : t.triggers) {
            if (str(v.toObject(), "Type") != QLatin1String("DailyTrigger")) continue;
            const qint64 ticks = big(v.toObject(), "TimeOfDayTicks");
            if (best >= 0 && ticks >= best) continue;
            best = ticks;
            name = t.name;
        }
    }
    if (at) *at = best < 0 ? QString() : timeOfDay(best);
    return name;
}

QString ago(const QDateTime& t, const QDateTime& now)
{
    if (!t.isValid()) return q("Never");
    const qint64 s = t.secsTo(now);
    if (s < 90) return q("Now");
    if (s < 3600) return QStringLiteral("%1 min ago").arg(s / 60);
    if (s < 24 * 3600) return QStringLiteral("%1 h ago").arg(s / 3600);
    const qint64 days = s / (24 * 3600);
    if (days == 1) return q("Yesterday");
    if (days < 14) return QStringLiteral("%1 days ago").arg(days);
    if (days < 60) return QStringLiteral("%1 weeks ago").arg(days / 7);
    if (days < 730) return QStringLiteral("%1 months ago").arg(days / 30);
    return QStringLiteral("%1 years ago").arg(days / 365);
}

QString agoIn(const QDateTime& t, const QDateTime& now)
{
    const QString when = ago(t, now);
    return when == QLatin1String("Now") ? q("just now") : when == QLatin1String("Yesterday") ? q("yesterday") : when == QLatin1String("Never") ? q("never") : when;
}

QString taskState(const Task& t, const QDateTime& now)
{
    if (t.stopping) return q("Stopping");
    if (t.running) return t.progress > 0 ? QStringLiteral("Running, %1%").arg(qRound(t.progress * 100)) : q("Running");
    if (t.ended.isEmpty()) return q("Never ran");
    const QString when2 = agoIn(t.to, now);
    if (t.ended == QLatin1String("Failed")) return QStringLiteral("Failed %1").arg(when2);
    if (t.ended == QLatin1String("Cancelled")) return QStringLiteral("Stopped %1").arg(when2);
    if (t.ended == QLatin1String("Aborted")) return QStringLiteral("Cut off %1").arg(when2);
    const QString took = t.from.isValid() ? length(qMax<qint64>(1, t.from.secsTo(t.to)) * kTicks) : QString();
    return took.isEmpty() ? QStringLiteral("Ran %1").arg(when2) : QStringLiteral("Ran %1, took %2").arg(when2, took);
}

QString roleText(const User& u) { return u.admin ? q("Administrator") : q("User"); }

QString userNameProblem(const QString& name, const QStringList& others)
{
    // What Jellyfin takes: letters and digits of every language, a space inside, and - ' . _ @ +
    static const QRegularExpression good(q("^[\\w \\-'._@+]+$"), QRegularExpression::UseUnicodePropertiesOption);
    if (name.trimmed().isEmpty()) return q("Type a name first.");
    if (!good.match(name.trimmed()).hasMatch()) return q("A name can have letters, digits, spaces and - ' . _ @ + only.");
    for (const QString& o : others)
        if (!o.compare(name.trimmed(), Qt::CaseInsensitive)) return QStringLiteral("There is a user %1 already.").arg(o);
    return {};
}

QString libraryNameProblem(const QString& name, const QStringList& others)
{
    static const QRegularExpression bad(q("[/\\\\:*?\"<>|]"));    // (it is a folder's name on the server)
    if (name.trimmed().isEmpty()) return q("Type a name first.");
    if (name.contains(bad)) return q("A library's name can't have / \\ : * ? \" < > or | in it.");
    for (const QString& o : others)
        if (!o.compare(name.trimmed(), Qt::CaseInsensitive)) return QStringLiteral("There is a library %1 already.").arg(o);
    return {};
}

QString freeName(const QString& name, const QStringList& others)
{
    QString one = name;
    for (int n = 2; others.contains(one, Qt::CaseInsensitive); ++n) one = QStringLiteral("%1 %2").arg(name).arg(n);
    return one;
}

QTime readTime(const QString& typed)
{
    // "4:30 PM", "4.30pm", "4 p.m.", "16:30", "1630", "7"
    static const QRegularExpression look(q("^(\\d{1,2})(?:[:.h ]?(\\d{2}))?\\s*(?:([ap])\\.?(?:m\\.?)?)?$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = look.match(QString(typed).replace(QChar(0x202f), QLatin1Char(' ')).simplified());
    if (!m.hasMatch()) return QLocale::system().toTime(typed.simplified(), QLocale::ShortFormat);
    int hour = m.captured(1).toInt();
    const QString half = m.captured(3).toLower();
    if (!half.isEmpty() && (hour < 1 || hour > 12)) return {};
    if (!half.isEmpty()) hour = hour % 12 + (half == QLatin1String("p") ? 12 : 0);
    return QTime(hour, m.captured(2).toInt());                    // (not a time: an invalid one)
}

bool isAddress(const QString& text, bool range)
{
    const QString host = text.section(QLatin1Char('/'), 0, 0);
    if (QHostAddress(host).isNull() || (!host.contains(QLatin1Char(':')) && host.count(QLatin1Char('.')) != 3)) return false;
    if (!text.contains(QLatin1Char('/'))) return true;
    bool number = false;
    const int bits = text.section(QLatin1Char('/'), 1).toInt(&number);
    return range && number && bits >= 0 && bits <= (host.contains(QLatin1Char(':')) ? 128 : 32);
}

bool fits(const QString& needs, const QString& server)
{
    // Every second number of a version ("10.11") is another way for plugins to talk to Jellyfin.
    const QStringList a = needs.split(QLatin1Char('.')), b = server.split(QLatin1Char('.'));
    // ("10.11.4" doesn't load on 10.11.0: it is the oldest that a plugin works with)
    return needs.isEmpty() || server.isEmpty() || a.size() < 2 || b.size() < 2 || (a.at(0) == b.at(0) && a.at(1) == b.at(1) && a.value(2).toInt() <= b.value(2).toInt());
}

QString plainId(const QString& id) { return QString(id).remove(QLatin1Char('-')).toLower(); }

bool deletesTitles(const QByteArray& verb, const QString& path)
{
    if (verb.toUpper() != "DELETE") return false;
    const QStringList parts = path.section(QLatin1Char('?'), 0, 0).split(QRegularExpression(q("[/\\\\]")), Qt::SkipEmptyParts);
    // ("/Items/<id>", and "/Items?ids=..." for many. "/Items/<id>/Images/Primary" is only a picture.)
    return parts.contains(q("..")) || parts.contains(q(".")) || (!parts.isEmpty() && parts.last().compare(q("Items"), Qt::CaseInsensitive) == 0 && parts.value(0).compare(q("Collections"), Qt::CaseInsensitive) != 0)
           || (parts.size() >= 2 && parts.at(parts.size() - 2).compare(q("Items"), Qt::CaseInsensitive) == 0);
}

QString whyNotDelete(const QString& id, const QJsonObject& item, const QJsonObject& members)
{
    static const QRegularExpression plain(q("^[0-9A-Za-z-]{1,64}$"));
    if (!plain.match(id).hasMatch() || plainId(str(item, "Id")) != plainId(id)) return q("Jellyfin's answer is about something else.");
    if (str(item, "Type") != QLatin1String("BoxSet")) return q("It isn't a collection. Packrat deletes nothing else in Jellyfin.");
    // The collections that are made in Jellyfin lie in its own folder, "<its data>/data/collections/<name> [boxset]". A folder of films
    // whose name ends with [boxset] is a collection for Jellyfin, too: with that one all its films would be deleted.
    const auto tidy = [](QString p) {
        p.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (p.size() > 1 && p.endsWith(QLatin1Char('/'))) p.chop(1);
        return p;
    };
    const QString path = tidy(str(item, "Path"));
    const QStringList parts = path.split(QLatin1Char('/'));
    if (path.isEmpty()) return q("Jellyfin doesn't say where this collection is kept.");
    if (parts.size() < 4 || parts.contains(q("..")) || parts.last().isEmpty() || parts.at(parts.size() - 2).compare(q("collections"), Qt::CaseInsensitive) != 0 || parts.at(parts.size() - 3).compare(q("data"), Qt::CaseInsensitive) != 0)
        return QStringLiteral("This collection wasn't made in Jellyfin: it is a folder on the server (%1), and what lies in it would be deleted too.").arg(path);
    const QJsonValue list = members.value(QLatin1String("Items"));
    if (!list.isArray() || list.toArray().size() < members.value(QLatin1String("TotalRecordCount")).toInt()) return q("Jellyfin didn't say what is in it.");
    for (const QJsonValue& v : list.toArray())
        if ((tidy(str(v.toObject(), "Path")) + QLatin1Char('/')).startsWith(path + QLatin1Char('/'), Qt::CaseInsensitive))
            return QStringLiteral("%1 lies in the collection's own folder (%2) and would be deleted too.").arg(str(v.toObject(), "Name"), path);
    return {};
}

QString librariesText(const User& u, const QList<Library>& all)
{
    if (u.everyLibrary) return q("All");
    QStringList mine, l;
    for (const QString& id : u.libraries) mine << plainId(id);
    for (const Library& x : all)
        if (mine.contains(plainId(x.id))) l << x.name;
    return l.isEmpty() ? q("None") : l.join(q(", "));
}

QString pluginState(const QString& status)
{
    static const QHash<QString, QString> h = {{q("Active"), q("On")}, {q("Restart"), q("After a Restart")}, {q("Deleted"), q("Removed After a Restart")}, {q("Superseded"), q("Replaced")}, {q("Superceded"), q("Replaced")},
                                              {q("Malfunctioned"), q("Broken")}, {q("NotSupported"), q("Doesn't Fit This Version")}, {q("Disabled"), q("Off")}};
    return h.value(status, status);
}

QString tone(const QString& state)
{
    if (state == QLatin1String("Active") || state == QLatin1String("Information") || state == QLatin1String("Completed")) return q("ok");
    if (state == QLatin1String("Restart") || state == QLatin1String("Deleted") || state == QLatin1String("Warning") || state == QLatin1String("Cancelled") || state == QLatin1String("Aborted")) return q("warn");
    if (state == QLatin1String("Malfunctioned") || state == QLatin1String("NotSupported") || state == QLatin1String("Error") || state == QLatin1String("Critical") || state == QLatin1String("Failed")) return q("err");
    return q("idle");
}

// ---------------------------------------------------------------------------------------------------------------
// The address

namespace {
bool homeHost(const QString& host)
{
    const QHostAddress a(host);
    if (!a.isNull()) {
        if (a.isLoopback() || a.isLinkLocal() || a.isUniqueLocalUnicast()) return true;
        static const QList<QPair<QHostAddress, int>> home = {QHostAddress::parseSubnet(q("10.0.0.0/8")), QHostAddress::parseSubnet(q("172.16.0.0/12")), QHostAddress::parseSubnet(q("192.168.0.0/16")),
                                                             QHostAddress::parseSubnet(q("100.64.0.0/10"))};
        return std::any_of(home.cbegin(), home.cend(), [&a](const auto& net) { return a.isInSubnet(net); });
    }
    if (!host.contains(QLatin1Char('.'))) return true;     // "media"
    for (const char* end : {".local", ".lan", ".home", ".internal", ".home.arpa", ".localdomain", ".ts.net"})
        if (host.endsWith(QLatin1String(end), Qt::CaseInsensitive)) return true;
    return false;
}
}  // namespace

bool isHome(const QString& address) { return homeHost(QUrl(address).host()); }

QStringList addresses(const QString& typed)
{
    QString t = typed.trimmed();
    if (t.isEmpty()) return {};
    static const QRegularExpression scheme(q("^(https?)://"), QRegularExpression::CaseInsensitiveOption);
    const bool hasScheme = scheme.match(t).hasMatch();
    if (!hasScheme && t.contains(QLatin1String("://"))) return {};
    // A lone IPv6 address is put in brackets, or its last part would be read as a port.
    if (!hasScheme && !t.startsWith(QLatin1Char('[')) && t.count(QLatin1Char(':')) > 1 && !QHostAddress(t.section(QLatin1Char('/'), 0, 0)).isNull()) t = QStringLiteral("[%1]").arg(t.section(QLatin1Char('/'), 0, 0));
    QUrl u(hasScheme ? t : q("http://") + t, QUrl::StrictMode);
    if (!u.isValid() || u.host().isEmpty()) return {};
    QString path = u.path();
    // Copied from the browser: ".../web/index.html#/home"
    if (const qsizetype web = path.indexOf(QLatin1String("/web")); web >= 0 && (path.size() == web + 4 || path.at(web + 4) == QLatin1Char('/'))) path.truncate(web);
    while (path.endsWith(QLatin1Char('/'))) path.chop(1);
    const auto make = [&](const QString& s, int port) {
        QUrl x;
        x.setScheme(s);
        x.setHost(u.host());
        x.setPort(port);
        x.setPath(path);
        return x.toString(QUrl::RemoveUserInfo);
    };
    const QString http = q("http"), https = q("https");
    QStringList l;
    if (hasScheme) {
        l << make(u.scheme(), u.port());
        if (u.port() < 0) l << make(u.scheme(), u.scheme() == http ? 8096 : 8920);
        return l;
    }
    const bool home = homeHost(u.host());
    if (u.port() > 0) return home ? QStringList{make(http, u.port()), make(https, u.port())} : QStringList{make(https, u.port()), make(http, u.port())};
    if (home) return {make(http, 8096), make(https, -1), make(http, -1), make(https, 8920)};
    return {make(https, -1), make(https, 8920), make(http, 8096), make(http, -1)};
}

bool atLeast(const QString& version, int major, int minor)
{
    const QStringList p = version.split(QLatin1Char('.'));
    const int a = p.value(0).toInt(), b = p.value(1).toInt();
    return a > major || (a == major && b >= minor);
}

// ---------------------------------------------------------------------------------------------------------------
// Its files on the server

QString mountsCommand()
{
    return QStringLiteral("d=docker; docker ps >/dev/null 2>&1 || d='sudo -n docker'; for c in $($d ps --format '{{.ID}} {{.Image}} {{.Names}}' 2>/dev/null | grep -i jellyfin | cut -d' ' -f1); do "
                          "$d inspect --format '{{range .Mounts}}{{.Destination}}|{{.Source}}{{println}}{{end}}' \"$c\" 2>/dev/null; done");
}

QString onServer(const QString& path, const QString& mounts)
{
    // The deepest folder that holds it: /media and /media/movies may be two of them.
    QString best, to;
    for (const QString& line : mounts.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        QString in = line.section(QLatin1Char('|'), 0, 0).trimmed(), out = line.section(QLatin1Char('|'), 1).trimmed();
        while (in.size() > 1 && in.endsWith(QLatin1Char('/'))) in.chop(1);
        while (out.size() > 1 && out.endsWith(QLatin1Char('/'))) out.chop(1);
        if (in.isEmpty() || !out.startsWith(QLatin1Char('/')) || in.size() <= best.size()) continue;
        if (path != in && !path.startsWith(in == QLatin1String("/") ? in : in + QLatin1Char('/'))) continue;
        best = in;
        to = out;
    }
    if (best.isEmpty()) return {};
    const QString rest = path.mid(best == QLatin1String("/") ? 0 : best.size());
    return to == QLatin1String("/") ? (rest.isEmpty() ? to : rest) : to + rest;
}

}  // namespace core::jelly
