#include "Page.h"

#include "Bubble.h"
#include "Cards.h"
#include "DashGrid.h"
#include "Dashboard.h"
#include "SidePanels.h"

#include <QAbstractItemView>
#include <QLayout>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>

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

void Page::tell(const QString& text, const QString& tone, const QString& action, std::function<void()> run)
{
    Bubble::say(this, {text, tone, action, std::move(run)});
}

void Page::fail(const QString& text)
{
    m_tone = QStringLiteral("err");
    log(text);
    m_tone.clear();
    Bubble::say(this, {text, QStringLiteral("err")});
}

void Page::untell() { Bubble::clear(this); }

QString Page::whyNoReset() const
{
    bool any = false, usual = ownLayoutIsUsual();
    for (const Cards* c : findChildren<Cards*>())
        if (c->isSeen()) {
            any = true;
            usual = usual && c->isUsual();
        }
    for (const DashGrid* g : findChildren<DashGrid*>())
        if (g->isVisible()) {
            any = true;
            usual = usual && g->isUsual();
        }
    for (const SidePanels* p : findChildren<SidePanels*>())
        if (p->isSeen()) {
            any = true;
            usual = usual && p->kept() == p->usual();
        }
    if (!any) return QStringLiteral("There are no cards here now.");
    return usual ? QStringLiteral("The layout is as it was at first.") : QString();
}

std::function<void()> Page::resetLayout()
{
    QList<std::function<void()>> back;
    for (Cards* c : findChildren<Cards*>())
        if (c->isSeen() && !c->isUsual()) {
            back << [c = QPointer<Cards>(c), was = c->kept()] { if (c) c->take(was); };
            c->resetView();
        }
    for (DashGrid* g : findChildren<DashGrid*>())
        if (g->isVisible() && !g->isUsual()) {
            g->reset();
            back << [g = QPointer<DashGrid>(g), n = g->steps()] {              // with what was moved since, too
                while (g && g->steps() >= n && g->canUndo()) g->undo();
            };
        }
    for (SidePanels* p : findChildren<SidePanels*>())
        if (p->isSeen() && !(p->kept() == p->usual())) {
            back << [p = QPointer<SidePanels>(p), was = p->kept()] { if (p) p->take(was); };
            p->reset();
        }
    if (const auto own = resetOwnLayout()) back << own;
    return [back] { for (const auto& f : back) f(); };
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
