// The tree map of Storage Analyzer: every file a block like a lit cushion, as large as its size and colored by its type,
// inside its folder with a thin title strip. The picture is drawn by a thread of its own (200,000 blocks take a moment): what the
// window does is to show it, stretched while a new size is being drawn, and to lay the frames of the block under the
// pointer and of the chosen one over it.
#pragma once

#include "core/SpaceTree.h"

#include <QColor>
#include <QImage>
#include <QWidget>

#include <atomic>
#include <memory>
#include <vector>

// Which color a file type has: the eight that take the most space, video blue wherever that is free; the others are gray.
class SpaceColors {
public:
    SpaceColors() = default;
    explicit SpaceColors(const core::space::Tree& t);
    QColor of(int type) const;                             // on a swatch
    static QColor shade(const QColor& c);                  // on a block, and in a bar: a little quieter
    static QColor gray() { return QColor(0x6b, 0x74, 0x80); }
    bool operator==(const SpaceColors&) const = default;

private:
    std::vector<quint32> m_of;
};

class SpaceMap : public QWidget {
    Q_OBJECT
public:
    explicit SpaceMap(QWidget* parent = nullptr);
    ~SpaceMap() override;

    void setTree(const core::space::TreePtr& t, const SpaceColors& colors, quint32 root = 0);   // null: nothing
    void setRoot(quint32 folder);                          // the folder it shows
    quint32 root() const { return m_root; }
    void setChosen(quint32 node);                          // framed; core::space::kNone: none
    quint32 chosen() const { return m_chosen; }
    void setLit(int type);                                 // the others are dimmed; -1: all as they are
    int lit() const { return m_lit; }
    void applyLook();

    // The block under the pointer (-1: none), and what is known of it.
    int hovered() const { return m_hover; }
    const core::space::Block* block(int i) const { return i >= 0 && i < int(m_map.blocks.size()) ? &m_map.blocks[size_t(i)] : nullptr; }
    const core::space::Map& map() const { return m_map; }
    bool isDrawing() const { return m_drawing; }
    QImage picture() const { return m_image; }             // tests

    static QImage draw(const core::space::Tree& t, const core::space::Map& m, const SpaceColors& colors, const QSize& size, qreal dpr, int lit,
                       const QFont& font, const QHash<QString, QColor>& look);
    static core::space::Look sizes(const QFont& font);

    QSize sizeHint() const override { return {600, 220}; }

signals:
    void hoverChanged();
    void clicked(quint32 node);                            // chosen with the mouse or the arrow keys
    void into(quint32 folder);                             // double-click, Enter
    void up();                                             // Backspace
    void menuWanted(quint32 node, const QPoint& global);
    void drawn();

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool event(QEvent* e) override;

private:
    void again();                                          // something changed: a new picture
    void start();
    void setHover(int block);
    quint32 nodeAt(const QPointF& pos) const;
    int shownBlock(quint32 node) const;                    // its block, or the nearest one around it; -1: outside
    void go(int dx, int dy);
    QHash<QString, QColor> look() const;

    core::space::TreePtr m_tree;
    SpaceColors m_colors;
    quint32 m_root = 0, m_chosen = core::space::kNone;
    int m_lit = -1, m_hover = -1;
    core::space::Map m_map;                                // of the picture
    QImage m_image;
    quint64 m_wanted = 0, m_shown = 0;                     // which picture
    bool m_drawing = false;
    std::shared_ptr<std::atomic_bool> m_stop;              // of the drawing under way: its tree isn't wanted any more
};
