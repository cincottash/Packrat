// The parts of the Server Config Backup page that are painted by themselves: what stands beside a card's title, a part of the backup
// with its tick, the icons and colors of its lists, and the lines that differ between two versions of a file.
#pragma once

#include "ListTable.h"
#include "core/SetupBackup.h"

#include <QAbstractScrollArea>
#include <QCheckBox>
#include <QFont>
#include <QSize>
#include <QString>
#include <QStyledItemDelegate>
#include <QWidget>

namespace backupparts {

// Beside a card's title: "41 files, 38 MB".
class HeadText : public QWidget {
public:
    HeadText();
    void setText(const QString& text);
    QString text() const { return m_text; }
    QSize sizeHint() const override { return {60, 20}; }
    QSize minimumSizeHint() const override { return {20, 20}; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString m_text;
};

// One part of a backup: its box, its name, and what of it is there in a quiet line under it. The whole row is the box.
class PartRow : public QCheckBox {
public:
    explicit PartRow(const QString& name);
    void setUnder(const QString& under, bool look = false);   // look: something in it needs a look
    QString under() const { return m_under; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {120, sizeHint().height()}; }

protected:
    bool hitButton(const QPoint& pos) const override { return rect().contains(pos); }
    void paintEvent(QPaintEvent* e) override;

private:
    QFont small() const;
    QString m_under;
    bool m_look = false;
};

// The cells of both lists: a text in a color of its own (pagetable::kToneRole), or an icon in it (pagetable::kStateRole).
class ToneCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
};

QString iconOf(core::backup::State s);                    // "rename", "plus", "minus"
QString toneOf(core::backup::State s);
QString wordOf(core::backup::State s);                    // "New Since"

// The lines of a file that differ, the older ones in red and the newer ones in green, with a few of the others around them.
class LinesView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit LinesView(QWidget* parent = nullptr);
    void show(const QString& title, const core::backup::Lines& lines);
    void say(const QString& title, const QString& text);  // there are no lines: why
    QString title() const { return m_title; }
    QString said() const { return m_say; }
    const QList<core::backup::Line>& lines() const { return m_lines; }
    QString asText() const;                               // as it is copied: "- image: …"
    QSize sizeHint() const override { return {360, 260}; }
    QSize minimumSizeHint() const override { return {160, 110}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    void measure();
    int rowHeight() const;
    int headHeight() const;
    int footHeight() const;
    QString m_title, m_say;
    QList<core::backup::Line> m_lines;
    QFont m_mono;
    int m_widest = 0, m_digits = 2;
};

}  // namespace backupparts
