#include "Dashboard.h"

#include "LayoutWatch.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "ScrollArea.h"

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

// The soft shadow of the list where it lies over the cards. Painted here and not by a graphics effect: that one draws
// the whole list anew, through a picture, with every change in it.
class Shade : public QWidget
{
public:
    static constexpr int kWide = 16;
    explicit Shade(QWidget* parent) : QWidget(parent) { setAttribute(Qt::WA_TransparentForMouseEvents); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const bool dark = palette().color(QPalette::WindowText).lightness() > 128;
        p.setBrush(QColor(0, 0, 0, dark ? 16 : 3));       // (on a dark page a thin one can't be seen)
        const QRectF list = QRectF(rect()).adjusted(kWide, kWide, -kWide, -kWide);
        for (int i = 1; i < kWide - 2; ++i) p.drawRoundedRect(list.adjusted(-i, 2 - i, i, 2 + i), 8 + i, 8 + i);
    }
};

} // namespace

Dashboard::Dashboard(Settings& s, const QString& key, QWidget* parent) : QWidget(parent)
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(gaps::kCards);
    m_area = new ScrollArea;
    m_area->setFrameShape(QFrame::NoFrame);
    m_area->setWidgetResizable(true);
    m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_area->setFocusPolicy(Qt::NoFocus);
    m_grid = new DashGrid(s, key);
    m_area->setWidget(m_grid);
    h->addWidget(m_area, 1);

    m_shade = new Shade(this);
    m_shade->hide();
    m_list = new QFrame;
    m_list->setObjectName(QStringLiteral("card"));
    m_list->setFixedWidth(276);
    auto* v = new QVBoxLayout(m_list);
    v->setContentsMargins(14, 10, 8, 12);
    v->setSpacing(6);
    auto* title = new QLabel(QStringLiteral("CARDS"));
    title->setObjectName(QStringLiteral("cardTitle"));
    title->setFixedHeight(22);                            // (on one line with the cards' own titles)
    m_side = new QToolButton;
    m_side->setObjectName(QStringLiteral("link"));
    m_side->setCursor(Qt::PointingHandCursor);
    m_side->hide();
    connect(m_side, &QToolButton::clicked, this, [this] {
        m_atLeft = !m_atLeft;
        placeList();
    });
    auto* head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 6, 0);
    head->addWidget(title, 1);
    head->addWidget(m_side);
    v->addLayout(head);
    m_held = new QLabel(QStringLiteral("Cards are locked. Untick Lock Cards at the top to change them."));
    m_held->setObjectName(QStringLiteral("muted"));
    m_held->setWordWrap(true);
    m_held->setContentsMargins(0, 0, 8, 8);
    m_held->hide();
    v->addWidget(m_held);
    auto* rows = new QWidget;
    m_rows = new QVBoxLayout(rows);
    m_rows->setContentsMargins(0, 0, 14, 0);              // the scroll bar's room is always there: nothing is cut when it comes
    m_rows->setSpacing(1);
    v->addWidget(dash::scrolled(rows), 1);
    // The same switch as in View and in a card's menu.
    m_snap = new QCheckBox(cardsnap::name());
    m_snap->setToolTip(cardsnap::tip());
    m_snap->setChecked(s.snapCards);
    m_snap->setContentsMargins(0, 4, 0, 4);
    connect(m_snap, &QCheckBox::toggled, this, [&s](bool on) { cardsnap::set(s, on); });
    connect(LayoutWatch::it(), &LayoutWatch::snapping, m_snap, &QCheckBox::setChecked);
    v->addWidget(m_snap);
    auto* below = new QHBoxLayout;
    below->setContentsMargins(0, 0, 6, 0);
    below->setSpacing(8);
    m_undo = new QPushButton(QStringLiteral("Undo"));
    m_reset = new QPushButton(QStringLiteral("Reset Layout"));
    below->addWidget(m_undo, 2);
    below->addWidget(m_reset, 3);
    v->addLayout(below);
    m_list->hide();
    h->addWidget(m_list);

    // The list isn't in the way of a card in the hand.
    connect(m_grid, &DashGrid::heldChanged, this, [this](bool held) {
        if (m_customizing && m_over) showList(!held);
    });
    connect(m_undo, &QPushButton::clicked, m_grid, &DashGrid::undo);
    connect(m_reset, &QPushButton::clicked, m_grid, &DashGrid::reset);
    connect(m_grid, &DashGrid::partsKnown, this, &Dashboard::showTicks);
    connect(m_grid, &DashGrid::changed, this, [this] {
        showTicks();
        emit changed();
    });
}

void Dashboard::start()
{
    m_grid->start();
    fillList();
    showTicks();
}

void Dashboard::fillList()
{
    QStringList groups;
    for (const DashGrid::Kind& k : m_grid->kinds())
        if (!groups.contains(k.group)) groups << k.group;
    for (const QString& g : std::as_const(groups)) {
        if (!g.isEmpty()) {
            auto* l = new QLabel(g);
            l->setObjectName(QStringLiteral("muted"));
            l->setContentsMargins(0, m_rows->count() ? 10 : 0, 0, 0);
            m_rows->addWidget(l);
        }
        for (const DashGrid::Kind& k : m_grid->kinds()) {
            if (k.group != g) continue;
            auto* row = new QWidget;
            row->setFixedHeight(26);                       // (with and without What It Shows…)
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            auto* box = new QCheckBox(k.name);
            box->setToolTip(k.tip);
            h->addWidget(box, 1);
            auto* what = new QToolButton;
            what->setObjectName(QStringLiteral("link"));
            what->setText(QStringLiteral("What It Shows…"));
            what->setCursor(Qt::PointingHandCursor);
            h->addWidget(what);
            m_rows->addWidget(row);
            m_ticks.insert(k.id, box);
            m_parts.insert(k.id, what);
            const QString id = k.id;
            connect(box, &QCheckBox::toggled, this, [this, id](bool on) {
                m_grid->setShown(id, on);
                // A card that was added below everything is brought into view.
                if (on && m_grid->card(id)) m_area->ensureWidgetVisible(m_grid->card(id), 0, 20);
            });
            connect(what, &QToolButton::clicked, this, [this, id, what] {
                QMenu* m = m_grid->partsMenu(id, this);
                m->setAttribute(Qt::WA_DeleteOnClose);
                m->popup(what->mapToGlobal(QPoint(0, what->height() + 2)));
            });
        }
    }
    m_rows->addStretch();
}

void Dashboard::showTicks()
{
    const bool locked = m_grid->isLocked();
    const QString held = QStringLiteral("Lock Cards is on: every card stays where it is.");
    for (const DashGrid::Kind& k : m_grid->kinds()) {
        QCheckBox* box = m_ticks.value(k.id);
        if (!box) continue;
        const QSignalBlocker quiet(box);
        const bool shown = m_grid->isShown(k.id);
        box->setChecked(shown);
        box->setEnabled(!locked);
        box->setToolTip(locked ? held : k.tip);
        m_parts.value(k.id)->setVisible(shown && !k.parts.isEmpty());
    }
    m_held->setVisible(locked);
    m_undo->setEnabled(!locked && m_grid->canUndo());
    m_undo->setToolTip(locked ? held : m_grid->canUndo() ? QStringLiteral("Takes back the last change of the cards, a Reset Layout too.") : QStringLiteral("Nothing was changed since the app was started."));
    m_reset->setEnabled(!locked && !m_grid->isUsual());
    m_reset->setToolTip(locked ? held : m_grid->isUsual() ? QStringLiteral("The cards are as at the start.")
                                                          : QStringLiteral("The cards that are there at the start, in their places and sizes, open and unlocked. Undo brings yours back."));
}

void Dashboard::setLocked(bool locked)
{
    m_grid->setLocked(locked);
    showTicks();
}

// In a window with little room the list lies over the cards, at their right or left: squeezed into what is left beside
// it, their titles were cut to a letter.
void Dashboard::giveRoom()
{
    const bool over = m_customizing && width() < 1180;
    if (over != m_over) {
        m_over = over;
        if (over) {
            layout()->removeWidget(m_list);
        } else {
            static_cast<QHBoxLayout*>(layout())->addWidget(m_list);
        }
        m_list->setProperty("over", over);                // an edge brighter than the cards' own: it lies on top of them
        m_list->style()->unpolish(m_list);
        m_list->style()->polish(m_list);
        m_side->setVisible(over);
        m_shade->setVisible(over && !m_list->isHidden());
    }
    placeList();
}

void Dashboard::placeList()
{
    if (!m_over) return;
    const QScrollBar* bar = m_area->verticalScrollBar();
    const int beside = bar->maximum() > 0 ? bar->sizeHint().width() + 2 : 0;
    m_list->setGeometry(m_atLeft ? 0 : width() - m_list->width() - beside, 0, m_list->width(), height());
    m_shade->setGeometry(m_list->geometry().adjusted(-Shade::kWide, -Shade::kWide, Shade::kWide, Shade::kWide));
    m_shade->raise();
    m_list->raise();
    m_side->setText(m_atLeft ? QStringLiteral("To the Right") : QStringLiteral("To the Left"));
    m_side->setToolTip(QStringLiteral("Moves this list to the other side, to reach the cards under it."));
}

void Dashboard::showList(bool shown)
{
    m_list->setVisible(shown);
    m_shade->setVisible(shown && m_over);
}

void Dashboard::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    if (m_customizing) giveRoom();
}

void Dashboard::setCustomizing(bool on)
{
    if (on == m_customizing) return;
    m_customizing = on;
    giveRoom();
    m_grid->setCustomizing(on);
    showList(on);
    placeList();
    showTicks();
    emit customizingChanged(on);
}

void Dashboard::resetView()
{
    setCustomizing(false);
    m_grid->reset();
}
