// The card Folders (Staging > Files, Transfer > Send Files): the staging folders, the source folders and the target folders
// as boxes in three columns, with a line from each folder to where its files go. Both pages show the same links.
//
// A line is drawn by dragging from one box to another, or with Link To in a box's menu; a click on a line and Del take it
// away. Everything works with the keyboard too: Tab goes from box to box, the menu key (or Enter) opens a box's menu. The
// card only looks at the folders of this PC; the free space on a server is what was seen there last (FolderFlow::room).
#pragma once

#include "FolderFlow.h"

#include <QAbstractButton>
#include <QList>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <optional>

class QLabel;
class QPainter;
class QMenu;
class QPushButton;
class QScrollArea;
class FlowView;

// One folder.
class FlowBox : public QAbstractButton {
    Q_OBJECT
public:
    enum Column { Staging, Source, Target };
    FlowBox(Column column, int at, FlowView* view, QWidget* parent);
    Column column() const { return m_column; }
    int at() const { return m_at; }
    void show(const QString& name, const QString& path, const QString& fact, const QString& problem, const QString& tip);
    QString name() const { return m_name; }
    QString path() const { return m_path; }
    QString fact() const { return m_fact; }
    QString problem() const { return m_problem; }
    void setAimed(bool on);                                    // a line is being drawn to it
    static constexpr int kHeight = 62;
    QSize sizeHint() const override { return {220, kHeight}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void focusInEvent(QFocusEvent* e) override;

private:
    Column m_column;
    int m_at;
    FlowView* m_view;
    QString m_name, m_path, m_fact, m_problem;
    QPoint m_pressed;
    bool m_drags = false, m_aimed = false;
};

class FlowView : public QWidget {
    Q_OBJECT
public:
    FlowView(Settings& s, QWidget* page);

    // A folder let go over the card (global): which column would take it (its place on the screen), and doing it.
    QRect takes(const QPoint& global) const;
    void take(const QPoint& global, const QString& folder);

    QList<FlowBox*> boxes(FlowBox::Column column) const;
    QWidget* placeFor(FlowBox::Column column) const;           // where it is put right: a box that says what is wrong, else the first one, else Add
    struct Line { FlowBox *from = nullptr, *to = nullptr; };
    QList<Line> lines() const { return m_lines; }
    QMenu* menuFor(FlowBox* box);                              // made anew for each use
    QMenu* targetMenu();                                       // Add Target Folder…
    void chooseLine(int i);                                    // -1: none
    int chosenLine() const { return m_chosen; }
    void unlinkChosen();
    bool canLink(const FlowBox* a, const FlowBox* b) const;
    void link(FlowBox* a, FlowBox* b);
    void unlink(FlowBox* a, FlowBox* b);
    void setTakes(int source, const QString& takes);
    void remove(FlowBox* box);
    void chooseFolder(FlowBox* box);                           // another one in its place
    void addFolder(FlowBox::Column column, const QString& path);
    std::function<QString(const QString& title, const QString& start)> ask;   // the folder dialog (tests have their own)
    void repaintLines() { m_canvas->update(); }

    // FlowBox: a line on its way from a box
    void drawFrom(FlowBox* box, const QPoint& global);
    void drawn(const QPoint& global);
    void bringIntoView(FlowBox* box);

signals:
    void said(const QString& text, const QString& button, const std::function<void()>& then);   // done, with Undo
    void refused(const QString& text);
    void serversWanted();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void rebuild();                                            // other folders
    void fill();                                               // what is said about them
    void place();                                              // where they are
    void fit();                                                // how high the card may be on this page
    void paintLines(QPainter& p) const;
    QPainterPath pathOf(const Line& l) const;
    int lineAt(const QPoint& at) const;
    FlowBox* boxAt(const QPoint& global) const;
    int columnAt(const QPoint& canvas) const;
    void change(int parts, const QString& text, const std::function<void(core::links::Links&)>& how);
    void lineMenu(int line, const QPoint& global);

    Settings& m_s;
    QWidget* m_page;
    core::links::Links m_links;
    QScrollArea* m_scroll;
    QWidget* m_canvas;
    QLabel* m_heads[3];
    QPushButton* m_add[3];
    QList<FlowBox*> m_boxes;
    QList<Line> m_lines;
    QRect m_columns[3];
    int m_chosen = -1, m_hot = -1, m_wide = 0;
    FlowBox* m_drawing = nullptr;
    QPoint m_drawnTo;
    QTimer m_look;
};
