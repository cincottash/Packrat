// A row of controls (a list's filters and its search field) that goes on in a second line when they don't fit beside
// each other: in a narrow window, or in a card dragged into the narrow column. Nothing in it is squeezed or cut off. In
// each line the fields that can grow share what's left of the width; the other controls keep their own.
#pragma once

#include <QLayout>
#include <QList>

class WrapRow : public QLayout {
public:
    explicit WrapRow(int spacing = 8);
    ~WrapRow() override;

    void addItem(QLayoutItem* item) override { m_items << item; }
    int count() const override { return int(m_items.size()); }
    QLayoutItem* itemAt(int i) const override { return m_items.value(i); }
    QLayoutItem* takeAt(int i) override { return i >= 0 && i < m_items.size() ? m_items.takeAt(i) : nullptr; }

    Qt::Orientations expandingDirections() const override { return Qt::Horizontal; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize minimumSize() const override;   // the widest control alone
    QSize sizeHint() const override;      // all of them in one line
    void setGeometry(const QRect& r) override;

private:
    struct Line {
        QList<QLayoutItem*> items;
        int least = 0;    // what its controls need side by side
        int height = 0;
    };
    static bool grows(const QLayoutItem* item);
    static int least(const QLayoutItem* item);   // the width it needs with nothing in it cut off
    QList<Line> lines(int width) const;
    QList<QLayoutItem*> m_items;
};
