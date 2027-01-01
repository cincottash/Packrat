#include "ScrollArea.h"

#include <QHash>

namespace {
QHash<const QWidget*, LineUp*>& all()
{
    static QHash<const QWidget*, LineUp*> l;
    return l;
}

QBoxLayout* holding(QLayout* l, QWidget* w)       // the layout that has this widget itself: this one, or one inside it
{
    if (!l) return nullptr;
    if (l->indexOf(w) >= 0) return qobject_cast<QBoxLayout*>(l);
    for (int i = 0; i < l->count(); ++i)
        if (QBoxLayout* in = holding(l->itemAt(i)->layout(), w)) return in;
    return nullptr;
}
}  // namespace

void LineUp::with(QWidget* page, const QList<QWidget*>& above)
{
    if (!all().contains(page)) new LineUp(page, above);
}

LineUp::LineUp(QWidget* page, const QList<QWidget*>& above) : QObject(page), m_page(page)
{
    all().insert(page, this);
    for (QWidget* w : above) {
        QBoxLayout* in = holding(w->parentWidget() ? w->parentWidget()->layout() : nullptr, w);
        if (!in) continue;
        const int at = in->indexOf(w);
        in->removeWidget(w);
        auto* row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(w);
        in->insertLayout(at, row);
        m_rows << row;
    }
}

LineUp::~LineUp() { all().remove(m_page); }

void LineUp::look(const QWidget* from)
{
    if (all().isEmpty()) return;
    for (const QWidget* w = from; w; w = w->parentWidget())
        if (LineUp* l = all().value(w)) return l->place();
}

void LineUp::place()
{
    if (!m_page->isVisible() || m_rows.isEmpty() || !m_rows.first()) return;       // (as it was, until it is seen again)
    const QWidget* in = m_rows.first()->parentWidget();
    int beside = 0;
    for (QScrollArea* a : m_page->findChildren<QScrollArea*>()) {
        const auto* own = dynamic_cast<ScrollArea*>(a);
        if (!own || !own->hasBar()) continue;
        // (Measured in what stands below the row, not at the row: its place isn't known while the page is being laid out.)
        const QWidget* below = own;
        while (below && below->parentWidget() != in) below = below->parentWidget();
        if (below && own->mapTo(below, QPoint(own->width(), 0)).x() >= below->width() - 1) beside = qMax(beside, own->width() - own->viewport()->geometry().right() - 1);
    }
    if (beside == m_beside) return;
    m_beside = beside;
    for (const QPointer<QHBoxLayout>& row : std::as_const(m_rows))
        if (row) row->setContentsMargins(0, 0, beside, 0);
}
