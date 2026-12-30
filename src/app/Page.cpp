#include "Page.h"

#include "Cards.h"
#include "DashGrid.h"
#include "Dashboard.h"

#include <QAbstractItemView>
#include <QLayout>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>

#include <memory>

void Page::unitsChanged()
{
    // Lists and tables ask their models again, which format with the units now chosen.
    for (QAbstractItemView* v : findChildren<QAbstractItemView*>()) v->viewport()->update();
}

void Page::setCardsLocked(bool locked)
{
    for (Cards* c : findChildren<Cards*>()) c->setLocked(locked);
    for (DashGrid* g : findChildren<DashGrid*>()) g->setLocked(locked);
    for (Dashboard* d : findChildren<Dashboard*>()) d->setLocked(locked);
}

// Qt keeps the first line that is seen when the box gets smaller: the newest one went out of sight, and the lines after it too.
void Page::followEnd(QPlainTextEdit* log)
{
    QScrollBar* bar = log->verticalScrollBar();
    auto follows = std::make_shared<bool>(true);
    QObject::connect(bar, &QScrollBar::valueChanged, log, [bar, follows](int v) { *follows = v >= bar->maximum() - 1; });
    QObject::connect(bar, &QScrollBar::rangeChanged, log, [bar, follows](int, int most) {
        if (*follows) bar->setValue(most);
        *follows = bar->value() >= most - 1;
    });
}

bool Page::hasCards() const { return cardsNeed(false) >= 0 || findChild<DashGrid*>(); }

int Page::cardsNeed(bool good) const
{
    int need = -1;
    for (const Cards* c : findChildren<Cards*>()) {
        int around = 0;   // what is left and right of a tab's cards
        for (const QWidget* w = qobject_cast<QWidget*>(c->parent()); w && w != this; w = w->parentWidget())
            if (const QWidget* p = w->parentWidget(); p && p->layout()) around += p->layout()->contentsMargins().left() + p->layout()->contentsMargins().right();
        need = qMax(need, around + (good ? c->goodWidth() : c->neededWidth()));
    }
    return need;
}

Page::~Page()
{
    for (QProcess* p : findChildren<QProcess*>()) {
        p->disconnect();
        if (p->state() != QProcess::NotRunning) {
            p->kill();
            p->waitForFinished(2000);
        }
    }
    for (QNetworkReply* r : findChildren<QNetworkReply*>()) {
        r->disconnect();
        r->abort();
    }
}
