// Theme table and the function that styles the whole app (or one widget, for hover previews) from it.
#pragma once

#include <QHash>
#include <QList>
#include <QPalette>
#include <QString>
#include <QStringList>

class QWidget;

namespace themes {

// Color keys: bg card border text muted accent accent_hover accent_text input track log_bg
//             ok ok_bg warn warn_bg warn_border err err_bg
struct Theme {
    QString group;  // menu group, e.g. "Dark Themes"
    QString name;   // shown in the menu
    QString key;    // saved in settings
    QHash<QString, QString> colors;
    QString c(const QString& k) const { return colors.value(k); }
};

const QList<Theme>& all();
const Theme* find(const QString& key);
QStringList groups();          // menu order
bool systemIsDark();
QString fixedFamily();         // letters that are all as wide: Cascadia Mono, Consolas, or the desktop's own
const Theme& forChoice(const QString& key);  // "system" or unknown keys -> Light/Dark by the OS setting

QPalette palette(const Theme& t);           // its colors as Qt's own (what painted parts read)
const Theme* now();                          // the whole app's theme; nullptr before the first apply()
// The color of a dot or a line that stands for a state (ok, warn, err ...). On light backgrounds the words' "warn" is a dark brown,
// too near to the red of "err" for something that small: there it is a real amber.
QColor mark(const Theme& t, const QString& tone);

// The app's base look (BaseStyle.h): Fusion with the app's own ways. Called once, right after the QApplication is made:
// from main() and from every test or screenshot program, instead of QApplication::setStyle("Fusion").
void installStyle();

// Style the whole application. It takes a while (0.8 s with all pages): Qt goes through every widget once for each widget
// around it.
void apply(const Theme& t);
// The theme the pointer is on: the app's colors, and the style of these parts of the window (what is seen of it) with all
// that is in them. Many times faster than apply(), and it looks the same. endPreview: back to the theme in use.
void preview(const Theme& t, const QList<QWidget*>& parts);
void endPreview(const Theme& t, const QList<QWidget*>& parts);

}  // namespace themes
