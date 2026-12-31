// The lists of What Takes Up Space: the folders as a tree (each row a folder or file, opened with its arrow), the file types,
// and the biggest files with their ticks; and how their cells are painted.
#pragma once

#include "ListTable.h"
#include "SpaceMap.h"
#include "core/SpaceTree.h"

#include <QAbstractTableModel>
#include <QSet>

#include <vector>

namespace spacelist {

constexpr int kShareRole = Qt::UserRole + 80;     // 0 to 1: how long the bar is
constexpr int kNumberRole = Qt::UserRole + 81;    // "59.6%", in the bar
constexpr int kColorRole = Qt::UserRole + 82;     // a swatch's, a bar's (none: the accent color)
constexpr int kDepthRole = Qt::UserRole + 83;     // the tree: how deep
constexpr int kOpenRole = Qt::UserRole + 84;      // ... 1 open, 0 closed; not set: nothing to open
constexpr int kNoteRole = Qt::UserRole + 85;      // muted, behind the name: "couldn't be read"

QString endingText(const QString& ending);        // ".mkv", "No Extension"
QString dateText(quint32 seconds);                // "12/29/2026", as the system writes it
QString shownName(const QString& name);           // on one line, also with a line break in it

class TreeModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Name, Share, Size, Disk, Items, Files, Folders, Modified, ColumnCount };
    using QAbstractTableModel::QAbstractTableModel;

    void setTree(const core::space::TreePtr& t);                        // another one: only the top is open
    void setSame(const core::space::TreePtr& t);                        // the same with something gone or back: what was open stays so
    QStringList openPaths() const;                                      // for another scan of the same place
    void openThese(const QStringList& paths);
    quint32 node(int row) const { return row >= 0 && row < int(m_rows.size()) ? m_rows[size_t(row)].node : core::space::kNone; }
    int depth(int row) const { return m_rows[size_t(row)].depth; }
    bool canOpen(int row) const;
    bool isOpen(int row) const { return m_open.contains(node(row)); }
    void setOpen(int row, bool open);
    int rowOf(quint32 node) const;                                      // -1: not shown now
    int reveal(quint32 node);                                           // the folders around it are opened; its row

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& i, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation o, int role = Qt::DisplayRole) const override;
    void sort(int column, Qt::SortOrder order) override;

private:
    struct Row {
        quint32 node;
        int depth;
    };
    void fill(std::vector<Row>* to, quint32 folder, int depth) const;   // what is in it, and in what is open in there
    std::vector<quint32> sorted(quint32 folder) const;
    void again();                                                       // all rows, the chosen ones stay chosen
    core::space::TreePtr m_tree;
    std::vector<Row> m_rows;
    QSet<quint32> m_open;
    int m_sort = Size;
    Qt::SortOrder m_order = Qt::DescendingOrder;
};

class TypesModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Ending, Share, Size, Files, ColumnCount };
    using QAbstractTableModel::QAbstractTableModel;
    void set(const core::space::TreePtr& t, const SpaceColors& colors);
    int type(int row) const { return row >= 0 && row < int(m_rows.size()) ? m_rows[size_t(row)] : -1; }
    int rowOf(int type) const;
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& i, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation o, int role = Qt::DisplayRole) const override;
    void sort(int column, Qt::SortOrder order) override;

private:
    void order();
    core::space::TreePtr m_tree;
    SpaceColors m_colors;
    qint64 m_all = 0;
    std::vector<quint16> m_rows;
    int m_sort = Size;
    Qt::SortOrder m_order = Qt::DescendingOrder;
};

class FilesModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Tick, Name, Size, Share, Type, Modified, Folder, ColumnCount };
    using QAbstractTableModel::QAbstractTableModel;
    void set(const core::space::TreePtr& t, const SpaceColors& colors, const core::space::Biggest& files);   // ticks stay at files that are still in it
    quint32 node(int row) const { return row >= 0 && row < int(m_rows.size()) ? m_rows[size_t(row)] : core::space::kNone; }
    int rowOf(quint32 node) const;
    std::vector<quint32> ticked() const;                                // in the order of the rows
    bool isTicked(quint32 node) const { return m_ticks.contains(node); }
    void setTicked(const QList<int>& rows, bool on);
    void tickAll(bool on);
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& i, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation o, int role = Qt::DisplayRole) const override;
    void sort(int column, Qt::SortOrder order) override;

signals:
    void ticksChanged();

private:
    void order();
    core::space::TreePtr m_tree;
    SpaceColors m_colors;
    std::vector<quint32> m_rows;
    QSet<quint32> m_ticks;
    qint64 m_all = 0, m_largest = 0;
    int m_sort = Size;
    Qt::SortOrder m_order = Qt::DescendingOrder;
};

// The arrow, the picture and the name, as deep as the row is.
class NameCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    static constexpr int kStep = 19;
    static QRect arrow(const QRect& cell, int depth) { return QRect(cell.left() + 4 + depth * kStep, cell.top(), kStep + 4, cell.height()); }
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override;

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
};

// A bar over the whole height of the cell, with the number in it at the right.
class BarCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override;

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
};

// A swatch of the type's color before the text.
class SwatchCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override;

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
};

// A tick box, where the heading has its own.
class TickCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    static QRect box(const QRect& cell, const QWidget* w);

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
};

}  // namespace spacelist
