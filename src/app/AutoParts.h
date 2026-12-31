// The parts of Automatic Downloads: a list of two-line rows (the feeds, the rules), the list of tried entries, the halves of the
// rule's form, and the windows Add Feed, Turn On Rule and New Videos ask with.
#pragma once

#include "WebFetch.h"
#include "core/AutoRules.h"

#include <QAbstractTableModel>
#include <QDialog>
#include <QListWidget>
#include <QTimer>
#include <QWidget>

class AutoDownloads;
class QBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class SteadyLines;

// Rows without a frame: an icon or a check box, a name with a smaller line below it, and three dots that open the row's menu.
class LineList : public QListWidget {
    Q_OBJECT
public:
    struct Line {
        QString id, text, under;
        QString icon;                          // FileIcons.h; with a check box: empty
        QString tone;                          // "warn": the icon and the lower line in its color
        QString tip;
        bool checks = false, checked = false, dots = false;
        bool operator==(const Line&) const = default;
    };
    explicit LineList(int rowHeight, QWidget* parent = nullptr);
    void setLines(const QList<Line>& l);                     // the chosen one stays chosen
    const QList<Line>& lines() const { return m_lines; }
    const Line* line(int row) const { return row >= 0 && row < m_lines.size() ? &m_lines.at(row) : nullptr; }
    QString chosen() const;
    void choose(const QString& id);                          // without a signal
    void setRoom(int least, int most) { m_least = least; m_most = most; updateGeometry(); }   // rows
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    int rowHeight() const;

    QRect boxRect(const QRect& row) const;                   // what a click has to hit
    QRect dotsRect(const QRect& row) const;

signals:
    void picked(const QString& id);
    void ticked(const QString& id, bool on);                 // the box was clicked: nothing is changed yet
    void menuWanted(const QString& id, const QPoint& at);
    void opened(const QString& id);                          // Enter, or a double-click beside the box

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    class Painter;
    friend class Painter;
    enum Part { Nothing, Box, Dots };
    Part partAt(const QPoint& p, int* row) const;
    QList<Line> m_lines;
    int m_rowHeight, m_least = 1, m_most = 6;
    int m_overRow = -1, m_pressedRow = -1;
    Part m_over = Nothing, m_pressed = Nothing;
};

// The entries of the feeds, tried on a rule.
class TriedModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Sign, Entry, FeedName, Size, Age, Result, ColumnCount };
    struct Row {
        QString id, title, feed, result, tip;
        qint64 bytes = -1;
        QDateTime when;
        bool good = false, waits = false;                    // it comes; it fits, and something is in the way
        bool came = false, bad = false;                      // it was downloaded; it couldn't be
        bool operator==(const Row&) const = default;
    };
    using QAbstractTableModel::QAbstractTableModel;
    void setRows(const QList<Row>& rows, const QDateTime& now);
    const Row* at(int row) const { return row >= 0 && row < m_rows.size() ? &m_rows.at(row) : nullptr; }
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& i, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

private:
    QList<Row> m_rows;
    QDateTime m_now;
};

// Two halves side by side; in a narrow card one below the other.
class TwoHalves : public QWidget {
    Q_OBJECT
public:
    TwoHalves(QWidget* first, QWidget* second, int gap, int lineGap, QWidget* parent = nullptr);
    QSize minimumSizeHint() const override;
    bool isNarrow() const;
    void setSecondWants(int width);                          // a longer text there: the first gives it some of its room

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void share();
    QWidget *m_first, *m_second;
    QBoxLayout* m_lay;
    int m_gap, m_lineGap, m_wants = 0;
};

// Add Feed… and Edit Address…: the address is tried, and what is there is shown before anything is kept.
class FeedDialog : public QDialog {
    Q_OBJECT
public:
    FeedDialog(AutoDownloads* a, const core::autodl::Feed* change, QWidget* parent);   // change: only its address
    QString address() const { return m_checked; }
    QString name() const;
    const core::feed::Doc& doc() const { return m_doc; }
    const WebFetch::Got& got() const { return m_got; }

private:
    void look();
    void tell(bool ok, const QString& text);
    AutoDownloads* m_a;
    bool m_change;
    QString m_changed;                                       // the id of the feed whose address is changed
    QLineEdit *m_address, *m_name = nullptr;
    QLabel *m_line, *m_what;
    LineList* m_list;
    QPushButton* m_ok;
    QString m_checked;                                       // the address that is shown below; empty: none yet
    core::feed::Doc m_doc;
    WebFetch::Got m_got;
    int m_round = 0;
};

// Turn On Rule…: what is in the feeds now and fits, and what is to happen with it.
class TurnOnDialog : public QDialog {
    Q_OBJECT
public:
    struct Entry {
        QString id, title;
        qint64 bytes = -1;
    };
    TurnOnDialog(const core::autodl::Rule& r, const QList<Entry>& now, const QStringList& more, QWidget* parent);   // more: sentences below
    QStringList also() const;                                // the ids that are to come now

private:
    QList<Entry> m_entries;
    QRadioButton *m_later = nullptr, *m_now = nullptr;
};
