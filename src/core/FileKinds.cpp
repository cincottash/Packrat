#include "FileKinds.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace core::files {

namespace {

QString suffix(const QString& name)
{
    const QString file = name.section(QLatin1Char('/'), -1);
    const qsizetype dot = file.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? file.mid(dot + 1).toLower() : QString();
}

QString stem(const QString& name)
{
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? name.left(dot) : name;
}

const QHash<QString, Kind>& kinds()
{
    static const QHash<QString, Kind> all = [] {
        QHash<QString, Kind> h;
        const auto add = [&h](Kind k, const char* list) {
            for (const QString& e : QString::fromLatin1(list).split(QLatin1Char(' '))) h.insert(e, k);
        };
        add(Kind::Video, "mkv mp4 avi mov webm m4v ts m2ts mts wmv flv mpg mpeg vob ogv 3gp divx");
        add(Kind::Picture, "jpg jpeg png gif bmp webp ico svg tif tiff heic avif tbn");
        add(Kind::Music, "mp3 flac m4a opus wav ogg oga aac wma ape alac aiff mka m4b");
        add(Kind::Subtitles, "srt ass ssa vtt sub idx sup");
        add(Kind::Text, "txt nfo log md json xml yml yaml ini conf cfg sh py csv toml env service m3u m3u8 cue html htm css js rtf");
        add(Kind::Archive, "zip rar 7z tar gz tgz bz2 tbz2 xz txz zst");
        add(Kind::Disc, "iso img");
        return h;
    }();
    return all;
}

// The names of a folder's poster, the best first.
const QStringList& posterNames()
{
    static const QStringList names = {QStringLiteral("poster"), QStringLiteral("folder"), QStringLiteral("cover"), QStringLiteral("movie"), QStringLiteral("show")};
    return names;
}

bool isPosterFile(const QString& ext)
{
    return ext == QLatin1String("jpg") || ext == QLatin1String("jpeg") || ext == QLatin1String("png") || ext == QLatin1String("webp");
}

}  // namespace

Kind kindOf(const QString& name, bool isDir)
{
    if (isDir) return Kind::Folder;
    const auto it = kinds().constFind(suffix(name));
    if (it != kinds().cend()) return *it;
    const QString n = name.section(QLatin1Char('/'), -1).toLower();
    static const QSet<QString> texts = {QStringLiteral("dockerfile"), QStringLiteral("readme"), QStringLiteral("license"), QStringLiteral("makefile"),
                                        QStringLiteral(".bashrc"), QStringLiteral(".profile"), QStringLiteral(".env"), QStringLiteral(".gitignore")};
    return texts.contains(n) ? Kind::Text : Kind::Other;
}

QString kindWord(const RemoteEntry& e)
{
    if (e.broken) return QStringLiteral("Broken Link");
    switch (kindOf(e)) {
    case Kind::Folder: return e.isLink ? QStringLiteral("Folder (Link)") : QStringLiteral("Folder");
    case Kind::Video: return QStringLiteral("Video");
    case Kind::Picture: return QStringLiteral("Picture");
    case Kind::Music: return QStringLiteral("Music");
    case Kind::Subtitles: return QStringLiteral("Subtitles");
    case Kind::Text: return QStringLiteral("Text");
    case Kind::Archive: return QStringLiteral("Archive");
    case Kind::Disc: return QStringLiteral("Disc Image");
    case Kind::Other: break;
    }
    const QString ext = suffix(e.name).toUpper();
    if (ext == QLatin1String("TORRENT")) return QStringLiteral("Torrent");
    // An "extension" of a dozen letters is a part of the name ("Notes.from the meeting").
    return ext.isEmpty() || ext.size() > 8 || ext.contains(QLatin1Char(' ')) ? QStringLiteral("File") : QStringLiteral("%1 File").arg(ext);
}

bool isPicture(const QString& name)
{
    static const QSet<QString> ext = {QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("gif"),
                                      QStringLiteral("bmp"), QStringLiteral("webp"), QStringLiteral("ico"), QStringLiteral("tbn")};
    return ext.contains(suffix(name));
}

bool isText(const QString& name)
{
    const Kind k = kindOf(name, false);
    return k == Kind::Text || (k == Kind::Subtitles && suffix(name) != QLatin1String("sup") && suffix(name) != QLatin1String("sub"));
}

bool isMedia(const QString& name)
{
    const Kind k = kindOf(name, false);
    return k == Kind::Video || k == Kind::Music;
}

MediaFacts parseMedia(const QString& output)
{
    MediaFacts m;
    QString codec, w;
    int wide = 0;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QString k = line.section(QLatin1Char('='), 0, 0).trimmed(), v = line.section(QLatin1Char('='), 1).trimmed();
        if (k == QLatin1String("codec_name")) codec = v;
        else if (k == QLatin1String("codec_type")) {
            if (v == QLatin1String("audio") && m.sound.isEmpty()) m.sound = codec.toUpper();
        } else if (k == QLatin1String("width")) w = v;
        else if (k == QLatin1String("height")) {
            const int high = v.toInt();
            if (!m.video.isEmpty() || high <= 0) continue;   // the first picture stream: a cover in the file comes later
            wide = w.toInt();
            m.video = QStringLiteral("%1, %2 \u00d7 %3").arg(codec.toUpper(), w, v);
            // By the width as well: a wide-screen film has fewer lines than its name says.
            m.resolution = wide >= 3200 || high >= 2000 ? QStringLiteral("4K")
                           : wide >= 1800 || high >= 1000 ? QStringLiteral("1080p")
                           : wide >= 1200 || high >= 700 ? QStringLiteral("720p")
                                                         : QStringLiteral("%1p").arg(high);
        } else if (k == QLatin1String("duration")) {
            m.seconds = int(v.toDouble() + 0.5);
        }
    }
    return m;
}

bool splitYear(const QString& name, QString* title, QString* year)
{
    static const QRegularExpression re(QStringLiteral("^(.*\\S)\\s*[\\(\\[]((?:18|19|20)\\d\\d)(?:\\s*[-\u2013]\\s*(?:\\d{4})?)?[\\)\\]]\\s*$"));
    const QRegularExpressionMatch m = re.match(name);
    if (!m.hasMatch()) return false;
    if (title) *title = m.captured(1);
    if (year) *year = m.captured(2);
    return true;
}

QHash<QString, Poster> postersIn(const QString& folder, const QList<RemoteEntry>& entries)
{
    QHash<QString, Poster> out;
    // The pictures by their name without the extension, in small letters.
    QHash<QString, const RemoteEntry*> pictures;
    for (const RemoteEntry& e : entries)
        if (!e.isDir && isPicture(e.name)) pictures.insert(stem(e.name).toLower(), &e);
    const auto poster = [&folder](const RemoteEntry& e) {
        return Poster{joinRemote(folder, e.name), e.size, e.modified.isValid() ? e.modified.toSecsSinceEpoch() : 0};
    };
    static const QRegularExpression season(QStringLiteral("^(?:season|staffel|saison)\\s*0*(\\d+)$"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression specials(QStringLiteral("^(?:specials|season\\s*0+)$"), QRegularExpression::CaseInsensitiveOption);
    for (const RemoteEntry& e : entries) {
        const QString path = joinRemote(folder, e.name);
        if (e.isDir) {
            QString key;
            if (specials.match(e.name).hasMatch()) key = QStringLiteral("season-specials-poster");
            else if (const QRegularExpressionMatch m = season.match(e.name); m.hasMatch())
                key = QStringLiteral("season%1-poster").arg(m.captured(1).toInt(), 2, 10, QLatin1Char('0'));
            if (const RemoteEntry* pic = key.isEmpty() ? nullptr : pictures.value(key)) out.insert(path, poster(*pic));
            continue;
        }
        if (isPicture(e.name)) {
            out.insert(path, poster(e));
        } else if (kindOf(e) == Kind::Video) {
            const QString s = stem(e.name).toLower();
            for (const QString& key : {s + QStringLiteral("-poster"), s, s + QStringLiteral("-thumb"), s + QStringLiteral(".poster")})
                if (const RemoteEntry* pic = pictures.value(key)) {
                    out.insert(path, poster(*pic));
                    break;
                }
        }
    }
    return out;
}

QString findPostersCommand(const QString& folder)
{
    QStringList names;
    for (const QString& n : posterNames())
        for (const char* ext : {"jpg", "jpeg", "png", "webp"}) names << QStringLiteral("-iname %1.%2").arg(n, QLatin1String(ext));
    const QString what = QStringLiteral("find . -mindepth 2 -maxdepth 2 \\( %1 \\)").arg(names.join(QStringLiteral(" -o ")));
    // BusyBox's find has no -printf: then the paths alone.
    return QStringLiteral("cd -- %1 2>/dev/null || exit 1; if find . -maxdepth 0 -printf '' >/dev/null 2>&1; "
                          "then %2 -printf '%s\\t%T@\\t%P\\n' 2>/dev/null; else %2 2>/dev/null; fi | head -n 20000")
        .arg(shellQuote(folder), what);
}

QHash<QString, Poster> parsePosters(const QString& folder, const QString& output)
{
    QHash<QString, Poster> out;
    QHash<QString, int> rank;
    for (const QString& line : output.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        Poster p;
        QString rel = line;
        const qsizetype a = line.indexOf(QLatin1Char('\t'));
        const qsizetype b = a < 0 ? -1 : line.indexOf(QLatin1Char('\t'), a + 1);
        if (b > 0) {
            p.size = line.left(a).toLongLong();
            p.modified = line.mid(a + 1, b - a - 1).section(QLatin1Char('.'), 0, 0).toLongLong();
            rel = line.mid(b + 1);
        }
        if (rel.startsWith(QLatin1String("./"))) rel = rel.mid(2);
        const qsizetype slash = rel.indexOf(QLatin1Char('/'));
        if (slash <= 0) continue;
        const QString dir = rel.left(slash), file = rel.mid(slash + 1);
        const int r = int(posterNames().indexOf(stem(file).toLower()));
        if (r < 0 || !isPosterFile(suffix(file))) continue;
        const QString of = joinRemote(folder, dir);
        if (rank.contains(of) && rank.value(of) <= r) continue;
        rank.insert(of, r);
        p.path = joinRemote(folder, rel);
        out.insert(of, p);
    }
    return out;
}

}  // namespace core::files
