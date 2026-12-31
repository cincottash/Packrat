// What the window itself has to offer to Go to Anything: the pages, every command of its menus and of the pages', the settings.
#pragma once

#include "GoSource.h"

#include <QStringList>

class MainWindow;
class QMenu;

class GoWindow : public GoSource {
public:
    explicit GoWindow(MainWindow& window) : w(window) {}
    void goEntries(QList<GoEntry>& to) const override;

private:
    void commands(QMenu* menu, const QString& where, const QString& page, int likely, QList<GoEntry>& to) const;
    void commandsIn(QMenu* menu, const QStringList& where, const QString& page, int likely, const QString& whyNot, QList<GoEntry>& to) const;
    void settings(QList<GoEntry>& to) const;
    MainWindow& w;
};
