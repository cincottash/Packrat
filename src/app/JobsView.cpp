#include "JobsView.h"

#include "Bubble.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "ScrollArea.h"
#include "SteadyText.h"
#include "Themes.h"
#include "core/Format.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace cj = core::jobs;
using cj::State;

namespace {

QColor color(const char* key)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QString::fromLatin1(key))) : QColor(Qt::gray);
}

QColor mixed(const QColor& a, const QColor& b, double part)
{
    const auto mix = [part](int x, int y) { return int(x * part + y * (1 - part) + 0.5); };
    return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()));
}

QFont sized(const QFont& f, double points, QFont::Weight w = QFont::Normal)
{
    QFont n = f;
    n.setPointSizeF(points);
    n.setWeight(w);
    return n;
}

// A share as a ring, from its top to the right. Not known: a quarter of it, turned.
void paintRing(QPainter* p, const QRectF& r, double share, int turn, const QColor& track, const QColor& on, double width)
{
    const QRectF in = r.adjusted(width / 2, width / 2, -width / 2, -width / 2);
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(track, width));
    p->drawEllipse(in);
    p->setPen(QPen(on, width, Qt::SolidLine, Qt::RoundCap));
    if (share < 0) p->drawArc(in, (90 - turn) * 16, -90 * 16);
    else if (share > 0) p->drawArc(in, 90 * 16, -int(qMax(0.03, share) * 360 * 16));
}

// A button's icon with some room before its words: the styles leave too little.
QIcon withRoom(const QString& name, const QColor& c, double dpr)
{
    QPixmap pm(QSizeF(20 * dpr, 14 * dpr).toSize());
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    icons::paint(&p, name, QRectF(0, 0, 14, 14), c);
    return QIcon(pm);
}

constexpr int kShadow = 18;      // around the panel
constexpr int kLeft = 15;        // the icons' left edge and the headings'
constexpr int kText = 46;        // the words'
constexpr int kBarRow = 62, kPlainRow = 48;
constexpr int kHeading = 30, kAfter = 5;

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The button

JobsButton::JobsButton(QWidget* parent) : QAbstractButton(parent)
{
    setObjectName(QStringLiteral("jobsButton"));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_turning.setInterval(50);
    connect(&m_turning, &QTimer::timeout, this, [this] {
        m_turn = (m_turn + 12) % 360;
        update();
    });
    connect(Jobs::it(), &Jobs::changed, this, &JobsButton::refresh);
    refresh();
}

QFont JobsButton::bold() const { return sized(font(), font().pointSizeF() > 0 ? font().pointSizeF() : 10, QFont::DemiBold); }

void JobsButton::refresh()
{
    const cj::Overall o = Jobs::it()->overall();
    const Look look = o.running ? Busy : o.unseen ? Failed : o.paused ? Paused : Quiet;
    const int n = look == Busy ? o.running : look == Failed ? o.unseen : look == Paused ? o.paused : 0;
    const QString words = look == Busy     ? core::fmt::countOf(n, QStringLiteral("Job"), QStringLiteral("Jobs"))
                          : look == Failed ? QStringLiteral("%1 Failed").arg(core::fmt::count(n))
                          : look == Paused ? QStringLiteral("%1 Paused").arg(core::fmt::count(n))
                                           : QStringLiteral("Jobs");
    const bool dot = look == Busy && o.unseen;
    if (words != m_words) {
        m_words = words;
        m_number = n ? core::fmt::count(n) : QString();
        updateGeometry();
    }
    const double share = o.share < 0 ? -1 : int(o.share * 100) / 100.0;      // (a new picture for each percent, no more)
    const bool other = look != m_look || dot != m_dot || share != m_share;
    m_look = look;
    m_dot = dot;
    m_share = share;
    const bool turns = look == Busy && share < 0;
    if (turns != m_turning.isActive()) turns ? m_turning.start() : m_turning.stop();
    QString tip = cj::countText(o);
    if (o.left >= 0) tip += QStringLiteral(", ") + cj::leftText(o.left);
    if (o.unseen) tip += QStringLiteral(". %1 failed").arg(core::fmt::count(o.unseen));
    tip += QLatin1Char('.');
    if (!m_keys.isEmpty()) tip += QStringLiteral(" (%1)").arg(m_keys);
    if (tip != toolTip()) setToolTip(tip);
    if (accessibleName() != m_words) setAccessibleName(m_words);
    if (other) update();
}

void JobsButton::setOpen(bool open)
{
    m_open = open;
    update();
}

void JobsButton::setKeys(const QString& keys)
{
    m_keys = keys;
    refresh();
}

QSize JobsButton::sizeHint() const
{
    ensurePolished();
    const QFontMetrics fm(bold());
    return QSize(11 + 14 + 8 + fm.horizontalAdvance(m_words) + 13, fm.height() + 8);
}

QSize JobsButton::minimumSizeHint() const
{
    ensurePolished();
    const QFontMetrics fm(bold());
    return QSize(9 + 14 + (m_number.isEmpty() ? 0 : 6 + fm.horizontalAdvance(m_number)) + 9, fm.height() + 8);
}

// A frame only for the one who came with the Tab key.
void JobsButton::focusInEvent(QFocusEvent* e)
{
    m_ring = e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason;
    QAbstractButton::focusInEvent(e);
}

void JobsButton::changeEvent(QEvent* e)
{
    QAbstractButton::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) updateGeometry();
}

void JobsButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor card = color("card"), text = color("text"), muted = color("muted"), accent = color("accent"), err = color("err");
    const bool over = underMouse() || m_open || isDown();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const double round = r.height() / 2;
    QColor letters = text;
    switch (m_look) {
    case Busy:
        p.setPen(QPen(mixed(accent, card, over ? 0.85 : 0.5), 1));
        p.setBrush(mixed(accent, card, over ? 0.24 : 0.16));
        p.drawRoundedRect(r, round, round);
        break;
    case Failed:
        p.setPen(QPen(over ? err : mixed(err, card, 0.35), 1));
        p.setBrush(color("err_bg"));
        p.drawRoundedRect(r, round, round);
        letters = err;
        break;
    case Paused:
    case Quiet:
        p.setPen(m_look == Paused ? QPen(color("border"), 1) : QPen(Qt::NoPen));
        p.setBrush(over ? color("track") : QColor(Qt::transparent));
        p.drawRoundedRect(r, round, round);
        letters = m_look == Paused || over ? text : muted;
        break;
    }
    if (hasFocus() && m_ring) {
        p.setPen(QPen(accent, 1.4));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, round, round);
    }
    const QFont f = m_look == Quiet ? font() : bold();
    const QFontMetrics fm(bold());
    const QString words = isCompact() ? m_number : m_words;
    const int wide = 14 + (words.isEmpty() ? 0 : (isCompact() ? 6 : 8) + fm.horizontalAdvance(words));
    const double x = isCompact() ? (width() - wide) / 2.0 : 11;
    const QRectF sign(x, (height() - 14) / 2.0, 14, 14);
    if (m_look == Failed) icons::paint(&p, QStringLiteral("alert"), sign.adjusted(-1, -1.5, 1, 0.5), err);
    else if (m_look == Paused) icons::paint(&p, QStringLiteral("pause"), sign, text);
    else if (m_look == Quiet) paintRing(&p, sign, 0, 0, over ? muted : mixed(muted, card, 0.6), muted, 2);
    else paintRing(&p, sign, m_share, m_turn, mixed(accent, card, 0.35), accent, 2.6);
    if (m_dot) {                                      // something else failed meanwhile
        p.setPen(QPen(mixed(accent, card, 0.16), 1.5));
        p.setBrush(err);
        p.drawEllipse(QRectF(sign.right() - 5, sign.top() - 2, 7, 7));
    }
    p.setPen(letters);
    p.setFont(f);
    p.drawText(QRectF(sign.right() + (isCompact() ? 6 : 8), 0, width(), height()), Qt::AlignLeft | Qt::AlignVCenter, words);
}

// ---------------------------------------------------------------------------------------------------------------
// The menu beside the clock

TrayHead::TrayHead(QWidget* parent) : QWidget(parent) { refresh(); }

void TrayHead::refresh()
{
    const cj::Overall o = Jobs::it()->overall();
    m_first = o.running ? QStringLiteral("%1 running").arg(core::fmt::countOf(o.running, QStringLiteral("job"), QStringLiteral("jobs")))
              : o.paused ? QStringLiteral("%1 paused").arg(core::fmt::countOf(o.paused, QStringLiteral("job"), QStringLiteral("jobs")))
                         : QStringLiteral("Nothing is running");
    QStringList l;
    if (o.left >= 0) l << cj::leftText(o.left);
    if (o.running && o.paused) l << QStringLiteral("%1 paused").arg(core::fmt::count(o.paused));
    if (o.failed) l << QStringLiteral("%1 failed").arg(core::fmt::count(o.failed));
    if (l.isEmpty() && o.waiting) l << QStringLiteral("%1 waiting").arg(core::fmt::count(o.waiting));
    m_second = l.join(QStringLiteral(", "));
    m_share = o.running || o.paused ? o.share : 0;
    updateGeometry();
    update();
}

QString TrayHead::words() const { return m_second.isEmpty() ? m_first : m_first + QStringLiteral(", ") + m_second; }

QSize TrayHead::sizeHint() const
{
    const QFontMetrics a(sized(font(), 10)), b(sized(font(), 9));
    return QSize(qMax(230, 36 + qMax(a.horizontalAdvance(m_first), b.horizontalAdvance(m_second)) + 16), m_second.isEmpty() ? 34 : 46);
}

void TrayHead::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor card = color("card"), accent = color("accent");
    const QRectF sign(10, height() / 2.0 - 8, 16, 16);
    if (m_first.startsWith(QLatin1String("Nothing"))) paintRing(&p, sign, 0, 0, mixed(color("muted"), card, 0.6), accent, 2.4);
    else paintRing(&p, sign, m_share, 0, mixed(accent, card, 0.35), accent, 2.8);
    const QFont a = sized(font(), 10), b = sized(font(), 9);
    const QFontMetrics am(a), bm(b);
    const double top = (height() - am.height() - (m_second.isEmpty() ? 0 : bm.height() + 1)) / 2.0;
    p.setFont(a);
    p.setPen(color("text"));
    p.drawText(QRectF(36, top, width() - 40, am.height()), Qt::AlignLeft | Qt::AlignVCenter, m_first);
    p.setFont(b);
    p.setPen(color("muted"));
    p.drawText(QRectF(36, top + am.height() + 1, width() - 40, bm.height()), Qt::AlignLeft | Qt::AlignVCenter, m_second);
}

// ---------------------------------------------------------------------------------------------------------------
// A row

JobRow::JobRow(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("jobRow"));
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::NoFocus);                      // (the arrow keys go to it: JobsView)
    setCursor(Qt::PointingHandCursor);
    const auto icon = [this](const char* name) {
        auto* b = new ToolIcon(QString::fromLatin1(name), {}, this);
        b->setSize(14);
        b->setCursor(Qt::ArrowCursor);
        return b;
    };
    m_pause = icon("pause");
    m_close = icon("close");
    m_show = icon("folder");
    m_do = new QPushButton(this);
    m_do->setObjectName(QStringLiteral("jobDo"));
    m_do->setProperty("tight", true);
    m_do->setCursor(Qt::ArrowCursor);
    m_do->setFocusPolicy(Qt::TabFocus);
    connect(m_pause, &QToolButton::clicked, this, &JobRow::main);
    connect(m_do, &QPushButton::clicked, this, &JobRow::main);
    connect(m_close, &QToolButton::clicked, this, &JobRow::away);
    connect(m_show, &QToolButton::clicked, this, &JobRow::open);
}

int JobRow::wantedHeight() const { return m_job.state == State::Running || m_job.state == State::Paused ? kBarRow : kPlainRow; }

static QString pageIcon(const QString& page) { return icons::paths(page).isEmpty() ? QStringLiteral("forward") : page; }

void JobRow::setJob(const cj::Job& j, const QDateTime& now)
{
    Jobs* all = Jobs::it();
    const QString detail = cj::detailText(j, now);
    const QString fix = fixes::words(all->placeOf(j.number).at);
    const bool first = m_job.number != j.number, words = first || detail != m_detail || j.title != m_job.title || fix != m_fix;
    const bool other = words || j.state != m_job.state || int(j.share * 1000) != int(m_job.share * 1000) || j.icon != m_job.icon;
    m_job = j;
    m_detail = detail;
    m_fix = fix;
    const auto set = [](QAbstractButton* b, bool shown, const QString& tip, const QString& name) {
        b->setVisible(shown);
        if (b->toolTip() != tip) b->setToolTip(tip);
        if (b->accessibleName() != name) b->setAccessibleName(name);
    };
    const bool paused = j.state == State::Paused, active = paused || j.state == State::Running;
    m_pause->setIconName(paused ? QStringLiteral("play") : QStringLiteral("pause"));
    set(m_pause, active && all->can(j.number, paused ? Jobs::Resume : Jobs::Pause), paused ? QStringLiteral("Resume") : QStringLiteral("Pause"),
        (paused ? QStringLiteral("Resume %1") : QStringLiteral("Pause %1")).arg(j.title));
    const QString stop = all->stopTip(j.number);
    m_close->setIconName(active ? QStringLiteral("stop") : QStringLiteral("close"));
    set(m_close, j.state == State::Failed || (!j.ended() && all->can(j.number, Jobs::Stop)),
        j.state == State::Failed ? QStringLiteral("Take It Out of the List") : !stop.isEmpty() ? stop : active ? QStringLiteral("Stop") : QStringLiteral("Take It Out of the Line"),
        (active ? QStringLiteral("Stop %1") : QStringLiteral("Remove %1")).arg(j.title));
    const bool starts = all->can(j.number, Jobs::Start), again = all->can(j.number, Jobs::Again);
    set(m_do, starts || again, QString(), QString());
    if (starts || again) m_do->setText(starts ? QStringLiteral("Start Now") : QStringLiteral("Try Again"));
    if (j.state == State::Done) m_show->setIconName(!j.place.isEmpty() ? QStringLiteral("folder") : QStringLiteral("into"));
    set(m_show, j.state == State::Done && all->can(j.number, Jobs::Show), !j.place.isEmpty() ? QStringLiteral("Show in Folder") : QStringLiteral("Open Its Page"),
        QStringLiteral("Show %1").arg(j.title));
    if (words) setAccessibleName(m_job.title + QStringLiteral(", ") + m_detail + (m_fix.isEmpty() ? QString() : QStringLiteral(" ") + m_fix));
    placeButtons();
    if (other) update();
}

void JobRow::placeButtons()
{
    const int mid = height() / 2;
    int right = width() - 14;
    const auto icon = [&](ToolIcon* b) {
        if (b->isHidden()) return;
        b->setGeometry(right - 26, mid - 13, 26, 26);
        right -= 28;
    };
    icon(m_close);
    icon(m_show);
    if (m_close->isHidden() && m_show->isHidden()) right -= 28;            // the column stays free: the other buttons are in line
    icon(m_pause);
    if (!m_do->isHidden()) {
        const QSize s = m_do->sizeHint();
        m_do->setGeometry(right - s.width() - 1, mid - 14, s.width(), 28);
    }
}

int JobRow::textRight() const
{
    if (m_job.state == State::Running || m_job.state == State::Paused) return width() - 83;       // the same for all bars, with buttons or without
    if (!m_do->isHidden()) return m_do->x() - 10;
    return width() - 54;
}

void JobRow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    placeButtons();
}

void JobRow::enterEvent(QEnterEvent* e) { QWidget::enterEvent(e); update(); }
void JobRow::leaveEvent(QEvent* e) { QWidget::leaveEvent(e); update(); }

void JobRow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor card = color("card"), text = color("text"), muted = color("muted"), accent = color("accent"), err = color("err");
    const QWidget* seen = parentWidget() ? parentWidget()->parentWidget() : nullptr;      // narrower beside a scroll bar
    const QRectF back = QRectF(0, 0, seen ? qMin(width(), seen->width()) : width(), height()).adjusted(6.5, 1.5, -6.5, -1.5);
    if (underMouse()) {
        p.setPen(Qt::NoPen);
        p.setBrush(mixed(text, card, 0.06));
        p.drawRoundedRect(back, 7, 7);
    }
    if (property("current").toBool()) {               // reached with the arrow keys
        p.setPen(QPen(accent, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(back, 7, 7);
    }
    const bool bar = wantedHeight() == kBarRow, failed = m_job.state == State::Failed, done = m_job.state == State::Done;
    const double mid = height() / 2.0;
    const int right = textRight();
    const QString sign = failed ? QStringLiteral("alert") : done ? QStringLiteral("check") : icons::paths(m_job.icon).isEmpty() ? pageIcon(m_job.page) : m_job.icon;
    icons::paint(&p, sign, QRectF(kLeft, mid - 8, 16, 16), failed ? err : done ? color("ok") : mixed(text, card, 0.75));
    const QFont title = sized(font(), 10), small = sized(font(), 9);
    const QFontMetrics tm(title), sm(small);
    const int gap = bar ? 15 : 0, block = tm.height() + gap + sm.height();
    const double top = mid - block / 2.0;
    // At the right of the title: how far it is, or when it ended.
    const QString beside = bar && m_job.share >= 0 ? core::fmt::percent(int(m_job.share * 100)) : done ? QLocale::system().toString(m_job.at.toLocalTime().time(), QLocale::ShortFormat) : QString();
    const int bw = beside.isEmpty() ? 0 : tm.horizontalAdvance(beside);
    p.setFont(title);
    p.setPen(muted);
    if (bw) p.drawText(QRectF(right - bw, top, bw + 1, tm.height()), Qt::AlignRight | Qt::AlignVCenter, beside);
    p.setPen(text);
    const int tw = right - kText - (bw ? bw + 10 : 0);
    p.drawText(QRectF(kText, top, tw, tm.height()), Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(m_job.title, Qt::ElideRight, tw));
    if (bar) {
        const QRectF track(kText, top + tm.height() + (gap - 5) / 2.0, right - kText, 5);
        p.setPen(Qt::NoPen);
        p.setBrush(color("track"));
        p.drawRoundedRect(track, 2.5, 2.5);
        if (m_job.share > 0) {
            p.setBrush(m_job.state == State::Paused ? muted : accent);
            QPainterPath in;
            in.addRoundedRect(track, 2.5, 2.5);
            p.setClipPath(in);
            p.drawRoundedRect(QRectF(track.x(), track.y(), qMax(5.0, track.width() * m_job.share), 5), 2.5, 2.5);
            p.setClipping(false);
        }
    }
    p.setFont(small);
    p.setPen(failed ? err : muted);
    // Where it is put right stands whole behind what went wrong, which gives way.
    const int fw = m_fix.isEmpty() ? 0 : sm.horizontalAdvance(m_fix) + 1;
    const int dw = right - kText - (fw ? fw + 10 : 0);
    const QString said = sm.elidedText(m_detail, Qt::ElideRight, dw);
    const QRectF line(kText, top + tm.height() + gap, dw, sm.height());
    p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, said);
    if (fw) {
        QFont link = small;
        link.setUnderline(underMouse());
        p.setFont(link);
        p.setPen(accent);
        p.drawText(QRectF(kText + sm.horizontalAdvance(said) + 10, line.y(), fw, line.height()), Qt::AlignLeft | Qt::AlignVCenter, m_fix);
    }
}

bool JobRow::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip) {
        // What didn't fit, whole.
        const QFontMetrics tm(sized(font(), 10)), sm(sized(font(), 9));
        const int w = textRight() - kText - (m_fix.isEmpty() ? 0 : sm.horizontalAdvance(m_fix) + 11);
        QStringList l;
        if (tm.horizontalAdvance(m_job.title) > w - 50) l << m_job.title;
        if (sm.horizontalAdvance(m_detail) > w) l << m_detail;
        if (l.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(), l.join(QLatin1Char('\n')), this);
        return true;
    }
    return QWidget::event(e);
}

void JobRow::mousePressEvent(QMouseEvent* e)
{
    m_pressed = e->button() == Qt::LeftButton;
    e->accept();
}

void JobRow::mouseReleaseEvent(QMouseEvent* e)
{
    if (std::exchange(m_pressed, false) && e->button() == Qt::LeftButton && rect().contains(e->position().toPoint())) open();
}

void JobRow::contextMenuEvent(QContextMenuEvent* e) { menu(e->globalPos()); }

void JobRow::main()
{
    Jobs* j = Jobs::it();
    const qint64 n = number();
    for (const Jobs::Action a : {Jobs::Pause, Jobs::Resume, Jobs::Start, Jobs::Again})
        if (j->can(n, a)) return j->run(n, a);
}

void JobRow::away()
{
    if (m_job.ended()) Jobs::it()->dismiss(number());
    else Jobs::it()->run(number(), Jobs::Stop);
}

void JobRow::open()
{
    if (!Jobs::it()->can(number(), Jobs::Show)) return;
    const qint64 n = number();
    emit opened();                                    // the list goes first: the page is behind it
    Jobs::it()->run(n, Jobs::Show);
}

void JobRow::openPage()
{
    const cj::Job j = m_job;
    emit opened();
    emit Jobs::it()->wanted(j.page, QString(), QString());
}

void JobRow::menu(const QPoint& at)
{
    Jobs* j = Jobs::it();
    const qint64 n = number();
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    const QPointer<JobRow> me(this);
    const auto add = [&](const char* icon, const QString& text, std::function<void()> f) { m->add(QString::fromLatin1(icon), text, std::move(f)); };
    const bool fix = !m_fix.isEmpty();
    if (fix) add("settings", m_fix, [me] { if (me) me->open(); });
    if (fix && !m_job.page.isEmpty()) add("forward", QStringLiteral("Open Its Page"), [me] { if (me) me->openPage(); });
    else if (!fix && j->can(n, Jobs::Show)) add(m_job.state == State::Done && !m_job.place.isEmpty() ? "folder" : "forward", m_job.state == State::Done && !m_job.place.isEmpty() ? QStringLiteral("Show in Folder") : QStringLiteral("Open Its Page"), [me] { if (me) me->open(); });
    if (j->can(n, Jobs::Pause)) add("pause", QStringLiteral("Pause"), [j, n] { j->run(n, Jobs::Pause); });
    if (j->can(n, Jobs::Resume)) add("play", QStringLiteral("Resume"), [j, n] { j->run(n, Jobs::Resume); });
    if (j->can(n, Jobs::Start)) add("play", QStringLiteral("Start Now"), [j, n] { j->run(n, Jobs::Start); });
    if (j->can(n, Jobs::Again)) add("refresh", QStringLiteral("Try Again"), [j, n] { j->run(n, Jobs::Again); });
    if (m_job.ended()) add("close", QStringLiteral("Take It Out of the List"), [j, n] { j->dismiss(n); });
    else if (j->can(n, Jobs::Stop)) {
        if (m_job.state == State::Waiting) add("close", QStringLiteral("Take It Out of the Line"), [j, n] { j->run(n, Jobs::Stop); });
        else add("stop", QStringLiteral("Stop"), [j, n] { j->run(n, Jobs::Stop); });
    }
    if (m->isEmpty()) return m->deleteLater();
    m->popup(at);
}

// ---------------------------------------------------------------------------------------------------------------
// The list

class JobsView::Sheet : public QWidget {
public:
    struct Head {
        int y = 0;
        QString words, count, words2, count2;
        bool line = false;                            // a line above it
    };
    explicit Sheet(JobsView* v) : m_v(v) { setObjectName(QStringLiteral("jobsSheet")); }
    QList<Head> heads;
    bool empty = false;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor muted = color("muted");
        if (empty) {
            p.setPen(color("text"));
            p.setFont(sized(font(), 11, QFont::DemiBold));
            const QFontMetrics fm = p.fontMetrics();
            const int y = height() / 2 - 14;
            icons::paint(&p, QStringLiteral("check"), QRectF(width() / 2.0 - 13, y - 42, 26, 26), muted);
            p.drawText(QRect(0, y, width(), fm.height()), Qt::AlignHCenter, QStringLiteral("Nothing Is Running"));
            p.setPen(muted);
            p.setFont(sized(font(), 9));
            p.drawText(QRect(40, y + fm.height() + 6, width() - 80, 40), Qt::AlignHCenter | Qt::TextWordWrap,
                       QStringLiteral("Downloads, transfers, syncs and checks of all pages are shown here."));
            return;
        }
        QFont f = sized(font(), 8.5, QFont::DemiBold);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        const QFontMetrics fm(f);
        for (const Head& h : std::as_const(heads)) {
            if (h.line) p.fillRect(0, h.y, width(), 1, color("border"));
            int x = kLeft;
            p.setPen(muted);
            p.setFont(f);
            const auto words = [&](const QString& t) {
                p.drawText(QRect(x, h.y + 1, width(), kHeading + 6), Qt::AlignLeft | Qt::AlignVCenter, t);
                x += fm.horizontalAdvance(t) + 8;
            };
            words(h.words);
            words(h.count);
            if (h.words2.isEmpty()) continue;
            x += 8;
            words(h.words2);
            words(h.count2);
        }
    }

private:
    JobsView* m_v;
};

JobsView::JobsView(QWidget* over, JobsButton* button) : QFrame(over), m_over(over), m_button(button)
{
    setObjectName(QStringLiteral("jobsView"));
    setFocusPolicy(Qt::ClickFocus);
    setAccessibleName(QStringLiteral("Jobs"));
    m_box = new QFrame(this);
    m_box->setObjectName(QStringLiteral("jobsBox"));
    auto* v = new QVBoxLayout(m_box);
    v->setContentsMargins(1, 1, 1, 1);
    v->setSpacing(0);

    auto* head = new QWidget;
    head->setFixedHeight(46);
    auto* h = new QHBoxLayout(head);
    h->setContentsMargins(kLeft - 1, 0, 13, 0);
    h->setSpacing(10);
    m_title = new QLabel(QStringLiteral("Jobs"));
    m_title->setObjectName(QStringLiteral("jobsTitle"));
    m_counts = new ElideLabel;
    m_counts->setObjectName(QStringLiteral("muted"));
    m_counts->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_pauseAll = new QPushButton;
    m_pauseAll->setObjectName(QStringLiteral("jobsPauseAll"));
    m_pauseAll->setProperty("tight", true);
    m_pauseAll->setFixedHeight(28);
    m_pauseAll->setFocusPolicy(Qt::TabFocus);
    m_close = new ToolIcon(QStringLiteral("close"), QStringLiteral("Close (Esc)"));
    m_close->setSize(14);
    m_close->setFixedSize(26, 26);
    h->addWidget(m_title);
    h->addWidget(m_counts, 1);
    h->addWidget(m_pauseAll);
    h->addWidget(m_close);
    v->addWidget(head);
    auto* line = new QFrame;
    line->setObjectName(QStringLiteral("fileLine"));
    line->setFixedHeight(1);
    v->addWidget(line);

    m_scroll = new ScrollArea;
    m_scroll->setWidgetResizable(false);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setFocusPolicy(Qt::NoFocus);
    m_sheet = new Sheet(this);
    m_scroll->setWidget(m_sheet);
    v->addWidget(m_scroll, 1);
    m_clear = new QToolButton(m_sheet);
    m_clear->setObjectName(QStringLiteral("link"));
    m_clear->setText(QStringLiteral("Clear"));
    m_clear->setToolTip(QStringLiteral("Takes everything that is finished out of this list. The files stay."));
    m_clear->setCursor(Qt::PointingHandCursor);

    m_foot = new QFrame;
    m_foot->setObjectName(QStringLiteral("bottomBar"));      // (its look, and what the bubble stays above)
    m_foot->setProperty("round", true);
    m_foot->setFixedHeight(40);
    auto* f = new QHBoxLayout(m_foot);
    f->setContentsMargins(10, 0, 14, 0);
    const auto link = [](const QString& text) {
        auto* b = new QToolButton;
        b->setObjectName(QStringLiteral("link"));
        b->setText(text);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    m_more = link(QString());
    m_settings = link(QStringLiteral("Settings…"));
    m_settings->setToolTip(QStringLiteral("What you are told when a job ends, and what closing the window does."));
    f->addWidget(m_more);
    f->addStretch(1);
    f->addWidget(m_settings);
    v->addWidget(m_foot);

    connect(m_close, &QToolButton::clicked, this, &JobsView::shut);
    connect(m_pauseAll, &QPushButton::clicked, this, [this] {
        const bool pause = Jobs::it()->canPauseAny();
        const QString said = pause ? Jobs::it()->pauseAll(true) : Jobs::it()->resumeAll();   // (that it is paused is seen in the list)
        refresh();
        if (pause && !said.isEmpty()) say(said);
    });
    connect(m_clear, &QToolButton::clicked, this, [this] { Jobs::it()->clearDone(); });
    connect(m_more, &QToolButton::clicked, this, [this] { setAll(!m_all); });
    connect(m_settings, &QToolButton::clicked, this, [this] {
        shut();
        emit settingsWanted();
    });
    connect(Jobs::it(), &Jobs::changed, this, [this] {
        if (isOpen()) refresh();
    });
    m_minute.setInterval(20000);
    connect(&m_minute, &QTimer::timeout, this, &JobsView::refresh);
    m_over->installEventFilter(this);
    hide();
}

void JobsView::open(bool byKey)
{
    if (isOpen()) return;
    m_before = QApplication::focusWidget();
    m_all = false;
    m_scroll->verticalScrollBar()->setValue(0);
    refresh();
    place();
    show();
    raise();
    m_minute.start();
    qApp->installEventFilter(this);                   // a click beside it closes it
    setFocus();
    if (byKey) step(1);
    m_button->setOpen(true);
    Jobs::it()->seen();
    emit shown(true);
}

void JobsView::shut()
{
    if (!isOpen()) return;
    qApp->removeEventFilter(this);
    m_minute.stop();
    const bool had = hasFocus() || isAncestorOf(QApplication::focusWidget());
    for (JobRow* r : std::as_const(m_rows)) r->setProperty("current", false);
    Bubble::clear(m_box);
    hide();
    m_button->setOpen(false);
    if (had && m_before && m_before->isVisible()) m_before->setFocus();
    Jobs::it()->seen();                               // also what failed while it was open
    emit shown(false);
}

void JobsView::setAll(bool all)
{
    m_all = all;
    refresh();
    if (m_all) m_scroll->verticalScrollBar()->setValue(m_doneAt);      // (where there is no room for all: what was asked for)
}

void JobsView::say(const QString& text)
{
    if (!text.isEmpty()) Bubble::say(m_box, {text});
}

void JobsView::refresh()
{
    Jobs* jobs = Jobs::it();
    const QDateTime now = jobs->now();
    const cj::Book& book = jobs->book();
    const cj::Overall o = jobs->overall();
    const QList<cj::Job> active = book.active(), waiting = book.waiting(), failed = book.failed(now.date()), done = book.done(now.date());
    const qsizetype others = active.size() + waiting.size() + failed.size();
    const qsizetype few = qMax<qsizetype>(kFewDone, kUsualRows - others);
    if (done.size() <= few) m_all = false;
    const qsizetype shownDone = m_all ? done.size() : qMin(few, done.size());

    const QString counts = others > 0 ? cj::countText(o) : QString();      // (always there: it takes the room before the button)
    if (m_counts->text() != counts) m_counts->setText(counts);
    const bool canPause = jobs->canPauseAny(), canResume = !canPause && jobs->canResumeAny();
    const QString words = canResume ? QStringLiteral("Resume All") : QStringLiteral("Pause All");
    if (m_pauseAll->text() != words || m_pauseAll->icon().isNull()) {
        m_pauseAll->setText(words);
        m_pauseAll->setIcon(withRoom(canResume ? QStringLiteral("play") : QStringLiteral("pause"), color("text"), devicePixelRatioF()));
        m_pauseAll->setIconSize(QSize(20, 14));
        if (!m_pauseAll->minimumWidth()) keepRoomFor(m_pauseAll, {QStringLiteral("Pause All"), QStringLiteral("Resume All")});
    }
    m_pauseAll->setEnabled(canPause || canResume);
    m_pauseAll->setToolTip(canPause    ? QStringLiteral("Pauses everything that runs and can be paused.")
                           : canResume ? QStringLiteral("Everything that is paused goes on.")
                           : o.running ? QStringLiteral("What runs now can't be paused, only stopped.")
                                       : QStringLiteral("Nothing is running."));
    const bool more = done.size() > few;
    m_more->setVisible(more);
    if (more) m_more->setText(m_all ? QStringLiteral("Show Fewer") : QStringLiteral("Show All %1 Finished").arg(core::fmt::count(done.size())));

    // The rows that are there already stay the ones of their jobs: a button isn't taken away under the pointer.
    QHash<qint64, JobRow*> had;
    for (JobRow* r : std::as_const(m_rows)) had.insert(r->number(), r);
    const qint64 current = [this] {
        for (JobRow* r : std::as_const(m_rows))
            if (r->property("current").toBool()) return r->number();
        return qint64(-1);
    }();
    const qsizetype at = [&] {
        for (qsizetype i = 0; i < m_rows.size(); ++i)
            if (m_rows.at(i)->number() == current) return i;
        return qsizetype(-1);
    }();
    QList<JobRow*> rows;
    QList<Sheet::Head> heads;
    const int width = qMin(kWidth, m_over->width() - 24) - 2;
    int y = 0;
    const auto section = [&](const QString& name, qsizetype count, const QList<cj::Job>& list, qsizetype most) {
        if (list.isEmpty()) return;
        Sheet::Head h;
        h.y = y;
        h.line = !heads.isEmpty();
        h.words = name;
        h.count = core::fmt::count(count);
        heads << h;
        y += kHeading;
        for (qsizetype i = 0; i < most; ++i) {
            JobRow* r = had.take(list.at(i).number);
            if (!r) {
                r = new JobRow(m_sheet);
                connect(r, &JobRow::opened, this, &JobsView::shut);
            }
            r->setJob(list.at(i), now);
            const QRect g(0, y, width, r->wantedHeight());
            if (r->geometry() != g) r->setGeometry(g);
            r->show();
            rows << r;
            y += g.height();
        }
        y += kAfter;
    };
    section(o.running || !o.paused ? QStringLiteral("RUNNING") : QStringLiteral("PAUSED"), o.running ? o.running : o.paused, active, active.size());
    if (o.running && o.paused) {
        heads.first().words2 = QStringLiteral("PAUSED");
        heads.first().count2 = core::fmt::count(o.paused);
    }
    section(QStringLiteral("WAITING"), waiting.size(), waiting, waiting.size());
    section(QStringLiteral("FAILED"), failed.size(), failed, failed.size());
    const int doneAt = m_doneAt = y;
    section(QStringLiteral("FINISHED TODAY"), done.size(), done, shownDone);
    m_clear->setVisible(!done.isEmpty());
    if (!done.isEmpty()) {
        const QSize s = m_clear->sizeHint();
        m_clear->setGeometry(width - 13 - s.width(), doneAt + (kHeading + 7 - s.height()) / 2, s.width(), s.height());
    }
    for (JobRow* r : std::as_const(had)) {
        r->hide();
        r->deleteLater();
    }
    m_rows = rows;
    if (at >= 0 && !std::any_of(rows.cbegin(), rows.cend(), [](JobRow* r) { return r->property("current").toBool(); }) && !rows.isEmpty()) {
        rows.at(qMin(at, rows.size() - 1))->setProperty("current", true);      // its neighbor, once it is gone
        rows.at(qMin(at, rows.size() - 1))->update();
    }
    const bool same = m_sheet->heads.size() == heads.size() && std::equal(heads.cbegin(), heads.cend(), m_sheet->heads.cbegin(), [](const Sheet::Head& a, const Sheet::Head& b) {
        return a.y == b.y && a.words == b.words && a.count == b.count && a.words2 == b.words2 && a.count2 == b.count2;
    });
    m_sheet->heads = heads;
    m_sheet->empty = heads.isEmpty();
    if (heads.isEmpty()) y = 170;
    const QSize size(width, y);
    if (m_sheet->size() != size) {
        m_sheet->resize(size);
        if (isOpen()) place();
    } else if (!same) {
        m_sheet->update();
    }
}

void JobsView::place()
{
    const QPoint under = m_button->mapTo(m_over, QPoint(0, 0));
    QWidget* header = m_button->parentWidget();
    const int top = header ? header->mapTo(m_over, QPoint(0, header->height())).y() + 5 : under.y() + m_button->height() + 8;
    const int width = m_sheet->width() + 2, chrome = 46 + 1 + 40 + 2;
    const int height = qMin(chrome + m_sheet->height(), m_over->height() - top - 12);
    const QRect box(m_over->width() - width - 12, top, width, height);
    setGeometry(box.adjusted(-kShadow, -kShadow, kShadow, kShadow));
    m_box->setGeometry(kShadow, kShadow, width, height);
}

void JobsView::reveal(JobRow* r)
{
    // The heading of its part too, if it is the first one.
    m_scroll->ensureVisible(0, r->y() - (m_rows.indexOf(r) == 0 ? kHeading : 6), 0, 0);
    m_scroll->ensureVisible(0, r->geometry().bottom() + 6, 0, 0);
}

void JobsView::choose(qsizetype to)
{
    if (m_rows.isEmpty()) return;
    to = qBound(qsizetype(0), to, m_rows.size() - 1);
    for (qsizetype i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i)->property("current").toBool() != (i == to)) {
            m_rows.at(i)->setProperty("current", i == to);
            m_rows.at(i)->update();
        }
    reveal(m_rows.at(to));
    setAccessibleDescription(m_rows.at(to)->accessibleName());
}

void JobsView::step(int by)
{
    qsizetype at = -1;
    for (qsizetype i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i)->property("current").toBool()) at = i;
    choose(at >= 0 ? at + by : by > 0 ? 0 : m_rows.size() - 1);      // (none yet: Down begins at the top, Up at the bottom)
}

void JobsView::keyPressEvent(QKeyEvent* e)
{
    JobRow* now = nullptr;
    for (JobRow* r : std::as_const(m_rows))
        if (r->property("current").toBool()) now = r;
    switch (e->key()) {
    case Qt::Key_Escape: return shut();
    case Qt::Key_Down: return step(1);
    case Qt::Key_Up: return step(-1);
    case Qt::Key_PageDown: return step(5);
    case Qt::Key_PageUp: return step(-5);
    case Qt::Key_Home: return choose(0);
    case Qt::Key_End: return choose(m_rows.size() - 1);
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (now) now->open();
        return;
    case Qt::Key_Space:
        if (now) now->main();
        return;
    case Qt::Key_Delete:
        if (now) now->away();
        return;
    case Qt::Key_Menu:
        if (now) now->menu(now->mapToGlobal(QPoint(kText, now->height())));
        return;
    default: QFrame::keyPressEvent(e);
    }
}

// The page behind it has keys of its own (Delete): not while the list has the keyboard.
bool JobsView::event(QEvent* e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        static const QList<int> mine{Qt::Key_Escape, Qt::Key_Down, Qt::Key_Up, Qt::Key_PageDown, Qt::Key_PageUp, Qt::Key_Home, Qt::Key_End,
                                     Qt::Key_Return, Qt::Key_Enter, Qt::Key_Space, Qt::Key_Delete};
        const auto* k = static_cast<QKeyEvent*>(e);
        if (mine.contains(k->key()) && !(k->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
            e->accept();
            return true;
        }
    }
    return QFrame::event(e);
}

// The Tab key stays inside, as in a menu.
bool JobsView::focusNextPrevChild(bool next)
{
    QList<QWidget*> stops{this};
    for (QWidget* w : findChildren<QWidget*>())
        if ((w->focusPolicy() & Qt::TabFocus) && w->isVisible() && w->isEnabled()) stops << w;
    QHash<QWidget*, QPoint> at;
    for (QWidget* w : std::as_const(stops)) at.insert(w, w == this ? QPoint(-1, -1) : w->mapTo(this, QPoint(0, w->height() / 2)));
    std::stable_sort(stops.begin(), stops.end(), [&at](QWidget* a, QWidget* b) {
        const QPoint p = at.value(a), q = at.value(b);
        return qAbs(p.y() - q.y()) > 8 ? p.y() < q.y() : p.x() < q.x();
    });
    QWidget* f = QApplication::focusWidget();
    const qsizetype i = stops.indexOf(f && isAncestorOf(f) ? f : this);
    QWidget* to = stops.at((i + (next ? 1 : stops.size() - 1)) % stops.size());
    to->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    if (m_sheet->isAncestorOf(to)) m_scroll->ensureWidgetVisible(to, 0, 20);
    return true;
}

bool JobsView::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_over && e->type() == QEvent::Resize && isOpen()) QTimer::singleShot(0, this, [this] {
        if (!isOpen()) return;
        refresh();
        place();
    });
    if (e->type() == QEvent::MouseButtonPress && isOpen()) {
        auto* w = qobject_cast<QWidget*>(o);
        if (w && w->window() == window() && w != m_button) {
            const QPoint at = m_box->mapFromGlobal(static_cast<QMouseEvent*>(e)->globalPosition().toPoint());
            if (!m_box->rect().contains(at)) shut();
        }
    }
    return QFrame::eventFilter(o, e);
}

void JobsView::changeEvent(QEvent* e)
{
    QFrame::changeEvent(e);
    if (e->type() != QEvent::StyleChange || !m_pauseAll) return;
    m_pauseAll->setIcon({});                          // another theme: drawn once more in its color
    if (isOpen()) refresh();
}

void JobsView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box = QRectF(m_box->geometry());
    p.setPen(Qt::NoPen);
    const bool light = color("bg").lightnessF() > 0.5;
    for (int i = kShadow; i > 0; i -= 2) {
        p.setBrush(QColor(0, 0, 0, light ? 3 : 13));
        p.drawRoundedRect(box.adjusted(-i, -i + 5, i, i > 13 ? 13 : i), 10 + i, 10 + i);
    }
    const QColor m = color("muted"), c = color("card");
    p.setPen(QPen(mixed(m, c, 0.45), 1));
    p.setBrush(c);
    p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
}

QStringList JobsView::texts() const
{
    QStringList l;
    qsizetype h = 0;
    const auto heads = [&](int before) {
        for (; h < m_sheet->heads.size() && m_sheet->heads.at(h).y < before; ++h) {
            const Sheet::Head& x = m_sheet->heads.at(h);
            l << (QStringLiteral("%1 %2").arg(x.words, x.count) + (x.words2.isEmpty() ? QString() : QStringLiteral(" %1 %2").arg(x.words2, x.count2)));
        }
    };
    for (JobRow* r : m_rows) {
        heads(r->y());
        l << r->job().title + QStringLiteral(": ") + r->detail();
    }
    return l;
}
