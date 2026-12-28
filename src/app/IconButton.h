// A flat button of the header with a line drawing in the theme's text color (redrawn when the theme changes).
#pragma once

#include <QIcon>
#include <QToolButton>

class IconButton : public QToolButton {
public:
    // paths: SVG elements in a 24 x 24 box, stroked; fill='currentColor' fills one with the same color.
    explicit IconButton(const QString& paths, QWidget* parent = nullptr);
    void setPaths(const QString& paths);

    static QString panelOpenPaths();       // a window with its left panel there (the sidebar is shown)
    static QString panelFoldedPaths();     // a window without it, and an arrow where it comes from (folded away)
    static QString upPaths();              // an arrow up out of a folder (".." in the server's list)
    static QIcon draw(const QString& paths, const QColor& color, const QSize& size);

protected:
    void changeEvent(QEvent* e) override;

private:
    void redraw();
    QString m_paths;
};
