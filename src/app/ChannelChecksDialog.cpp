#include "ChannelChecksDialog.h"

#include "FileIcons.h"
#include "RepeatDialog.h"
#include "ScrollArea.h"
#include "Settings.h"
#include "SyncFoldersCard.h"
#include "Themes.h"
#include "core/Format.h"

#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using core::NewVideos;
using core::times::Plan;

namespace {

// The usual times, and the one it has if that is none of them: what the box offers before its custom schedule.
QList<std::pair<QString, QString>> plansOf(const Plan& now)
{
    QStringList keys{QString(), QStringLiteral("hand"), QStringLiteral("hours 1"), QStringLiteral("hours 3"), QStringLiteral("hours 6"), QStringLiteral("hours 12"), QStringLiteral("day 03:00"), QStringLiteral("week 64 08:00")};
    if (now.how != Plan::Custom && !keys.contains(now.text())) keys << now.text();
    QList<std::pair<QString, QString>> l;
    for (const QString& k : std::as_const(keys)) l << std::pair{core::times::label(Plan::of(k)), k};
    return l;
}

QString settingsText(const Settings& s)
{
    if (!s.autoCheck) return QStringLiteral("now manually");
    if (s.autoCheckHours == 24) return QStringLiteral("now every day");
    return s.autoCheckHours == 1 ? QStringLiteral("now every hour") : QStringLiteral("now every %1 hours").arg(s.autoCheckHours);
}

// A channel's name, shortened where it doesn't fit, with the sign of the YouTube page before it.
class ChannelName : public QWidget {
public:
    explicit ChannelName(const QString& name) : m_name(name)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        setAccessibleName(name);
    }
    QSize sizeHint() const override { return {qMin(260, 30 + fontMetrics().horizontalAdvance(m_name)), fontMetrics().height() + 4}; }
    QSize minimumSizeHint() const override { return {110, sizeHint().height()}; }

protected:
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::ToolTip) setToolTip(shown() == m_name ? QString() : m_name);
        return QWidget::event(e);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const themes::Theme* t = themes::now();
        icons::paint(&p, QStringLiteral("play"), QRectF(2, height() / 2.0 - 8, 16, 16), t ? QColor(t->c(QStringLiteral("muted"))) : palette().color(QPalette::PlaceholderText));
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(rect().adjusted(28, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, shown());
    }

private:
    QString shown() const { return fontMetrics().elidedText(m_name, Qt::ElideRight, width() - 28); }
    QString m_name;
};

QLabel* heading(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("listHead"));
    return l;
}

}  // namespace

ChannelChecksDialog::ChannelChecksDialog(const QList<core::Channel>& channels, const Settings& s, const QDateTime& now, QWidget* parent) : QDialog(parent), m_s(s), m_now(now)
{
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(QStringLiteral("Automatic Checks of Channels"));
    for (const core::Channel& c : channels) m_rows << Row{c.id, c.name, Plan::of(c.checkPlan), c.newVideos, c.lastChecked, c.checkSince, c.lastFound, false};
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(12);
    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("checksList"));
    auto* fv = new QVBoxLayout(frame);
    fv->setContentsMargins(1, 1, 1, 1);
    fv->setSpacing(0);
    auto* head = new QWidget;
    auto* line = new QFrame;
    line->setObjectName(QStringLiteral("fileLine"));
    line->setFixedHeight(1);
    auto* area = new ScrollArea;
    area->setObjectName(QStringLiteral("checksArea"));
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* list = new QWidget;
    list->setObjectName(QStringLiteral("checksRows"));
    // The heads and the rows are two grids with the same columns: the heads stay where they are while the rows are scrolled.
    const auto grid = [](QWidget* w, int above, int below) {
        auto* g = new QGridLayout(w);
        g->setContentsMargins(12, above, 14, below);
        g->setHorizontalSpacing(12);
        g->setVerticalSpacing(8);
        g->setColumnStretch(0, 1);
        return g;
    };
    auto* hg = grid(head, 8, 8);
    grid(list, 7, 9);
    const QStringList heads{QStringLiteral("Channel"), QStringLiteral("Check"), QStringLiteral("New Videos"), QStringLiteral("Last Check")};
    for (int i = 0; i < m_rows.size(); ++i) build(i, list);
    auto* g = static_cast<QGridLayout*>(list->layout());
    g->setRowStretch(int(m_rows.size()), 1);
    int plan = 0, news = 0, last = fontMetrics().horizontalAdvance(heads.at(3)) + 10;
    for (const RuleCombo* c : std::as_const(m_plans)) plan = qMax(plan, c->sizeHint().width());
    for (const RuleCombo* c : std::as_const(m_news)) news = qMax(news, c->sizeHint().width());
    for (const QLabel* l : std::as_const(m_lasts)) last = qMax(last, l->sizeHint().width());
    const int bar = area->verticalScrollBar()->sizeHint().width();
    const int widths[] = {0, qBound(190, plan, 250), qMax(130, news), last};
    for (int c = 0; c < 4; ++c) {
        hg->addWidget(heading(heads.at(c)), 0, c);
        hg->setColumnMinimumWidth(c, widths[c]);
        g->setColumnMinimumWidth(c, widths[c]);
    }
    for (RuleCombo* c : std::as_const(m_plans)) c->setFixedWidth(widths[1]);
    for (RuleCombo* c : std::as_const(m_news)) c->setFixedWidth(widths[2]);
    const int all = list->sizeHint().height();
    const int room = qBound(160, (parent ? parent->window()->height() : 700) - 300, 560);
    if (all > room) hg->setContentsMargins(12, 8, 14 + bar, 8);              // (the rows are narrower by their scroll bar)
    area->setWidget(list);
    area->setMinimumHeight(qMin(all, room));
    fv->addWidget(head);
    fv->addWidget(line);
    fv->addWidget(area, 1);
    v->addWidget(frame, 1);
    auto* about = new QLabel(QStringLiteral("Checks run while " APP_NAME " runs. One that was missed is made up for at the next start."));
    about->setObjectName(QStringLiteral("muted"));
    about->setWordWrap(true);
    v->addWidget(about);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    auto* save = new QPushButton(QStringLiteral("Save"));
    save->setObjectName(QStringLiteral("primary"));
    save->setDefault(true);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    cancel->setAutoDefault(false);
    row->addWidget(save);
    row->addWidget(cancel);
    v->addLayout(row);
    connect(save, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    const int wide = 36 + 26 + 3 * 12 + 180 + widths[1] + widths[2] + widths[3] + (all > room ? bar : 0);
    resize(qMin(wide, parent ? parent->window()->width() - 40 : wide), sizeHint().height());
}

void ChannelChecksDialog::build(int i, QWidget* list)
{
    auto* g = static_cast<QGridLayout*>(list->layout());
    auto* name = new ChannelName(m_rows.at(i).name);
    auto* plan = new RuleCombo;
    plan->setAccessibleName(QStringLiteral("Check, %1").arg(m_rows.at(i).name));
    plan->setToolTip(QStringLiteral("When this channel is looked at for new videos. As in Settings: together with all others, as Check for New Videos in Settings says."));
    auto* news = new RuleCombo;
    news->setAccessibleName(QStringLiteral("New Videos, %1").arg(m_rows.at(i).name));
    auto* last = new QLabel;
    last->setObjectName(QStringLiteral("muted"));
    last->setTextFormat(Qt::PlainText);
    last->setText(core::times::lastText(m_rows.at(i).last, m_rows.at(i).found, m_now));
    m_plans << plan;
    m_news << news;
    m_lasts << last;
    for (const auto& p : plansOf(m_rows.at(i).plan)) plan->add(p.first, p.second, p.second.isEmpty() ? settingsText(m_s) : QString());
    auto* custom = new CustomWhen(plan, QStringLiteral(APP_NAME " checks while it's open; a check that was missed runs at the next start."));
    plan->setMinimumContentsLength(22);
    custom->show(m_rows.at(i).plan.how == Plan::Custom ? CustomWhen::key() : m_rows.at(i).plan.text(), m_rows.at(i).plan.often);
    fillNews(i);
    g->addWidget(name, i, 0);
    g->addWidget(plan, i, 1);
    g->addWidget(news, i, 2);
    g->addWidget(last, i, 3);
    connect(custom, &CustomWhen::picked, this, [this, i](const QString& when, const core::Repeat& r) {
        m_rows[i].plan = when == CustomWhen::key() ? Plan::custom(r) : Plan::of(when);
        m_rows[i].changed = true;
        fillNews(i);
    });
    connect(news, &QComboBox::activated, this, [this, i] {
        m_rows[i].news = m_news.at(i)->currentData().toString() == QLatin1String("download") ? NewVideos::Download : NewVideos::Tick;
        fillNews(i);
    });
}

void ChannelChecksDialog::fillNews(int i)
{
    RuleCombo* b = m_news.at(i);
    const Row& r = m_rows.at(i);
    // Nothing was chosen: as it always was. The check of all channels in Settings downloads what is ticked, any other only ticks.
    const bool bySettings = r.news == NewVideos::AsBefore && r.plan.how == Plan::Settings && m_s.autoCheck;
    const QSignalBlocker quiet(b);
    b->clear();
    b->add(QStringLiteral("Only Tick"), QStringLiteral("tick"));
    b->add(QStringLiteral("Download"), QStringLiteral("download"));
    b->choose(r.news == NewVideos::Download || bySettings ? QStringLiteral("download") : QStringLiteral("tick"));
    b->setToolTip(bySettings ? QStringLiteral("The check in Settings downloads what is ticked. Only Tick leaves this channel out of that.")
                             : QStringLiteral("Only Tick: they are ticked in the list, and Start Download brings them.\nDownload: each check of this channel, also one manually, downloads the new videos it finds."));
}
