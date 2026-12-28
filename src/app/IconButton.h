// A flat button of the header with a line drawing in the theme's text color (redrawn when the theme changes).
#pragma once

#include <QToolButton>

class IconButton : public QToolButton {
public:
    explicit IconButton(const QString& paths, QWidget* parent = nullptr);   // SVG elements in a 24 x 24 box, stroked

    static QString panelPaths();           // a window with its left panel (show or hide the sidebar)

protected:
    void changeEvent(QEvent* e) override;

private:
    void redraw();
    const QString m_paths;
};
