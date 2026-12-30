// The PC app's terminal: a window onto a TerminalScreen. Scroll back with the wheel; select with the mouse;
// Ctrl+Shift+C copies, Ctrl+Shift+V pastes.
#pragma once

#include "TerminalScreen.h"

#include <QWidget>

class QScrollBar;

class TerminalWidget : public QWidget {
    Q_OBJECT
public:
    explicit TerminalWidget(QWidget* parent = nullptr);

    void feed(const QByteArray& data) { m_term.feed(data); }   // what the server sent
    int columns() const { return m_term.columns(); }
    int rows() const { return m_term.rows(); }
    void setColors(const QColor& text, const QColor& background, const QColor& selection) { m_term.setColors(text, background, selection); }
    QString lineText(int row) const { return m_term.lineText(row); }   // the screen's text, for tests and copying
    QString selectedText() const { return m_term.selectedText(); }
    void paste(const QString& text) { m_term.paste(text); }
    TerminalScreen& screen() { return m_term; }
    void setTextSize(int points);

signals:
    void send(const QByteArray& data);            // keys typed, for the server
    void sizeChanged(int columns, int rows);
    void titleChanged(const QString& title);
    void textSizeWanted(int steps);               // Ctrl and the wheel: larger (> 0) or smaller

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    bool focusNextPrevChild(bool) override { return false; }   // Tab goes to the server, not to the next control
    bool event(QEvent* e) override;

private:
    void fit();                                   // as many rows and columns as there is room for
    void fitSide();                               // the scroll bar for lines longer than the window
    TerminalScreen m_term;
    QScrollBar* m_side;
    bool m_selecting = false;
    int m_wheel = 0;                  // parts of a line
    int m_zoom = 0;                   // the same with Ctrl
    QPoint m_selA{-1, -1}, m_selB{-1, -1};       // the cells the mouse went down on and is on now
};
