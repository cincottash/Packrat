// A flat button of the header with a line drawing in the theme's text color (redrawn when the theme changes).
#pragma once

#include <QIcon>
#include <QToolButton>

class IconButton : public QToolButton {
public:
    explicit IconButton(const QString& paths, QWidget* parent = nullptr);   // SVG elements in a 24 x 24 box, stroked

    static QString panelPaths();           // a window with its left panel (show or hide the sidebar)
    static QString upPaths();              // an arrow up out of a folder (".." in the server's list)
    static QIcon draw(const QString& paths, const QColor& color, const QSize& size);

protected:
    void changeEvent(QEvent* e) override;

private:
    void redraw();
    const QString m_paths;
};
