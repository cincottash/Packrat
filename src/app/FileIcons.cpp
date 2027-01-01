#include "FileIcons.h"

#include <QApplication>
#include <QHash>
#include <QPainter>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>

namespace icons {

namespace {

const QHash<QString, QString>& all()
{
    static const QHash<QString, QString> h = {
        // The pages
        {QStringLiteral("youtube"), QStringLiteral("M7 5l11 7-11 7z")},
        {QStringLiteral("torrents"), QStringLiteral("M12 4v12M7 11l5 5 5-5M4 20h16")},
        {QStringLiteral("staging"), QStringLiteral("M4 4h8l8 8-8 8-8-8zM8 8h.01")},
        {QStringLiteral("transfer"), QStringLiteral("M4 8h14l-4-4M20 16H6l4 4")},
        {QStringLiteral("server"), QStringLiteral("M3 7a2 2 0 0 1 2-2h4l2 2.5h8a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z")},
        {QStringLiteral("chart"), QStringLiteral("M4 20h16M7 16v-5M12 16V6M17 16v-8")},
        {QStringLiteral("overview"), QStringLiteral("M3 14.5a9 9 0 0 1 18 0M12 14.5l4-5.5M5.5 19.5h13")},
        {QStringLiteral("console"), QStringLiteral("M4 6l5 5-5 5M12 18h8")},
        {QStringLiteral("network"), QStringLiteral("M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM3 12h18M12 3c3 3 3 15 0 18M12 3c-3 3-3 15 0 18")},
        {QStringLiteral("tailscale"), QStringLiteral("M12 3l8 3v6c0 5-3.5 8-8 9-4.5-1-8-4-8-9V6z")},
        {QStringLiteral("docker"), QStringLiteral("M12 3l8 4.5v9L12 21l-8-4.5v-9zM4 7.5l8 4.500 8-4.500M12 12v9")},
        {QStringLiteral("vpn"), QStringLiteral("M6 11h12a1 1 0 0 1 1 1v7a1 1 0 0 1-1 1H6a1 1 0 0 1-1-1v-7a1 1 0 0 1 1-1zM8.500 11V7.500a3.500 3.500 0 0 1 7 0V11")},
        {QStringLiteral("power"), QStringLiteral("M12 3v8.500M7.200 6.500a8.200 8.200 0 1 0 9.600 0")},
        {QStringLiteral("shield"), QStringLiteral("M12 3l8 3v6c0 5-3.500 8-8 9-4.500-1-8-4-8-9V6zM8.500 12l2.5 2.5 4.5-4.5")},
        {QStringLiteral("person"), QStringLiteral("M12 12a4 4 0 1 0 0-8 4 4 0 0 0 0 8zM4.500 20.500a7.500 7.500 0 0 1 15 0")},
        {QStringLiteral("alert"), QStringLiteral("M12 4l9.500 16h-19zM12 10v4.500M12 17.300h.01")},
        {QStringLiteral("librarycheck"), QStringLiteral("M11 4a7 7 0 1 0 0 14a7 7 0 1 0 0-14zM20.500 20.500l-4.500-4.500M8 11.200l2.200 2.200 4-4.400")},
        {QStringLiteral("jellyfin"), QStringLiteral("M12 2.700C8 2.700 2 14.700 4 18.700c1.300 2.700 14.700 2.700 16 0 2-4-4-16-8-16zM12 9.300c-2 0-4 5.300-3.300 6.700.700 1.300 6 1.300 6.700 0C16 14.700 14 9.300 12 9.300z")},
        {QStringLiteral("guide"), QStringLiteral("M5 4h6a2 2 0 0 1 2 2v14a2 2 0 0 0-2-2H5zM13 6a2 2 0 0 1 2-2h5v14h-5a2 2 0 0 0-2 2")},
        // Files
        {QStringLiteral("folder"), QStringLiteral("M3 7a2 2 0 0 1 2-2h4l2 2.5h8a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z")},
        {QStringLiteral("video"), QStringLiteral("M5 4h14a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2zM8 4v16M16 4v16M3 12h18M3 8h5M3 16h5M16 8h5M16 16h5")},
        {QStringLiteral("picture"), QStringLiteral("M5 4h14a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2zM8.5 11a1.5 1.5 0 1 0 0-3 1.5 1.5 0 0 0 0 3zM21 15l-5-5L5 20")},
        {QStringLiteral("text"), QStringLiteral("M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8zM14 3v5h5M8.5 13h7M8.5 16.5h5")},
        {QStringLiteral("file"), QStringLiteral("M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8zM14 3v5h5")},
        {QStringLiteral("archive"), QStringLiteral("M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8zM14 3v5h5M10 5v2M10 9v2M10 13v4")},
        {QStringLiteral("music"), QStringLiteral("M9 18V6l11-2v12M9 18a3 3 0 1 1-6 0 3 3 0 0 1 6 0zM20 16a3 3 0 1 1-6 0 3 3 0 0 1 6 0z")},
        {QStringLiteral("subtitles"), QStringLiteral("M5 5h14a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2zM7 12h5M15 12h2M7 15.500h2M12 15.500h5")},
        {QStringLiteral("disc"), QStringLiteral("M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM12 14.500a2.500 2.500 0 1 0 0-5 2.500 2.500 0 0 0 0 5z")},
        // Places
        {QStringLiteral("home"), QStringLiteral("M4 11l8-7 8 7v8a1 1 0 0 1-1 1h-5v-6h-4v6H5a1 1 0 0 1-1-1z")},
        {QStringLiteral("drive"), QStringLiteral("M4 4h16v6H4zM4 14h16v6H4zM7.5 7h.01M7.5 17h.01")},
        {QStringLiteral("scheduler"), QStringLiteral("M12 21a8 8 0 1 0 0-16 8 8 0 0 0 0 16zM12 9v4.500l3 2M5 3L2.500 5.500M19 3l2.500 2.500")},
        {QStringLiteral("clock"), QStringLiteral("M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM12 7v5l3.500 2")},
        // Going
        {QStringLiteral("back"), QStringLiteral("M19 12H5M11 18l-6-6 6-6")},
        {QStringLiteral("forward"), QStringLiteral("M5 12h14M13 6l6 6-6 6")},
        {QStringLiteral("up"), QStringLiteral("M12 19V5M6 11l6-6 6 6")},
        {QStringLiteral("into"), QStringLiteral("M13 4.5h6.5v15H13M4 12h10.5M10.5 8l4 4-4 4")},
        {QStringLiteral("space"), QStringLiteral("M10.5 4.2a8.2 8.2 0 1 0 9.3 9.3h-9.3zM14.5 3.6a8.2 8.2 0 0 1 5.9 5.9h-5.9z")},
        {QStringLiteral("room"), QStringLiteral("M4 9V5a1 1 0 0 1 1-1h4M15 4h4a1 1 0 0 1 1 1v4M20 15v4a1 1 0 0 1-1 1h-4M9 20H5a1 1 0 0 1-1-1v-4")},
        {QStringLiteral("backup"), QStringLiteral("M4 4h16v5H4zM5.5 9v10a1 1 0 0 0 1 1h11a1 1 0 0 0 1-1V9M10 13h4")},
        {QStringLiteral("refresh"), QStringLiteral("M20 11a8 8 0 1 0-1.5 5.5M20 5v6h-6")},
        {QStringLiteral("search"), QStringLiteral("M11 18a7 7 0 1 0 0-14 7 7 0 0 0 0 14zM20.5 20.5L16 16")},
        {QStringLiteral("right"), QStringLiteral("M9 6l6 6-6 6")},
        {QStringLiteral("down"), QStringLiteral("M6 9l6 6 6-6")},
        {QStringLiteral("fold"), QStringLiteral("M6 15l6-6 6 6")},
        // Commands
        {QStringLiteral("plus"), QStringLiteral("M12 5v14M5 12h14")},
        {QStringLiteral("feed"), QStringLiteral("M5 19h.01M5 12a7 7 0 0 1 7 7M5 5a14 14 0 0 1 14 14")},
        {QStringLiteral("minus"), QStringLiteral("M6 12h12")},
        {QStringLiteral("close"), QStringLiteral("M6 6l12 12M18 6L6 18")},
        {QStringLiteral("more"), QStringLiteral("M4.200 12a.8.8 0 1 0 1.600 0a.8.8 0 1 0-1.600 0M11.200 12a.8.8 0 1 0 1.600 0a.8.8 0 1 0-1.600 0M18.200 12a.8.8 0 1 0 1.600 0a.8.8 0 1 0-1.600 0")},
        {QStringLiteral("check"), QStringLiteral("M5 13l5 5 9-11")},
        {QStringLiteral("upload"), QStringLiteral("M12 16V4M7 9l5-5 5 5M4 20h16")},
        {QStringLiteral("download"), QStringLiteral("M12 4v12M7 11l5 5 5-5M4 20h16")},
        {QStringLiteral("cut"), QStringLiteral("M6 9a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM6 21a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM20 4L8.1 15.9M14.5 14.5L20 20M8.1 8.1L12 12")},
        {QStringLiteral("copy"), QStringLiteral("M10 8h9a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2h-9a2 2 0 0 1-2-2v-9a2 2 0 0 1 2-2zM4 16a2 2 0 0 1-1-2V5a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2")},
        {QStringLiteral("duplicate"), QStringLiteral("M10 8h9a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2h-9a2 2 0 0 1-2-2v-9a2 2 0 0 1 2-2zM4 16a2 2 0 0 1-1-2V5a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2M14.500 11.500v6M11.500 14.500h6")},
        {QStringLiteral("paste"), QStringLiteral("M9 4H7a2 2 0 0 0-2 2v13a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V6a2 2 0 0 0-2-2h-2M9 3h6v3H9z")},
        {QStringLiteral("rename"), QStringLiteral("M4 20h4L19 9l-4-4L4 16zM13 7l4 4")},
        {QStringLiteral("trash"), QStringLiteral("M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 11v5M14 11v5")},
        {QStringLiteral("restore"), QStringLiteral("M4 9h10a5.500 5.500 0 0 1 0 11H8M8 5L4 9l4 4")},
        {QStringLiteral("pin"), QStringLiteral("M9 4h6l-1 6 3 3H7l3-3zM12 13v7")},
        {QStringLiteral("link"), QStringLiteral("M10 14a4 4 0 0 0 6 .5l3-3a4 4 0 0 0-6-6l-1 1M14 10a4 4 0 0 0-6-.5l-3 3a4 4 0 0 0 6 6l1-1")},
        {QStringLiteral("unlink"), QStringLiteral("M9 17H7A5 5 0 0 1 7 7h1M15 7h2a5 5 0 0 1 3.500 8.500M4 4l16 16")},
        {QStringLiteral("lock"), QStringLiteral("M6 11h12a1 1 0 0 1 1 1v7a1 1 0 0 1-1 1H6a1 1 0 0 1-1-1v-7a1 1 0 0 1 1-1zM8.500 11V7.500a3.500 3.500 0 0 1 7 0V11")},
        {QStringLiteral("extract"), QStringLiteral("M4 13v5a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-5M12 15V4M8 8l4-4 4 4")},
        {QStringLiteral("tab"), QStringLiteral("M3 19V6a2 2 0 0 1 2-2h6v5h10v10a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1zM11 4h8a2 2 0 0 1 2 2v3")},
        {QStringLiteral("eye"), QStringLiteral("M2.500 12S6 5.500 12 5.500 21.500 12 21.500 12 18 18.500 12 18.500 2.500 12 2.500 12zM12 14.800a2.800 2.800 0 1 0 0-5.600 2.800 2.800 0 0 0 0 5.600z")},
        {QStringLiteral("question"), QStringLiteral("M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM9.600 9.500a2.500 2.500 0 1 1 3.600 2.250c-.750.400-1.200.900-1.200 1.750M12 16.500h.01")},
        {QStringLiteral("info"), QStringLiteral("M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM12 11v5M12 8h.01")},
        // Views
        {QStringLiteral("sort"), QStringLiteral("M7 20V4M3 8l4-4 4 4M17 4v16M13 16l4 4 4-4")},
        {QStringLiteral("list"), QStringLiteral("M8 6h13M8 12h13M8 18h13M3.5 6h.01M3.5 12h.01M3.5 18h.01")},
        {QStringLiteral("grid"), QStringLiteral("M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z")},
        {QStringLiteral("columns"), QStringLiteral("M4 4h16v16H4zM9.3 4v16M14.7 4v16")},
        {QStringLiteral("gallery"), QStringLiteral("M4 4h16v10H4zM4 18h3M10.5 18h3M17 18h3")},
        {QStringLiteral("details"), QStringLiteral("M4 4h16v16H4zM15 4v16")},
        {QStringLiteral("detailsLeft"), QStringLiteral("M4 4h16v16H4zM9 4v16")},
        // Jellyfin
        {QStringLiteral("tv"), QStringLiteral("M3 7h18v12H3zM8 2l4 5 4-5")},
        {QStringLiteral("star"), QStringLiteral("M12.0 3.2L14.4 9.3L20.9 9.7L15.9 13.9L17.5 20.2L12.0 16.7L6.5 20.2L8.1 13.9L3.1 9.7L9.6 9.3z")},
        {QStringLiteral("activity"), QStringLiteral("M3 12h4l2.500-7 4 14 2.500-7h5")},
        {QStringLiteral("tasks"), QStringLiteral("M4 6h2.500M4 12h2.500M4 18h2.500M11 6h9M11 12h9M11 18h9")},
        {QStringLiteral("plug"), QStringLiteral("M8.500 3v5M15.500 3v5M5.500 8h13v4a6.500 6.500 0 0 1-13 0zM12 18.500V22")},
        {QStringLiteral("key"), QStringLiteral("M7.500 7.800a4.200 4.200 0 1 0 0 8.400 4.200 4.200 0 0 0 0-8.400M11.700 12H21v4M17 12v3")},
        {QStringLiteral("save"), QStringLiteral("M4 4h13l3 3v13H4zM8 4v5h7V4M8 20v-6.500h8V20")},
        {QStringLiteral("device"), QStringLiteral("M4 4h16v11H4zM9 20h6M12 15v5")},
        {QStringLiteral("play"), QStringLiteral("M7 4.500l12 7.500-12 7.500z")},
        {QStringLiteral("rewind"), QStringLiteral("M4.500 5v4.500h4.500M4.900 9.500a8 8 0 1 1-0.700 4.300")},
        {QStringLiteral("skip"), QStringLiteral("M19.500 5v4.500h-4.500M19.100 9.500a8 8 0 1 0 0.700 4.300")},
        {QStringLiteral("volume"), QStringLiteral("M4 9.500v5h3.500l4.500 4v-13l-4.500 4zM15.500 9a4.200 4.200 0 0 1 0 6M18 6.500a7.800 7.800 0 0 1 0 11")},
        {QStringLiteral("muted"), QStringLiteral("M4 9.500v5h3.500l4.500 4v-13l-4.500 4zM16 9.500l5 5M21 9.500l-5 5")},
        {QStringLiteral("captions"), QStringLiteral("M4 5.500h16a1 1 0 0 1 1 1v11a1 1 0 0 1-1 1h-16a1 1 0 0 1-1-1v-11a1 1 0 0 1 1-1zM10.500 10.600a2 2 0 1 0 0 2.800M17 10.600a2 2 0 1 0 0 2.800")},
        {QStringLiteral("corner"), QStringLiteral("M10 18.500h-6a1 1 0 0 1-1-1v-11a1 1 0 0 1 1-1h16a1 1 0 0 1 1 1v4M13.500 13.500h7.500v5.500h-7.500z")},
        {QStringLiteral("fullscreen"), QStringLiteral("M4 9v-4.500h4.500M15.500 4.500h4.500v4.500M20 15v4.500h-4.500M8.500 19.500h-4.500v-4.500")},
        {QStringLiteral("windowed"), QStringLiteral("M8.500 4.500v4.500h-4.500M20 9h-4.500v-4.500M15.500 19.500v-4.500h4.500M4 15h4.500v4.500")},
        {QStringLiteral("pause"), QStringLiteral("M8.500 5v14M15.500 5v14")},
        {QStringLiteral("stop"), QStringLiteral("M6 6h12v12H6z")},
        {QStringLiteral("message"), QStringLiteral("M3 5h18v12h-9.500L7 21v-4H3z")},
        // The guide
        {QStringLiteral("phone"), QStringLiteral("M8 3h8a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2zM11 18h2")},
        {QStringLiteral("sliders"), QStringLiteral("M4 8h8M18 8h2M4 16h2M12 16h8M15 5.500a2.500 2.500 0 1 0 0 5 2.500 2.500 0 0 0 0-5zM9 13.500a2.500 2.500 0 1 0 0 5 2.500 2.500 0 0 0 0-5z")},
        {QStringLiteral("settings"), QStringLiteral("M12 15a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.1 2.1M16.3 16.3l2.1 2.1M18.4 5.6l-2.1 2.1M7.7 16.3l-2.1 2.1")},
        {QStringLiteral("sliders"), QStringLiteral("M3 8h9M18 8h3M15 11a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM3 16h3M12 16h9M9 19a3 3 0 1 0 0-6 3 3 0 0 0 0 6z")},
        {QStringLiteral("tip"), QStringLiteral("M9 18h6M10 21h4M8.5 15a6 6 0 1 1 7 0c-.5.5-.5 1-.5 1.5v1.5H9v-1.5c0-.5 0-1-.5-1.5z")},
    };
    return h;
}

bool darkBackground(const QPalette& pal) { return pal.color(QPalette::Base).lightnessF() < 0.5; }

}  // namespace

QString paths(const QString& name)
{
    const QString d = all().value(name);
    return d.isEmpty() ? QString() : QStringLiteral("<path d='%1'/>").arg(d);
}

QStringList names()
{
    QStringList l = all().keys();
    l.sort();
    return l;
}

void paint(QPainter* p, const QString& name, const QRectF& box, const QColor& color, bool fill)
{
    const QString d = all().value(name);
    if (d.isEmpty()) return;
    // A big icon with the same line would look heavy: the line gets thinner with the size, down to 1.3 of 24.
    const double line = box.width() <= 24 ? 1.8 : qMax(1.3, 1.8 - (box.width() - 24) * 0.01);
    QString filled;
    if (fill) filled = QStringLiteral("<path d='%1' fill='%2' fill-opacity='0.25' stroke='none'/>").arg(d, color.name());
    const QString svg = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>%1<path d='%2' fill='none' stroke='%3' stroke-width='%4' "
                                       "stroke-linecap='round' stroke-linejoin='round'/></svg>")
                            .arg(filled, d, color.name(), QString::number(line, 'f', 2));
    QSvgRenderer r(svg.toUtf8());
    const double o = p->opacity();
    if (color.alpha() < 255) p->setOpacity(o * color.alphaF());
    r.render(p, box);
    p->setOpacity(o);
}

QPixmap pixmap(const QString& name, const QColor& color, int px, qreal dpr, bool fill)
{
    static QHash<QString, QPixmap> kept;
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(name, color.name(QColor::HexArgb)).arg(qRound(px * dpr)).arg(int(fill));
    auto it = kept.constFind(key);
    if (it != kept.cend()) return *it;
    if (kept.size() > 600) kept.clear();   // a dozen themes tried out
    const int real = qMax(1, int(std::ceil(px * dpr)));
    QPixmap pm(real, real);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        paint(&p, name, QRectF(0, 0, real, real), color, fill);
    }
    pm.setDevicePixelRatio(real / double(px));
    kept.insert(key, pm);
    return pm;
}

QIcon icon(const QString& name, const QColor& color, int px)
{
    QIcon i;
    for (const qreal scale : {1.0, 1.25, 1.5, 2.0, 3.0}) i.addPixmap(pixmap(name, color, px, scale));
    return i;
}

QString nameOf(core::files::Kind kind)
{
    using core::files::Kind;
    switch (kind) {
    case Kind::Folder: return QStringLiteral("folder");
    case Kind::Video: return QStringLiteral("video");
    case Kind::Picture: return QStringLiteral("picture");
    case Kind::Music: return QStringLiteral("music");
    case Kind::Subtitles: return QStringLiteral("subtitles");
    case Kind::Text: return QStringLiteral("text");
    case Kind::Archive: return QStringLiteral("archive");
    case Kind::Disc: return QStringLiteral("disc");
    case Kind::Other: break;
    }
    return QStringLiteral("file");
}

QColor colorOf(core::files::Kind kind, const QPalette& pal)
{
    using core::files::Kind;
    const bool dark = darkBackground(pal);
    switch (kind) {
    case Kind::Folder: {
        // The theme's accent, as the folder's color everywhere else; made readable where it's close to the background.
        QColor c = pal.color(QPalette::Highlight);
        for (int i = 0; i < 6 && std::abs(c.lightnessF() - pal.color(QPalette::Base).lightnessF()) < 0.42; ++i) c = dark ? c.lighter(118) : c.darker(112);
        return c;
    }
    case Kind::Video: return dark ? QColor(0xb9, 0x9a, 0xff) : QColor(0x6d, 0x45, 0xc9);
    case Kind::Picture: return dark ? QColor(0x5f, 0xd6, 0xa8) : QColor(0x11, 0x7a, 0x52);
    case Kind::Music: return dark ? QColor(0xff, 0x9c, 0xc2) : QColor(0xb8, 0x2d, 0x68);
    case Kind::Archive:
    case Kind::Disc: return dark ? QColor(0xf0, 0xc0, 0x6a) : QColor(0x8f, 0x5d, 0x00);
    case Kind::Subtitles:
    case Kind::Text:
    case Kind::Other: break;
    }
    QColor c = pal.color(QPalette::Text);
    c.setAlphaF(0.72f);
    return c;
}

QIcon forEntry(const core::RemoteEntry& e, int px)
{
    const core::files::Kind k = core::files::kindOf(e);
    const QPalette pal = QApplication::palette();
    QIcon i;
    for (const qreal scale : {1.0, 1.25, 1.5, 2.0, 3.0}) i.addPixmap(pixmap(nameOf(k), colorOf(k, pal), px, scale, k == core::files::Kind::Folder));
    return i;
}

}  // namespace icons
