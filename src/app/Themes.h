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
const Theme& forChoice(const QString& key);  // "system" or unknown keys -> Light/Dark by the OS setting

QPalette palette(const Theme& t);           // its colors as Qt's own (what painted parts read)
const Theme* now();                          // the whole app's theme; nullptr before the first apply()
// The color of a dot or a line that stands for a state (ok, warn, err ...). On light backgrounds the words' "warn" is a dark brown,
// too near to the red of "err" for something that small: there it is a real amber.
QColor mark(const Theme& t, const QString& tone);

// The app's base look (BaseStyle.h): Fusion with the app's own ways. Called once, right after the QApplication is made:
// from main() and from every test or screenshot program, instead of QApplication::setStyle("Fusion").
void installStyle();

// Style the whole application, or only `only` and its children (for previews).
void apply(const Theme& t, QWidget* only = nullptr);
// In a preview: what still has the app's own colors gets those of the theme pointed at. The new style sheet gives widgets that
// an old one had colored their palette from before it back, and what a page makes anew has the app's (links, chosen rows, pills:
// they paint themselves). What the style sheet says stays.
void recolor(QWidget* only);

}  // namespace themes
