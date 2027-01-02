#include "StoragePage.h"

#include "RoomPage.h"
#include "Settings.h"
#include "SpacePage.h"

#include <QAction>
#include <QHBoxLayout>
#include <QMenu>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>

StoragePage::StoragePage(Settings& s, SpacePage* space, RoomPage* room, QWidget* parent) : Page(parent), m_space(space), m_room(room), m_bar(space->takeTabs())
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* strip = new QHBoxLayout;
    strip->setContentsMargins(12, 12, 12, 0);
    strip->addWidget(m_bar);
    strip->addStretch(1);
    v->addLayout(strip);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_space);
    m_stack->addWidget(m_room);
    v->addWidget(m_stack, 1);

    m_bar->addTab(QString());
    m_bar->setTabToolTip(Cleanup, QStringLiteral("What can go from a full drive without losing a film. A number: files in the Trash that can be deleted for good now."));
    const auto name = [this] {                                // "Storage Cleanup 4": as the number in the sidebar
        const QString n = m_room->badge();
        m_bar->setTabText(Cleanup, n.isEmpty() ? m_room->title() : m_room->title() + QLatin1Char(' ') + n);
    };
    name();
    connect(m_room, &Page::badgeChanged, this, name);
    connect(m_bar, &QTabBar::currentChanged, this, [this](int i) {
        m_stack->setCurrentIndex(i == Cleanup);
        emit partOpened();
        emit statusChanged();
    });
    showTab(s.spaceTab);

    for (Page* p : parts()) {
        connect(p, &Page::statusChanged, this, [this, p] {
            if (p == partSeen()) emit statusChanged();
        });
        connect(p, &Page::badgeChanged, this, &Page::badgeChanged);
        connect(p, &Page::settingsWanted, this, &Page::settingsWanted);
    }
    // A command of one of them opens its tab. (Those of the submenu are told by the menu around it, too.)
    QMenu *all = m_space->toolsMenu(), *more = m_room->toolsMenu();
    all->addSeparator();
    all->addMenu(more);
    connect(all, &QMenu::triggered, this, [this, all](QAction* a) {
        if (tab() == Cleanup && all->actions().contains(a)) showTab(TreeView);
    });
    connect(more, &QMenu::triggered, this, [this] { showTab(Cleanup); });
}

int StoragePage::tab() const { return m_bar->currentIndex(); }
void StoragePage::showTab(int tab) { m_bar->setCurrentIndex(qBound(int(TreeView), tab, int(Cleanup))); }

QString StoragePage::key() const { return m_space->key(); }
QString StoragePage::title() const { return m_space->title(); }
QMenu* StoragePage::toolsMenu() { return m_space->toolsMenu(); }
QList<Page*> StoragePage::parts() const { return {m_space, m_room}; }

Page* StoragePage::partSeen() const
{
    if (tab() == Cleanup) return m_room;
    return m_space;
}

bool StoragePage::showPart(const QString& key)
{
    if (key == m_room->key()) showTab(Cleanup);
    else if (key != m_space->key()) return false;
    else if (tab() == Cleanup) showTab(TreeView);
    return true;
}

QString StoragePage::badge() const { return m_room->badge(); }

void StoragePage::applyLook()
{
    for (Page* p : parts()) p->applyLook();
}

void StoragePage::setCardsLocked(bool locked)
{
    for (Page* p : parts()) p->setCardsLocked(locked);
}

void StoragePage::resetView()
{
    for (Page* p : parts()) p->resetView();
    showTab(TreeView);
}

void StoragePage::saveState()
{
    for (Page* p : parts()) p->saveState();
}

void StoragePage::unitsChanged()
{
    for (Page* p : parts()) p->unitsChanged();
}

QList<Page::Doing> StoragePage::doing() const { return m_space->doing() + m_room->doing(); }
QStringList StoragePage::serversAtWork() const { return m_space->serversAtWork() + m_room->serversAtWork(); }

std::optional<Page::Unfinished> StoragePage::unfinished()
{
    auto a = m_space->unfinished(), b = m_room->unfinished();
    if (!a || !b) return a ? a : b;
    a->what += QLatin1Char(' ') + b->question + QLatin1Char(' ') + b->what;
    return a;
}

void StoragePage::stopForQuit()
{
    for (Page* p : parts()) p->stopForQuit();
}
