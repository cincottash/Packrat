#include "IconImages.h"

#include "core/Guide.h"

#include <QHash>
#include <QPainter>
#include <QSvgRenderer>

namespace {

// Lines on a 24x24 grid, as SVG paths.
const QHash<QString, QString>& paths()
{
    static const QHash<QString, QString> p{
        {QStringLiteral("back"), QStringLiteral("M15 5l-7 7 7 7")},
        {QStringLiteral("next"), QStringLiteral("M9 5l7 7-7 7")},
        {QStringLiteral("close"), QStringLiteral("M6 6l12 12M18 6L6 18")},
        {QStringLiteral("check"), QStringLiteral("M5 12.5l4.5 4.5L19 7.5")},
        {QStringLiteral("plus"), QStringLiteral("M12 5v14M5 12h14")},
        {QStringLiteral("minus"), QStringLiteral("M5 12h14")},
        {QStringLiteral("search"), QStringLiteral("M17 11a6 6 0 1 1-12 0a6 6 0 1 1 12 0M20 20l-4.7-4.7")},
        {QStringLiteral("home"), QStringLiteral("M4 11l8-7 8 7M6 9.5V20h12V9.5")},
        {QStringLiteral("bookmark"), QStringLiteral("M7 3h10v18l-5-4-5 4z")},
        {QStringLiteral("more"), QStringLiteral("M4.2 12a0.8 0.8 0 1 0 1.6 0a0.8 0.8 0 1 0-1.6 0zM11.2 12a0.8 0.8 0 1 0 1.6 0a0.8 0.8 0 1 0-1.6 0z"
                                                "M18.2 12a0.8 0.8 0 1 0 1.6 0a0.8 0.8 0 1 0-1.6 0z")},   // smaller than the line is wide: no hole
        {QStringLiteral("settings"), QStringLiteral("M4 7h10M18 7h2M4 17h2M10 17h10M18 7a2 2 0 1 1-4 0a2 2 0 1 1 4 0M10 17a2 2 0 1 1-4 0a2 2 0 1 1 4 0")},
        {QStringLiteral("folder"), QStringLiteral("M3 6a1 1 0 0 1 1-1h5l2 3h9a1 1 0 0 1 1 1v9a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1z")},
        {QStringLiteral("file"), QStringLiteral("M6 3h8l4 4v14H6z")},
        {QStringLiteral("text"), QStringLiteral("M6 3h8l4 4v14H6zM9 12h6M9 16h6")},
        {QStringLiteral("video"), QStringLiteral("M5 4h14a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2zM8 4v16M16 4v16M3 12h18M3 8h5M3 16h5M16 8h5M16 16h5")},
        {QStringLiteral("subtitles"), QStringLiteral("M5 5h14a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2zM7 12h5M15 12h2M7 15.500h2M12 15.500h5")},
        {QStringLiteral("disc"), QStringLiteral("M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18zM12 14.500a2.500 2.500 0 1 0 0-5 2.500 2.500 0 0 0 0 5z")},
        {QStringLiteral("grid"), QStringLiteral("M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z")},
        {QStringLiteral("list"), QStringLiteral("M8 6h13M8 12h13M8 18h13M3.5 6h.01M3.5 12h.01M3.5 18h.01")},
        {QStringLiteral("download"), QStringLiteral("M12 4v12M7 11l5 5 5-5M4 20h16")},
        {QStringLiteral("guide"), QStringLiteral("M5 4h6a2 2 0 0 1 2 2v14a2 2 0 0 0-2-2H5zM13 6a2 2 0 0 1 2-2h5v14h-5a2 2 0 0 0-2 2")},
        {QStringLiteral("audio"), QStringLiteral("M9 18V6l10-2v12M9 18a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M19 16a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0")},
        {QStringLiteral("image"), QStringLiteral("M4 5h16v14H4zM4 16l5-5 4 4 3-3 4 4M16 9h.01")},
        {QStringLiteral("archive"), QStringLiteral("M4 4h16v5H4zM5.5 9v11h13V9M10 13h4")},
        {QStringLiteral("console"), QStringLiteral("M5 7l5 5-5 5M12 18h7")},
        {QStringLiteral("network"), QStringLiteral("M14.5 5a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M7.5 18a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0"
                                                   "M21.5 18a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M10.9 7.3L6.2 15.8M13.1 7.3l4.7 8.5M7.5 18h9")},
        {QStringLiteral("refresh"), QStringLiteral("M20 11a8 8 0 1 0-2.3 6.2M20 4v7h-7")},
        {QStringLiteral("devices"), QStringLiteral("M12 15H4a1 1 0 0 1-1-1V6a1 1 0 0 1 1-1h13a1 1 0 0 1 1 1v2M7 19h5M10 15v4M15 11h5a1 1 0 0 1 1 1v7a1 1 0 0 1-1 1h-5a1 1 0 0 1-1-1v-7a1 1 0 0 1 1-1z")},
        {QStringLiteral("servers"), QStringLiteral("M5 4h14a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2z"
                                                   "M5 13h14a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2zM7 7.5h.01M7 16.5h.01")},
        {QStringLiteral("drive"), QStringLiteral("M5 13h14a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2zM5 13l2-8h10l2 8M7 16.5h.01")},
        {QStringLiteral("overview"), QStringLiteral("M3 14.5a9 9 0 0 1 18 0M12 14.5l4-5.5M5.5 19.5h13")},
        {QStringLiteral("jellyfin"), QStringLiteral("M12 2.700C8 2.700 2 14.700 4 18.700c1.300 2.700 14.700 2.700 16 0 2-4-4-16-8-16zM12 9.300c-2 0-4 5.300-3.300 6.700.700 1.300 6 1.300 6.700 0C16 14.700 14 9.300 12 9.300z")},
        {QStringLiteral("tv"), QStringLiteral("M3 7h18v12H3zM8 2l4 5 4-5")},
        {QStringLiteral("activity"), QStringLiteral("M3 12h4l2.500-7 4 14 2.500-7h5")},   // the PC app's for Services
        {QStringLiteral("redo"), QStringLiteral("M15 5l5 5-5 5M20 10H10a5 5 0 0 0 0 10h3")},
        {QStringLiteral("undo"), QStringLiteral("M9 5L4 10l5 5M4 10h10a5 5 0 0 1 0 10h-3")},
        {QStringLiteral("up"), QStringLiteral("M12 19V5M6 11l6-6 6 6")},
        {QStringLiteral("down"), QStringLiteral("M12 5v14M6 13l6 6 6-6")},
        {QStringLiteral("left"), QStringLiteral("M19 12H5M11 6l-6 6 6 6")},
        {QStringLiteral("right"), QStringLiteral("M5 12h14M13 6l6 6-6 6")},
        {QStringLiteral("rename"), QStringLiteral("M12 8H3v8h9M20 8h1v8h-1M16 4v16M14 4h4M14 20h4")},
        {QStringLiteral("letters"), QStringLiteral("M3 18l4-12 4 12M4.4 14h5.2M14 7h7l-7 10h7")},
        {QStringLiteral("clock"), QStringLiteral("M21 12a9 9 0 1 1-18 0a9 9 0 1 1 18 0M12 7v5l3.500 2")},
        {QStringLiteral("sizes"), QStringLiteral("M4 6h16M4 12h11M4 18h6")},
        {QStringLiteral("power"), QStringLiteral("M12 3v9M7.500 5.700a8 8 0 1 0 9 0")},
        {QStringLiteral("eyeoff"), QStringLiteral("M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12zM15 12a3 3 0 1 1-6 0a3 3 0 1 1 6 0M4.5 19.5l15-15")},
        {QStringLiteral("upload"), QStringLiteral("M12 15V4M7 9l5-5 5 5M5 15v5h14v-5")},
        {QStringLiteral("phone"), QStringLiteral("M8 3h8a1.5 1.5 0 0 1 1.5 1.5v15A1.5 1.5 0 0 1 16 21H8a1.5 1.5 0 0 1-1.5-1.5v-15A1.5 1.5 0 0 1 8 3z"
                                                 "M12 7v7M9 11.5l3 3 3-3")},
        {QStringLiteral("copy"), QStringLiteral("M9 9h11v11H9zM5 15H4V4h11v1")},
        {QStringLiteral("cut"), QStringLiteral("M9 7a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M9 17a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M8.4 8.6L20 18M8.4 15.4L20 6")},
        {QStringLiteral("paste"), QStringLiteral("M8 5H5v16h14V5h-3M8 3h8v4H8z")},
        {QStringLiteral("edit"), QStringLiteral("M5 19l1-4L16.5 4.5l3 3L9 18zM14.5 6.5l3 3")},
        {QStringLiteral("trash"), QStringLiteral("M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13")},
        {QStringLiteral("info"), QStringLiteral("M21 12a9 9 0 1 1-18 0a9 9 0 1 1 18 0M12 11v5M12 8h.01")},
        {QStringLiteral("tip"), QStringLiteral("M9 18h6M10.500 21h3M12 3a6 6 0 0 1 3.500 10.900c-.5.4-.7.8-.7 1.300H9.200c0-.5-.2-.9-.7-1.300A6 6 0 0 1 12 3z")},
        {QStringLiteral("alert"), QStringLiteral("M12 3.500l9.500 16.500H2.500zM12 10v4M12 17h.01")},
        {QStringLiteral("eye"), QStringLiteral("M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12zM15 12a3 3 0 1 1-6 0a3 3 0 1 1 6 0")},
        {QStringLiteral("select"), QStringLiteral("M4 4h16v16H4zM8 12.5l3 3 5.5-6.5")},
        {QStringLiteral("sort"), QStringLiteral("M7 20V4M3 8l4-4 4 4M17 4v16M13 16l4 4 4-4")},
        {QStringLiteral("lock"), QStringLiteral("M7 11h10a2 2 0 0 1 2 2v5.5a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2V13a2 2 0 0 1 2-2zM8 11V8a4 4 0 0 1 8 0v3")},
        {QStringLiteral("key"), QStringLiteral("M12 15a4 4 0 1 1-8 0a4 4 0 1 1 8 0M11 12l8.5-8.5M16 7l3 3")},
        {QStringLiteral("scan"), QStringLiteral("M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5M8 8h3v3H8zM13 13h3v3h-3zM13 8h3M8 13v3")},
        {QStringLiteral("log"), QStringLiteral("M5 6h14M5 10h14M5 14h9M5 18h11")},
        {QStringLiteral("stop"), QStringLiteral("M7 7h10v10H7z")},
        {QStringLiteral("docker"), QStringLiteral("M3 13h5.4v5.4H3zM9.3 13h5.4v5.4H9.3zM15.6 13H21v5.4h-5.4zM6.2 6.7h5.4v5.4H6.2zM12.5 6.7h5.4v5.4h-5.4z")},
        {QStringLiteral("pause"), QStringLiteral("M8 5v14M16 5v14")},
        {QStringLiteral("play"), QStringLiteral("M8 5l11 7-11 7z")},
        {QStringLiteral("open"), QStringLiteral("M14 4h6v6M20 4l-9 9M18 14v6H4V6h6")},
    };
    return p;
}

}  // namespace

QImage IconImages::requestImage(const QString& id, QSize* size, const QSize& wanted)
{
    const QStringList parts = id.split(QLatin1Char('/'));
    if (parts.value(0) == QLatin1String("drawing")) {                 // the guide's, "drawing/anywhere/dark"
        const QSize s = wanted.isValid() && !wanted.isEmpty() ? wanted : QSize(234, 122);
        if (size) *size = s;
        QImage image(s, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QSvgRenderer drawing(core::guide::drawing(parts.value(1), parts.value(2) == QLatin1String("dark")));
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        drawing.render(&p, QRectF(QPointF(), QSizeF(s)));
        return image;
    }
    const QString path = paths().value(parts.value(0));
    const QColor color(QLatin1Char('#') + parts.value(1));
    if (path.isEmpty() || !color.isValid()) qWarning("There's no icon \"%s\"", qPrintable(id));
    const QSize s = wanted.isValid() && !wanted.isEmpty() ? wanted : QSize(24, 24);
    if (size) *size = s;
    QImage image(s, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    const QString svg = QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><path d=\"%1\" fill=\"%2\" stroke=\"%3\" "
                                       "stroke-width=\"1.9\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>")
                            .arg(path, parts.value(2) == QLatin1String("filled") ? color.name() : QStringLiteral("none"), color.name());
    QSvgRenderer renderer(svg.toUtf8());
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(color.alphaF());
    renderer.render(&p, QRectF(QPointF(), QSizeF(s)));
    return image;
}
