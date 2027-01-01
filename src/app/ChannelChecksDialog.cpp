#include "ChannelChecksDialog.h"

#include "FileIcons.h"
#include "ScrollArea.h"
#include "Settings.h"
#include "SyncFoldersCard.h"
#include "Themes.h"
#include "core/Format.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using core::NewVideos;
using core::times::Plan;

namespace {

const QString kOther = QStringLiteral("?");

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
    fillPlans(i);
    fillNews(i);
    g->addWidget(name, i, 0);
    g->addWidget(plan, i, 1);
    g->addWidget(news, i, 2);
    g->addWidget(last, i, 3);
    connect(plan, &QComboBox::activated, this, [this, i] { planChosen(i); });
    connect(news, &QComboBox::activated, this, [this, i] {
        m_rows[i].news = m_news.at(i)->currentData().toString() == QLatin1String("download") ? NewVideos::Download : NewVideos::Tick;
        fillNews(i);
    });
}

void ChannelChecksDialog::fillPlans(int i)
{
    RuleCombo* b = m_plans.at(i);
    const Plan now = m_rows.at(i).plan;
    const QSignalBlocker quiet(b);
    b->clear();
    b->add(QStringLiteral("As in Settings"), QString(), settingsText(m_s));
    b->add(QStringLiteral("Manually"), QStringLiteral("hand"));
    QStringList all{QStringLiteral("hours 6"), QStringLiteral("day 03:00"), QStringLiteral("week 64 08:00")};
    if (now.isOwn() && !all.contains(now.text())) all << now.text();
    for (const QString& p : std::as_const(all)) b->add(core::times::label(Plan::of(p)), p);
    b->add(QStringLiteral("Another Time…"), kOther);
    b->choose(now.text());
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

void ChannelChecksDialog::planChosen(int i)
{
    Plan p = Plan::of(m_plans.at(i)->currentData().toString());
    if (m_plans.at(i)->currentData().toString() == kOther) {
        CheckTimeDialog d(m_rows.at(i).name, m_rows.at(i).plan, this);
        if (d.exec() != QDialog::Accepted) return fillPlans(i);
        p = d.plan();
    }
    if (!(p == m_rows.at(i).plan)) {
        m_rows[i].plan = p;
        m_rows[i].changed = true;
    }
    fillPlans(i);
    fillNews(i);
}

// ---------------------------------------------------------------------------------------------------------------

CheckTimeDialog::CheckTimeDialog(const QString& channel, const Plan& start, QWidget* parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(QStringLiteral("Check %1").arg(channel.size() > 40 ? channel.left(39) + QChar(0x2026) : channel));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(12);
    auto* g = new QGridLayout;
    g->setHorizontalSpacing(14);
    g->setVerticalSpacing(8);
    g->setColumnStretch(1, 1);
    const auto line = [&](int row, const QString& text, QWidget* w) {
        auto* l = new QLabel(text);
        l->setBuddy(w);
        g->addWidget(l, row, 0);
        g->addWidget(w, row, 1);
        return l;
    };
    m_how = new QComboBox;
    m_how->addItem(QStringLiteral("Every Day"), int(Plan::Day));
    m_how->addItem(QStringLiteral("On Some Days"), int(Plan::Week));
    m_how->addItem(QStringLiteral("Every Few Hours"), int(Plan::Hours));
    m_at = new QComboBox;
    const QLocale english(QLocale::English, QLocale::UnitedStates);
    const auto addTime = [&](QTime t) { m_at->addItem(english.toString(t, QStringLiteral("h:mm AP")), t); };
    for (int n = 0; n < 48; ++n) {
        const QTime t(n / 2, n % 2 * 30);
        addTime(t);
        if (start.at > t && start.at < t.addSecs(1800) && (start.how == Plan::Day || start.how == Plan::Week)) addTime(start.at);
    }
    m_at->setMaxVisibleItems(12);
    m_hours = new QComboBox;
    QList<int> hours{1, 2, 3, 4, 6, 8, 12, 24, 48};
    if (start.how == Plan::Hours && !hours.contains(start.hours)) hours << start.hours;
    std::sort(hours.begin(), hours.end());
    for (const int h : std::as_const(hours)) m_hours->addItem(core::fmt::countOf(h, QStringLiteral("Hour"), QStringLiteral("Hours")), h);
    m_daysRow = new QWidget;
    auto* dl = new QHBoxLayout(m_daysRow);
    dl->setContentsMargins(0, 4, 0, 4);
    dl->setSpacing(12);
    for (int d = 1; d <= 7; ++d) {
        auto* c = new QCheckBox(english.dayName(d, QLocale::ShortFormat));
        c->setAccessibleName(english.dayName(d, QLocale::LongFormat));
        c->setChecked(start.how == Plan::Week ? start.days & (1 << (d - 1)) : d == 7);
        connect(c, &QCheckBox::toggled, this, &CheckTimeDialog::planShown);
        m_days << c;
        dl->addWidget(c);
    }
    dl->addStretch(1);
    line(0, QStringLiteral("Check"), m_how);
    m_daysLabel = line(1, QStringLiteral("Days"), m_daysRow);
    m_atLabel = line(2, QStringLiteral("At"), m_at);
    m_hoursLabel = line(3, QStringLiteral("Every"), m_hours);
    v->addLayout(g);
    m_said = new QLabel;
    m_said->setObjectName(QStringLiteral("muted"));
    m_said->setMinimumHeight(m_said->fontMetrics().height());
    v->addWidget(m_said);
    v->addStretch(1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    m_ok = new QPushButton(QStringLiteral("Choose"));
    m_ok->setObjectName(QStringLiteral("primary"));
    m_ok->setDefault(true);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    cancel->setAutoDefault(false);
    row->addWidget(m_ok);
    row->addWidget(cancel);
    v->addLayout(row);
    connect(m_ok, &QPushButton::clicked, this, [this] { if (m_ok->isEnabled()) accept(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    if (start.isOwn()) m_how->setCurrentIndex(m_how->findData(int(start.how)));
    m_at->setCurrentIndex(qMax(0, m_at->findData(start.at)));
    m_hours->setCurrentIndex(qMax(0, m_hours->findData(start.how == Plan::Hours ? start.hours : 6)));
    for (QComboBox* c : {m_how, m_at, m_hours}) connect(c, &QComboBox::currentIndexChanged, this, &CheckTimeDialog::planShown);
    const int days = m_daysRow->sizeHint().width();          // (before it is hidden: the window is as wide on every day)
    planShown();
    setMinimumWidth(qMax(430, 36 + 14 + m_daysLabel->sizeHint().width() + 24 + days));
}

Plan CheckTimeDialog::plan() const
{
    Plan p;
    p.how = Plan::How(m_how->currentData().toInt());
    p.at = m_at->currentData().toTime();
    p.hours = m_hours->currentData().toInt();
    for (int d = 0; d < 7; ++d)
        if (m_days.at(d)->isChecked()) p.days |= 1 << d;
    if (p.how == Plan::Week && p.days == 127) p.how = Plan::Day;
    return p;
}

void CheckTimeDialog::planShown()
{
    const auto how = Plan::How(m_how->currentData().toInt());
    for (QWidget* w : {static_cast<QWidget*>(m_daysLabel), m_daysRow}) w->setVisible(how == Plan::Week);
    for (QWidget* w : {static_cast<QWidget*>(m_atLabel), static_cast<QWidget*>(m_at)}) w->setVisible(how != Plan::Hours);
    for (QWidget* w : {static_cast<QWidget*>(m_hoursLabel), static_cast<QWidget*>(m_hours)}) w->setVisible(how == Plan::Hours);
    const Plan p = plan();
    const bool none = how == Plan::Week && p.days == 0;
    m_said->setText(none ? QStringLiteral("Tick one day at least.") : core::times::label(p));
    m_ok->setEnabled(!none);
    m_ok->setToolTip(none ? QStringLiteral("Tick one day at least.") : QString());
}
