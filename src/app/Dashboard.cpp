#include "Dashboard.h"

#include "DashParts.h"

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

Dashboard::Dashboard(Settings& s, const QString& key, QWidget* parent) : QWidget(parent)
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(12);
    m_area = new QScrollArea;
    m_area->setFrameShape(QFrame::NoFrame);
    m_area->setWidgetResizable(true);
    m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_area->setFocusPolicy(Qt::NoFocus);
    m_grid = new DashGrid(s, key);
    m_area->setWidget(m_grid);
    h->addWidget(m_area, 1);

    m_list = new QFrame;
    m_list->setObjectName(QStringLiteral("card"));
    m_list->setFixedWidth(256);
    auto* v = new QVBoxLayout(m_list);
    v->setContentsMargins(14, 10, 10, 12);
    v->setSpacing(6);
    auto* title = new QLabel(QStringLiteral("CARDS"));
    title->setObjectName(QStringLiteral("cardTitle"));
    v->addWidget(title);
    auto* rows = new QWidget;
    m_rows = new QVBoxLayout(rows);
    m_rows->setContentsMargins(0, 0, 6, 0);
    m_rows->setSpacing(1);
    v->addWidget(dash::scrolled(rows), 1);
    m_reset = new QPushButton(QStringLiteral("Reset Layout"));
    m_reset->setToolTip(QStringLiteral("The cards that are there at the start, in their places and sizes, open and unlocked."));
    v->addWidget(m_reset);
    m_list->hide();
    h->addWidget(m_list);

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
    for (const DashGrid::Kind& k : m_grid->kinds()) {
        QCheckBox* box = m_ticks.value(k.id);
        if (!box) continue;
        const QSignalBlocker quiet(box);
        const bool shown = m_grid->isShown(k.id);
        box->setChecked(shown);
        m_parts.value(k.id)->setVisible(shown && !k.parts.isEmpty());
    }
    m_reset->setEnabled(!m_grid->isUsual());
}

void Dashboard::setCustomizing(bool on)
{
    if (on == m_customizing) return;
    m_customizing = on;
    m_grid->setCustomizing(on);
    m_list->setVisible(on);
    showTicks();
    emit customizingChanged(on);
}

void Dashboard::resetView()
{
    setCustomizing(false);
    m_grid->reset();
}
