// A scroll area whose contents are as wide as what is seen of them, also right after the scroll bar came or went.
//
// Qt's own one has two faults there. The bar comes in the middle of the contents' resize: they are laid out at the new
// width, and then once more at the old one, by the event that was still on its way, and their right end is cut off. And
// a change of the margins from within that moment is overwritten, so the room of a bar that went stays empty.
#pragma once

#include <QBoxLayout>
#include <QPointer>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>

// The cards at the top of a page end where the cards below them end, also while those have a scroll bar beside them.
class LineUp : public QObject {
public:
    // above: cards of the page's own column that don't scroll. Called once the page is built.
    static void with(QWidget* page, const QList<QWidget*>& above);
    static void look(const QWidget* from);        // a scroll area's bar came or went, or it has another place

private:
    LineUp(QWidget* page, const QList<QWidget*>& above);
    ~LineUp() override;
    void place();
    QWidget* m_page;
    QList<QPointer<QHBoxLayout>> m_rows;
    int m_beside = 0;
};

class ScrollArea : public QScrollArea {
public:
    // beside: room between the contents and the vertical bar, while there is one.
    explicit ScrollArea(int beside = 0, QWidget* parent = nullptr) : QScrollArea(parent), m_beside(beside) {}

    bool hasBar() const { return isVisible() && verticalScrollBarPolicy() != Qt::ScrollBarAlwaysOff && verticalScrollBar()->maximum() > verticalScrollBar()->minimum(); }

protected:
    bool event(QEvent* e) override
    {
        ++m_deep;
        const bool r = QScrollArea::event(e);
        --m_deep;
        settle();
        if (e->type() == QEvent::Resize || e->type() == QEvent::Move) LineUp::look(this);
        return r;
    }
    bool viewportEvent(QEvent* e) override
    {
        ++m_deep;
        const bool r = QScrollArea::viewportEvent(e);
        --m_deep;
        settle();
        return r;
    }
    bool eventFilter(QObject* o, QEvent* e) override
    {
        ++m_deep;
        bool r = QScrollArea::eventFilter(o, e);
        --m_deep;
        if (o == widget() && e->type() == QEvent::Resize && static_cast<QResizeEvent*>(e)->size() != widget()->size()) r = true;   // it has another size by now, and knows
        settle();
        return r;
    }

private:
    void settle()
    {
        if (m_deep) return;
        if (const bool now = hasBar(); now != m_had) {
            m_had = now;
            LineUp::look(this);
        }
        if (m_beside <= 0) return;
        const int want = verticalScrollBar()->maximum() > verticalScrollBar()->minimum() ? m_beside : 0;
        if (viewportMargins().right() == want) return;
        ++m_deep;
        setViewportMargins(0, 0, want, 0);
        --m_deep;
    }

    int m_beside, m_deep = 0;
    bool m_had = false;
};
