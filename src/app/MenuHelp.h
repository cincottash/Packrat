// Greyed-out commands say why: a command that can't run now is greyed out while its menu is open, and hovering it
// shows the reason (every menu shows its items' tooltips: MainWindow turns that on). When the menu closes the
// command works again, so its shortcut does: each command checks again when it runs.
#pragma once

#include <QAction>
#include <QLayout>
#include <QMenu>
#include <QToolButton>

#include <functional>

namespace menus {

// on: enabled, with its usual tooltip (if any); off: greyed out, the tooltip saying why ("Stop the download first.").
inline void setAvailable(QAction* a, bool on, const QString& whyNot, const QString& usualTip = QString())
{
    a->setEnabled(on);
    a->setToolTip(on ? usualTip : whyNot);
    a->setProperty("greyed", !on);
    a->setProperty("usualTip", usualTip);
}

// The commands greyed out by setAvailable work again once the menu has closed.
inline void releaseOnHide(QMenu* m)
{
    QObject::connect(m, &QMenu::aboutToHide, m, [m] {
        for (QAction* a : m->actions()) {
            if (!a->property("greyed").toBool()) continue;
            a->setEnabled(true);
            a->setToolTip(a->property("usualTip").toString());
            a->setProperty("greyed", false);
        }
    });
}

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
    QObject::connect(m, &QMenu::aboutToShow, m, [m, fill = std::move(fill)] {
        m->clear();
        QMenu* from = fill();
        from->setParent(m);
        for (QAction* a : from->actions()) m->addAction(a);     // (they stay the inner menu's, which goes with this one)
    });
    return b;
}

}  // namespace menus
