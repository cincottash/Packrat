#include "JellyFilm.h"

#include "JellyfinClient.h"
#include "JellyfinPlaces.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QUrl>
#include <QUrlQuery>

using namespace core::jelly;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

struct Size {
    int width, height, mbit;
};
constexpr Size kSizes[] = {{1920, 1080, 10}, {1280, 720, 5}, {854, 480, 2}, {640, 360, 1}};

const Stream* film(const QList<Stream>& l)
{
    for (const Stream& s : l)
        if (s.type == QLatin1String("Video")) return &s;
    return nullptr;
}

QString sizeName(const Stream& s)
{
    if (s.width >= 3800 || s.height >= 2000) return q("4K");
    for (const Size& one : kSizes)
        if (s.width >= one.width - 40 || s.height >= one.height - 10) return QStringLiteral("%1p").arg(one.height);
    return {};
}

}  // namespace

JellyFilm::JellyFilm(JellyfinClient& c, JellyActions& a, const QList<Item>& items, double at, QObject* parent)
    : FilmSource(parent), m_c(c), m_do(&a), m_items(items), m_from(at)
{
    // Marked as watched here or on another page of the program: the button follows.
    connect(&a, &JellyActions::changed, this, [this](const Item& i) {
        for (Item& mine : m_items) {
            if (mine.id != i.id) continue;
            mine.played = i.played;
            mine.favorite = i.favorite;
            emit changed();
        }
    });
    connect(&m_c, &JellyfinClient::pictureReady, this, [this] {
        if (isSound()) emit changed();
    });
}

QString JellyFilm::title() const { return item().name; }

QString JellyFilm::beside() const
{
    const Item& i = item();
    if (i.type == QLatin1String("Audio")) return QStringList{i.artist, i.album}.join(i.artist.isEmpty() || i.album.isEmpty() ? QString() : q(" · "));
    return i.type == QLatin1String("Episode") && !i.series.isEmpty() ? QStringLiteral("%1, %2").arg(i.series, under(i)) : under(i);
}

bool JellyFilm::isSound() const { return item().type == QLatin1String("Audio") || item().type == QLatin1String("AudioBook"); }

QPixmap JellyFilm::cover(QSize px) { return item().poster.isNull() ? QPixmap() : m_c.picture(item().poster, px); }

QList<FilmSource::Act> JellyFilm::acts()
{
    if (!m_do) return {};
    const Item i = item();
    const QPointer<JellyActions> d = m_do;
    const bool sound = isSound();
    return {{.id = q("watched"), .text = i.played ? sound ? q("Mark as Not Played") : q("Mark as Unwatched") : sound ? q("Mark as Played") : q("Mark as Watched"), .run = [d, i] { if (d) d->setPlayed(i, !i.played); }},
            {.id = q("favorite"), .text = i.favorite ? q("Remove From Favorites") : q("Add to Favorites"), .run = [d, i] { if (d) d->setFavorite(i, !i.favorite); }},
            {.id = q("elsewhere"), .text = q("Play With…"), .tip = q("Plays it in another program or on another device, from where it is now."), .fill = [this, d](QMenu* m) {
                 if (!d) return;
                 Item now = item();
                 now.at = qint64(m_from * kTicks);
                 d->addElsewhere(m, now);
             }}};
}

// ---------------------------------------------------------------------------------------------------------------
// How it is played

QByteArray JellyFilm::question(const QString& user, const QString& quality, int sound, double at, const QString& source)
{
    const int height = quality.section(QLatin1Char('p'), 0, 0).toInt();
    qint64 rate = 1000000000;                                 // the original, however large
    int width = 0;
    for (const Size& s : kSizes)
        if (s.height == height) {
            rate = s.mbit * 1000000LL;
            width = s.width;
        }
    // The player reads every kind of file. What is converted for it is H.264 with AAC, which every server can make.
    QJsonObject profile{{q("Name"), q(APP_NAME)},
                        {q("MaxStreamingBitrate"), rate},
                        {q("MaxStaticBitrate"), rate},
                        {q("DirectPlayProfiles"), QJsonArray{QJsonObject{{q("Type"), q("Video")}}, QJsonObject{{q("Type"), q("Audio")}}}},
                        {q("TranscodingProfiles"),
                         QJsonArray{QJsonObject{{q("Type"), q("Video")}, {q("Container"), q("ts")}, {q("Protocol"), q("hls")}, {q("VideoCodec"), q("h264")}, {q("AudioCodec"), q("aac")}, {q("Context"), q("Streaming")}, {q("MaxAudioChannels"), q("6")}, {q("MinSegments"), 1}},
                                    QJsonObject{{q("Type"), q("Audio")}, {q("Container"), q("mp3")}, {q("Protocol"), q("http")}, {q("AudioCodec"), q("mp3")}, {q("Context"), q("Streaming")}, {q("MaxAudioChannels"), q("2")}}}},
                        {q("ContainerProfiles"), QJsonArray()}};
    QJsonArray codecs, subtitles;
    if (width) codecs << QJsonObject{{q("Type"), q("Video")}, {q("Conditions"), QJsonArray{QJsonObject{{q("Condition"), q("LessThanEqual")}, {q("Property"), q("Width")}, {q("Value"), QString::number(width)}, {q("IsRequired"), false}}}}};
    profile.insert(q("CodecProfiles"), codecs);
    for (const char* f : {"srt", "ass", "ssa", "vtt"}) subtitles << QJsonObject{{q("Format"), q(f)}, {q("Method"), q("External")}};
    for (const char* f : {"srt", "ass", "ssa", "vtt", "subrip", "pgssub", "dvdsub", "dvbsub", "mov_text"}) subtitles << QJsonObject{{q("Format"), q(f)}, {q("Method"), q("Embed")}};
    profile.insert(q("SubtitleProfiles"), subtitles);
    QJsonObject o{{q("UserId"), user}, {q("DeviceProfile"), profile}, {q("MaxStreamingBitrate"), rate}, {q("EnableDirectPlay"), !width}, {q("EnableDirectStream"), !width},
                  {q("EnableTranscoding"), true}, {q("AllowVideoStreamCopy"), !width}, {q("AllowAudioStreamCopy"), true}, {q("StartTimeTicks"), qint64(qMax(0.0, at) * kTicks)}};
    if (sound >= 0) o.insert(q("AudioStreamIndex"), sound);
    if (width) o.insert(q("SubtitleStreamIndex"), -1);        // (they come as files of their own: not drawn into the picture)
    if (!source.isEmpty()) o.insert(q("MediaSourceId"), source);
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

void JellyFilm::begin(double at)
{
    ++m_round;
    if (at >= 0) m_from = at;
    m_converted = false;
    ask(m_from);
}

void JellyFilm::ask(double at)
{
    const int round = m_round;
    const QString id = item().id;
    // What the lists don't bring: its description, its chapters, whether it's a favorite.
    if (m_source.isEmpty())
        m_c.get(q("/Items/") + id, {{q("userId"), m_c.userId()}}, [self = QPointer<JellyFilm>(this), id](const JellyfinClient::Answer& a) {
            if (!self || !a.ok() || self->item().id != id) return;
            const QJsonObject o = a.json().object();
            self->m_chapters.clear();
            for (const QJsonValue& v : o.value(q("Chapters")).toArray())
                self->m_chapters << VideoEngine::Chapter{double(v.toObject().value(q("StartPositionTicks")).toDouble()) / kTicks, v.toObject().value(q("Name")).toString()};
            self->takeItem(parseItem(o));
        });
    m_c.send("POST", QStringLiteral("/Items/%1/PlaybackInfo").arg(id), {{q("userId"), m_c.userId()}}, question(m_c.userId(), m_quality, m_sound, at, m_source),
             [self = QPointer<JellyFilm>(this), round, at](const JellyfinClient::Answer& a) {
                 if (!self || round != self->m_round) return;
                 if (!a.ok()) emit self->failed(a.status == 404 ? q("It isn't in Jellyfin any more.") : a.error);
                 else self->take(a.json().object(), at);
             }, 45000);
}

void JellyFilm::takeItem(const Item& i)
{
    if (i.id.isEmpty()) return;
    Item now = i;
    if (now.overview.isEmpty()) now.overview = m_items.at(m_now).overview;
    m_items[m_now] = now;
    askNext();
    emit changed();
}

void JellyFilm::take(const QJsonObject& answer, double at)
{
    const QJsonArray sources = answer.value(q("MediaSources")).toArray();
    const QString error = answer.value(q("ErrorCode")).toString();
    const QJsonObject s = sources.isEmpty() ? QJsonObject() : sources.first().toObject();
    if (s.isEmpty() || !error.isEmpty())
        return void(emit failed(error == QLatin1String("NotAllowed")          ? q("Your Jellyfin user isn't allowed to play it.")
                                : error == QLatin1String("RateLimitExceeded") ? q("Too much is played with your Jellyfin user just now.")
                                                                              : q("Jellyfin has no file of it that can be played.")));
    m_source = s.value(q("Id")).toString();
    m_session = answer.value(q("PlaySessionId")).toString();
    m_streams.clear();
    for (const QJsonValue& v : s.value(q("MediaStreams")).toArray()) m_streams << parseStream(v.toObject());
    const auto number = [&s](const char* key) { return s.value(QLatin1String(key)).toInt(-1); };
    if (m_sound < 0) {
        m_sound = number("DefaultAudioStreamIndex");
        if (const int own = like("Audio", m_soundWish); own >= 0 && own != m_sound) {
            m_sound = own;
            if (!s.value(q("TranscodingUrl")).toString().isEmpty()) return ask(at);   // (what is converted has only one)
        }
    }
    if (m_subtitle < 0 && !m_noSubtitle) {
        m_subtitle = number("DefaultSubtitleStreamIndex");
        if (m_subtitleWish == QLatin1String("off")) m_subtitle = -1;
        else if (const int own = like("Subtitle", m_subtitleWish); own >= 0) m_subtitle = own;
    }

    VideoEngine::Film f;
    f.title = fullName(item());
    f.start = at;
    f.headers = m_c.headers();
    const QString converted = s.value(q("TranscodingUrl")).toString();
    m_converted = !converted.isEmpty() && (!m_quality.isEmpty() || !s.value(q("SupportsDirectPlay")).toBool());
    if (m_converted) {
        f.address = m_c.address() + converted;
        f.subtitle = q("no");
    } else if (!m_quality.isEmpty()) {
        return void(emit failed(q("Jellyfin doesn't convert it for you. An administrator can allow it: Users, Video Conversion.")));
    } else {
        QUrlQuery how{{q("static"), q("true")}, {q("mediaSourceId"), m_source}, {q("playSessionId"), m_session}, {q("deviceId"), m_c.deviceId()}};
        f.address = QStringLiteral("%1/%2/%3/stream?%4").arg(m_c.address(), isSound() ? q("Audio") : q("Videos"), item().id, how.toString(QUrl::FullyEncoded));
        f.soundIndex = m_sound;
        const bool own = std::any_of(m_streams.cbegin(), m_streams.cend(), [this](const Stream& one) { return one.index == m_subtitle && one.type == QLatin1String("Subtitle") && !one.external; });
        if (own) f.subtitleIndex = m_subtitle;
        else f.subtitle = q("no");
    }
    m_begun = false;
    emit ready(f);
    emit changed();
}

void JellyFilm::opened(VideoEngine& e)
{
    // Subtitles that aren't in what is played come as a file of their own.
    for (const Stream& s : std::as_const(m_streams))
        if (s.type == QLatin1String("Subtitle") && s.index == m_subtitle && s.text && (s.external || m_converted)) e.addSubtitle(subtitleAddress(s), s.title, s.language);
    report(e, true);
}

QString JellyFilm::subtitleAddress(const Stream& s) const
{
    if (!s.address.isEmpty()) return s.address.startsWith(QLatin1Char('/')) ? m_c.address() + s.address : s.address;
    const QString kind = s.codec == QLatin1String("ass") || s.codec == QLatin1String("ssa") ? s.codec : q("srt");
    return QStringLiteral("%1/Videos/%2/%3/Subtitles/%4/0/Stream.%5").arg(m_c.address(), item().id, m_source).arg(s.index).arg(kind);
}

// ---------------------------------------------------------------------------------------------------------------
// What Jellyfin is told

void JellyFilm::tell(const QString& path, double at, bool paused, const char* event)
{
    QJsonObject o{{q("ItemId"), item().id}, {q("MediaSourceId"), m_source}, {q("PlaySessionId"), m_session}, {q("PositionTicks"), qint64(at * kTicks)}, {q("IsPaused"), paused}, {q("IsMuted"), m_muted},
                  {q("VolumeLevel"), qMin(100, m_volume)}, {q("PlayMethod"), m_converted ? q("Transcode") : q("DirectPlay")}, {q("CanSeek"), true}, {q("AudioStreamIndex"), m_sound}, {q("SubtitleStreamIndex"), m_subtitle}};
    if (event) o.insert(q("EventName"), q(event));
    ++m_open;
    const bool look = path.endsWith(QLatin1String("Stopped")) || path.endsWith(QLatin1String("Playing"));
    m_c.send("POST", path, {}, QJsonDocument(o).toJson(QJsonDocument::Compact), [self = QPointer<JellyFilm>(this), c = QPointer<JellyfinClient>(&m_c), d = m_do, id = item().id, look](const JellyfinClient::Answer& a) {
        if (self) --self->m_open;
        if (!look || !a.ok() || !c) return;
        // Where it was left, and that a watched one isn't watched any more once it's begun again, is Jellyfin's to say: its
        // places show it at once.
        c->get(q("/Items/") + id, {{q("userId"), c->userId()}}, [d](const JellyfinClient::Answer& b) {
            const Item now = b.ok() ? parseItem(b.json().object()) : Item();
            if (d && !now.id.isEmpty()) emit d->changed(now);
        });
    }, 8000);
}

void JellyFilm::report(const VideoEngine& e, bool now)
{
    if (m_session.isEmpty()) return;
    m_from = e.at();
    m_volume = e.volume();
    m_muted = e.muted();
    if (!std::exchange(m_begun, true)) {
        m_seconds = 0;
        return tell(q("/Sessions/Playing"), e.at(), e.paused());
    }
    if (!now && ++m_seconds < 10) return;
    m_seconds = 0;
    tell(q("/Sessions/Playing/Progress"), e.at(), e.paused(), now ? e.paused() ? "Pause" : "Unpause" : "TimeUpdate");
}

void JellyFilm::over(double at, bool finished)
{
    ++m_round;                                                // an answer still on its way isn't wanted any more
    if (m_session.isEmpty()) return;
    if (std::exchange(m_begun, false)) tell(q("/Sessions/Playing/Stopped"), finished ? qMax(at, double(item().ticks) / kTicks) : at, false);
    if (m_converted) m_c.send("DELETE", q("/Videos/ActiveEncodings"), {{q("deviceId"), m_c.deviceId()}, {q("playSessionId"), m_session}}, {}, [](const JellyfinClient::Answer&) {});
    m_from = finished ? 0 : at;
    if (!finished) m_session.clear();                         // (from its end one can go back into it: then it's told anew)
}

// ---------------------------------------------------------------------------------------------------------------
// Quality, sound, subtitles

QList<FilmSource::Quality> JellyFilm::qualities() const
{
    const Stream* s = film(m_streams.isEmpty() ? item().streams : m_streams);
    if (!s || isSound()) return {};
    const QString size = sizeName(*s);
    QList<Quality> l{{{}, size.isEmpty() ? q("Original") : QStringLiteral("Original, %1").arg(size)}};
    const qint64 rate = s->bitRate > 0 ? s->bitRate : item().bitRate;
    for (const Size& one : kSizes)
        if (s->width > one.width + 40 || (s->width >= one.width - 40 && rate > one.mbit * 1300000LL)) l << Quality{QStringLiteral("%1p").arg(one.height), QStringLiteral("%1p, %2 Mbit/s").arg(one.height).arg(one.mbit)};
    return l;
}

QList<FilmSource::Track> JellyFilm::sounds() const
{
    QList<Track> l;
    for (const Stream& s : m_streams) {
        if (s.type != QLatin1String("Audio")) continue;
        Item one;
        one.streams << s;
        const QString text = soundText(one);
        l << Track{.id = s.index, .name = s.title.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(text, s.title), .chosen = s.index == m_sound};
    }
    return l;
}

QList<FilmSource::Track> JellyFilm::subtitles() const
{
    QList<Track> l;
    for (const Stream& s : m_streams) {
        if (s.type != QLatin1String("Subtitle") || (!m_converted && !s.external)) continue;
        const QString name = language(s.language).isEmpty() ? q("Unknown") : language(s.language);
        l << Track{.id = s.index, .name = s.title.isEmpty() || s.title == name ? s.forced ? QStringLiteral("%1 (Forced)").arg(name) : name : QStringLiteral("%1 (%2)").arg(name, s.title),
                   .whyNot = s.text ? QString() : q("These subtitles are pictures: they only show with the original quality."), .chosen = s.index == m_subtitle};
    }
    return l;
}

QString JellyFilm::languageOf(int index) const
{
    for (const Stream& s : m_streams)
        if (s.index == index) return language(s.language);
    return {};
}

int JellyFilm::like(const char* type, const QString& wanted) const
{
    if (wanted.isEmpty() || wanted == language({})) return -1;
    for (const Stream& s : m_streams)
        if (s.type == QLatin1String(type) && !s.forced && language(s.language) == wanted) return s.index;
    return -1;
}

void JellyFilm::soundChosen(int index)
{
    m_sound = index;
    m_soundWish = languageOf(index);
}

void JellyFilm::subtitleChosen(int index)
{
    m_subtitle = index;
    m_noSubtitle = index < 0;
    m_subtitleWish = index < 0 ? q("off") : languageOf(index);
}

bool JellyFilm::setSound(int index)
{
    if (m_sound == index) return false;
    soundChosen(index);
    return m_converted;
}

void JellyFilm::setSubtitle(VideoEngine& e, int index)
{
    subtitleChosen(index);
    for (const Stream& s : std::as_const(m_streams))
        if (s.index == index && s.text) return e.addSubtitle(subtitleAddress(s), s.title, s.language);
}

// ---------------------------------------------------------------------------------------------------------------
// What comes next

void JellyFilm::askNext()
{
    const Item i = item();
    // Of an album or a season the rest is known; an episode opened by itself goes on with the show.
    if (i.type != QLatin1String("Episode") || i.seriesId.isEmpty() || m_now + 1 < m_items.size()) return;
    m_c.get(QStringLiteral("/Shows/%1/Episodes").arg(i.seriesId), {{q("userId"), m_c.userId()}, {q("startItemId"), i.id}, {q("limit"), q("21")}, {q("isMissing"), q("false")}, {q("fields"), q("Overview")}},
            [self = QPointer<JellyFilm>(this), id = i.id](const JellyfinClient::Answer& a) {
                if (!self || !a.ok() || self->item().id != id || self->m_now + 1 < self->m_items.size()) return;
                const QList<Item> all = parseItems(a.json()).items;
                for (const Item& one : all)
                    if (one.id != id && one.plays()) self->m_items << one;
                if (all.size() > 1) emit self->changed();
            });
}

QList<FilmSource::Next> JellyFilm::next() const
{
    QList<Next> l;
    for (qsizetype k = m_now + 1; k < m_items.size(); ++k) {
        const Item& i = m_items.at(k);
        QString name = i.type == QLatin1String("Episode") && i.episode >= 0 ? QStringLiteral("%1. %2").arg(i.episode).arg(i.name) : i.name;
        if (i.type == QLatin1String("Episode") && i.season >= 0 && i.season != item().season) name.prepend(QStringLiteral("Season %1, ").arg(i.season));
        l << Next{i.id, name, i.ticks > 0 ? isSound() ? clock(i.ticks) : length(i.ticks) : QString()};
    }
    return l;
}

bool JellyFilm::go(const QString& id)
{
    for (qsizetype k = m_now + 1; k < m_items.size(); ++k) {
        if (m_items.at(k).id != id) continue;
        m_now = k;
        m_from = 0;
        m_source.clear();
        m_streams.clear();
        m_chapters.clear();
        m_session.clear();
        m_begun = m_noSubtitle = false;
        m_sound = m_subtitle = -1;
        emit changed();
        return true;
    }
    return false;
}
