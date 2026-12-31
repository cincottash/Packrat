// Greyed-out commands say why: a command that can't run now is greyed out while its menu is open, and hovering it
// shows the reason (every menu shows its items' tooltips: MainWindow turns that on). When the menu closes the
// command works again, so its shortcut does: each command checks again when it runs.
#pragma once

#include <QAction>
#include <QKeyEvent>
#include <QLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QToolButton>

#include <functional>

namespace menus {

// A menu of ticks that stays open while they are set; it closes with a click beside it, Escape, or a plain command.
class StayOpenMenu : public QMenu {
public:
    using QMenu::QMenu;

protected:
    void showEvent(QShowEvent* e) override
    {
        m_pressed = false;
        QMenu::showEvent(e);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        m_pressed = true;
        QMenu::mousePressEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        // The end of the click that opened it, where it had to open under the pointer: that ticks nothing.
        if (!std::exchange(m_pressed, false) && rect().contains(e->position().toPoint())) return;
        QAction* a = actionAt(e->position().toPoint());
        if (a && a->isCheckable() && a->isEnabled()) { a->trigger(); return; }
        QMenu::mouseReleaseEvent(e);
    }
    void keyPressEvent(QKeyEvent* e) override
    {
        QAction* a = activeAction();
        const bool toggleKey = e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter;
        if (toggleKey && a && a->isCheckable() && a->isEnabled()) { a->trigger(); return; }
        QMenu::keyPressEvent(e);
    }

private:
    bool m_pressed = false;
};

// on: enabled, with its usual tooltip (if any); off: greyed out, the tooltip saying why ("Stop the download first.").
inline void setAvailable(QAction* a, bool on, const QString& whyNot, const QString& usualTip = QString())
{
    a->setEnabled(on);
    a->setToolTip(on ? usualTip : whyNot);
    a->setProperty("greyed", !on);
    a->setProperty("usualTip", usualTip);
}

// The same for a button (or any part of a page): greyed out it says why, and its usual tip comes back with it.
inline void setAvailable(QWidget* w, bool on, const QString& whyNot)
{
    if (!w->property("usualTip").isValid()) w->setProperty("usualTip", w->toolTip());
    w->setEnabled(on);
    w->setToolTip(on || whyNot.isEmpty() ? w->property("usualTip").toString() : whyNot);
}

// The commands greyed out by setAvailable work again, those in the menu's submenus too: the menu above greyed them out,
// and the keys of Close Tab and Back stayed dead after a look into Tools (2026-12-30).
inline void release(QMenu* m)
{
    const QList<QAction*> all = m->actions();
    for (QAction* a : all) {
        if (a->menu()) release(a->menu());
        if (!a->property("greyed").toBool()) continue;
        a->setEnabled(true);
        a->setToolTip(a->property("usualTip").toString());
        a->setProperty("greyed", false);
    }
}
inline void releaseOnHide(QMenu* m)
{
    QObject::connect(m, &QMenu::aboutToHide, m, [m] { release(m); });
}

// Each command of a page's menu, and of the menus in it, gets its icon when the menu opens, in the theme's colors then
// (MenuIcons.cpp has the list).
void giveIcons(QMenu* m);
// Every menu as it opens (BaseStyle.cpp): the commands whose words are known and that have none yet.
void fillIcons(QMenu* m);
QString iconNameOf(const QAction* a);        // that icon's name (FileIcons.h); empty: it has none

// The "More" button at the end of a row of buttons: its menu is filled each time it opens.
inline QToolButton* moreButton(QLayout* row, std::function<QMenu*()> fill)
{
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("tool"));
    b->setText(QStringLiteral("More"));
    b->setPopupMode(QToolButton::InstantPopup);
    row->addWidget(b);
    auto* m = new QMenu(b);
    m->setToolTipsVisible(true);
    b->setMenu(m);
    QObject::connect(m, &QMenu::aboutToShow, m, [m, fill = std::move(fill), last = QPointer<QMenu>()]() mutable {
        m->clear();
        if (last) last->deleteLater();
        last = fill();
        // Still a window of its own: as a plain child it lay inside this menu, unseen, took its clicks, and the menu stayed open.
        last->setParent(m, last->windowFlags());
        const QList<QAction*> all = last->actions();
        for (QAction* a : all) m->addAction(a);                 // (they stay the inner menu's, which goes with this one)
    });
    // Nobody tells the button that the pointer left it while the menu was open: it kept the frame of the pointer over it.
    // (Still over it, the pointer's next move brings the frame back.)
    QObject::connect(m, &QMenu::aboutToHide, b, [b] {
        b->setAttribute(Qt::WA_UnderMouse, false);
        b->update();
    });
    return b;
}

}  // namespace menus
