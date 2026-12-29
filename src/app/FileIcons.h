// The app's line icons (the sidebar, the file manager, the guide): SVG drawings in a 24 x 24 box, stroked in any color,
// drawn once per size and color and kept.
#pragma once

#include "core/FileKinds.h"

#include <QColor>
#include <QIcon>
#include <QPalette>
#include <QPixmap>
#include <QString>

class QPainter;

namespace icons {

// The SVG elements of an icon ("folder", "trash", "copy"...); empty for a name there is none of.
QString paths(const QString& name);
QStringList names();                                      // tests: every icon there is

// px: its width and height in device-independent pixels. fill: the outline is filled with a faint tint of the color.
QPixmap pixmap(const QString& name, const QColor& color, int px, qreal dpr, bool fill = false);
QIcon icon(const QString& name, const QColor& color, int px = 18);
void paint(QPainter* p, const QString& name, const QRectF& box, const QColor& color, bool fill = false);

// A file's icon and color by its kind, readable on the palette's background.
QString nameOf(core::files::Kind kind);
QColor colorOf(core::files::Kind kind, const QPalette& pal);
QIcon forEntry(const core::RemoteEntry& e, int px = 18);   // in the app's palette, with its own colors

}  // namespace icons
