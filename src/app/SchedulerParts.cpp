#include "SchedulerParts.h"

#include "CommandDialogs.h"
#include "DashParts.h"
#include "FileIcons.h"
#include "FileViews.h"
#include "PageTable.h"
#include "Themes.h"

#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStyle>
#include <QStyleOptionFocusRect>
#include <QStyleOptionViewItem>
#include <QToolTip>

#include <algorithm>
#include <cmath>

namespace cron = core::cron;

namespace schedparts {

namespace {

constexpr qint64 kHour = 3600, kDay = 24 * kHour;

QString q(const char* s) { return QString::fromUtf8(s); }

QColor theme(const QString& key, const QPalette& pal)
{
    if (const themes::Theme* t = themes::now(); t && !t->c(key).isEmpty()) return QColor(t->c(key));
    return key == QLatin1String("input") ? pal.color(QPalette::Base) : dash::thin(pal, 0.18);
}

// The bars of jobs that aren't Packrat's: gray, and still seen on a gray ground.
QColor barOf(const QPalette& pal, const QString& tone) { return tone == QLatin1String("muted") ? dash::thin(pal, 0.38) : tone == QLatin1String("err") ? dash::tone(pal, tone) : dash::dot(pal, tone); }

void frame(QPainter* p, const QRectF& r, const QPalette& pal)
{
    p->setPen(Qt::NoPen);
    p->setBrush(theme(q("input"), pal));
    p->drawRoundedRect(r, 6, 6);
}
void edge(QPainter* p, const QRectF& r, const QPalette& pal)
{
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(theme(q("border"), pal), 1));
    p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
}

}  // namespace

QString clockTip(const QDateTime& server)
{
    const int minutes = qAbs(server.offsetFromUtc() - QDateTime::currentDateTime().offsetFromUtc()) / 60, h = minutes / 60, m = minutes % 60;
    QStringList l;
    if (h) l << (h == 1 ? q("1 hour") : q("%1 hours").arg(h));
    if (m) l << (m == 1 ? q("1 minute") : q("%1 minutes").arg(m));
    return q("Times are on the server's clock, %1 %2 this PC's.").arg(l.join(q(" and ")), server.offsetFromUtc() > QDateTime::currentDateTime().offsetFromUtc() ? q("ahead of") : q("behind"));
}

QString hourText(int hour) { return cron::clock(hour, 0).remove(q(":00")).remove(q(".00")); }

QString tookWords(qint64 seconds)
{
    const QString s = cron::took(seconds);
    return s.left(1).toLower() + s.mid(1);
}

QString iconOf(const QString& tone) { return tone == QLatin1String("ok") ? q("check") : tone == QLatin1String("accent") ? q("clock") : tone == QLatin1String("muted") ? q("stop") : q("alert"); }
QString inkOf(const QString& tone) { return tone == QLatin1String("warn") ? q("err") : tone == QLatin1String("accent") ? q("accent") : tone; }

QFrame* codeBox(QLabel** text) { return commanddialogs::codeBox(text); }

ButtonRow::ButtonRow(const QList<QPushButton*>& buttons) : m_buttons(buttons)
{
    for (QPushButton* b : buttons) b->setParent(this);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

int ButtonRow::place(int width, bool really) const
{
    const auto wide = [](const QPushButton* b) { return qMax(b->sizeHint().width(), b->minimumWidth()); };
    constexpr int kGap = 8;
    int all = -kGap, high = 0;
    for (const QPushButton* b : m_buttons) all += wide(b) + kGap, high = qMax(high, b->sizeHint().height());
    int x = 0, y = 0;
    for (QPushButton* b : m_buttons) {
        const int w = qMin(wide(b), width);
        if (x > 0 && x + w > width) x = 0, y += high + kGap;
        if (b == m_buttons.last() && all <= width) x = width - w;
        if (really) b->setGeometry(x, y, w, high);
        x += w + kGap;
    }
    return y + high;
}

bool ButtonRow::event(QEvent* e)
{
    if (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest || e->type() == QEvent::Show) {
        if (const int h = place(width(), true); h != height()) setFixedHeight(h);
    }
    return QWidget::event(e);
}

// ---------------------------------------------------------------------------------------------------------------
// The next 24 hours

Timeline::Timeline(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setAccessibleName(q("The Next 24 Hours"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void Timeline::setLines(const QList<Line>& lines, const QDateTime& from, const QDateTime& now)
{
    if (lines == m_lines && from == m_from && now == m_now) return;
    const bool other = lines.size() != m_lines.size();
    m_lines = lines;
    m_from = from;
    m_now = now;
    forget();
    if (other) updateGeometry();
    update();
}

void Timeline::setChosen(const QString& key)
{
    if (key == m_chosen) return;
    m_chosen = key;
    update();
}

void Timeline::setEmptyText(const QString& text)
{
    if (text == m_empty) return;
    m_empty = text;
    update();
}

int Timeline::wholeRows(int room) const
{
    const int least = fontMetrics().height() + 8, head = headHeight() + 2;
    return room >= sizeHint().height() || room < head + least ? room : head + (room - head) / least * least;
}

WholeRows::WholeRows(QWidget* area, Timeline* strip) : m_area(area), m_strip(strip)
{
    m_area->setParent(this);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumHeight(m_area->minimumHeight());
    strip->installEventFilter(this);                          // (other jobs, another text size)
}

bool WholeRows::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::LayoutRequest || e->type() == QEvent::FontChange || e->type() == QEvent::Resize) place();
    return QWidget::eventFilter(o, e);
}

void WholeRows::place() { m_area->setGeometry(0, 0, width(), m_strip->wholeRows(height())); }

int Timeline::headHeight() const { return fontMetrics().height() + 10; }
int Timeline::rowHeight() const
{
    const int least = fontMetrics().height() + 8;
    if (m_lines.isEmpty()) return least;
    return qBound(least, (height() - headHeight() - 2) / int(m_lines.size()), least + 10);
}
int Timeline::namesWidth() const
{
    if (m_names < 0) m_names = namesWide();
    return m_names;
}
int Timeline::namesWide() const
{
    int w = 90;
    for (const Line& l : m_lines) w = qMax(w, fontMetrics().horizontalAdvance(l.name) + 26);
    return qMin(w, qMax(90, width() * 30 / 100));
}
QSize Timeline::sizeHint() const { return {600, headHeight() + int(qMax<qsizetype>(2, m_lines.size())) * (fontMetrics().height() + 8) + 2}; }
QSize Timeline::minimumSizeHint() const { return {240, sizeHint().height()}; }

int Timeline::rowAt(const QPoint& at) const
{
    const int y = at.y() - headHeight() - 1;
    if (y < 0 || !rect().contains(at)) return -1;
    const int r = y / rowHeight();
    return r < m_lines.size() ? r : -1;
}

double Timeline::xOf(qint64 t) const
{
    const double left = namesWidth(), room = width() - 2 - left;
    return left + room * double(t - m_from.toSecsSinceEpoch()) / double(kDay);
}

// Many short runs are marks with a gap between them, each for all the runs in its time.
const QList<Timeline::Mark>& Timeline::marksOf(int row) const
{
    if (const auto had = m_marks.constFind(row); had != m_marks.cend()) return *had;
    const Line& l = m_lines.at(row);
    const double h = qMin(13, rowHeight() - 10), top = headHeight() + 1 + row * rowHeight() + (rowHeight() - h) / 2.0, end = width() - 2;
    constexpr double kLeast = 5, kGap = 9;
    QList<Mark> marks;
    for (const qint64 t : l.starts) {
        const double x = xOf(t), w = qMax(kLeast, xOf(t + l.length) - x);
        if (!marks.isEmpty() && l.starts.size() > 6) {
            Mark& last = marks.last();
            if (x - last.box.left() < kLeast + kGap && w <= kLeast + 1) {
                last.to = t;
                ++last.runs;
                continue;
            }
        }
        marks << Mark{QRectF(x, top, qMin(w, end - x), h), t, t, 1};
    }
    return *m_marks.insert(row, marks);
}

void Timeline::forget()
{
    m_names = -1;
    m_marks.clear();
}

void Timeline::updateRow(int row)
{
    if (row >= 0) update(0, headHeight() + row * rowHeight(), width(), rowHeight() + 2);
}

void Timeline::paintEvent(QPaintEvent* e)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = palette();
    const int head = headHeight(), rh = rowHeight(), names = namesWidth();
    const QRectF all(0, 0, width(), m_lines.isEmpty() ? height() : qMin(height(), head + int(m_lines.size()) * rh + 2));
    frame(&p, all, pal);
    QPainterPath clip;
    clip.addRoundedRect(all, 6, 6);
    p.setClipPath(clip);
    const QColor line = theme(q("border"), pal);
    const QFontMetrics fm = fontMetrics();

    // The chosen job's row, and the one under the pointer.
    for (int r = 0; r < m_lines.size(); ++r) {
        const QRectF row(1, head + 1 + r * rh, width() - 2, rh);
        if (m_lines.at(r).key == m_chosen) {
            QColor c = pal.color(QPalette::Highlight);
            c.setAlphaF(0.16f);
            p.fillRect(row, c);
        } else if (r == m_hover) {
            p.fillRect(row, dash::thin(pal, 0.05));
        }
    }
    // A line every three hours, or six where the words would meet.
    const double hour = (width() - 2 - names) / 24.0;
    int step = 3;
    const int widest = fm.horizontalAdvance(hourText(23)) + 16;
    while (step < 12 && hour * step < widest) step *= 2;
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(line);
    p.drawLine(names, 0, names, int(all.height()));
    p.drawLine(0, head, width(), head);
    for (int r = 1; r < m_lines.size(); ++r) p.drawLine(0, head + r * rh, width(), head + r * rh);
    for (int h = 0; h < 24; ++h) {
        const QDateTime t = m_from.addSecs(h * kHour);
        if (!m_from.isValid() || t.time().hour() % step) continue;
        const int x = qRound(xOf(t.toSecsSinceEpoch()));
        p.setPen(line);
        if (x > names + 1) p.drawLine(x, 0, x, int(all.height()));
        const QString text = hourText(t.time().hour());
        if (x + 8 + fm.horizontalAdvance(text) > width() - 4) continue;
        p.setPen(dash::tone(pal, q("muted")));
        p.drawText(QRect(x + 7, 0, 100, head), int(Qt::AlignLeft | Qt::AlignVCenter), text);
    }
    p.setRenderHint(QPainter::Antialiasing);
    if (m_lines.isEmpty()) {
        p.setPen(dash::tone(pal, q("muted")));
        p.drawText(QRect(12, head, width() - 24, height() - head), int(Qt::AlignCenter | Qt::TextWordWrap), m_empty);
    }
    for (int r = 0; r < m_lines.size(); ++r) {
        if (!e->rect().intersects(QRect(0, head + r * rh, width(), rh + 2))) continue;
        const Line& l = m_lines.at(r);
        p.setPen(l.tone == QLatin1String("err") ? dash::tone(pal, l.tone) : pal.color(QPalette::WindowText));
        p.drawText(QRect(12, head + 1 + r * rh, names - 20, rh), int(Qt::AlignLeft | Qt::AlignVCenter), fm.elidedText(l.name, Qt::ElideRight, names - 20));
        p.setPen(Qt::NoPen);
        p.setBrush(barOf(pal, l.tone));
        for (const Mark& m : marksOf(r)) p.drawRoundedRect(m.box, 2.5, 2.5);
    }
    // Now
    if (m_from.isValid() && m_now.isValid() && !m_lines.isEmpty()) {
        const double x = std::floor(xOf(m_now.toSecsSinceEpoch())) + 0.5;
        QColor c = dash::tone(pal, q("accent"));
        p.setPen(QPen(c, 1, Qt::DashLine));
        if (x > names + 1 && x < width() - 2) p.drawLine(QPointF(x, head + 1), QPointF(x, all.height() - 1));
    }
    p.setClipping(false);
    edge(&p, all, pal);
}

QString Timeline::tipAt(const QPoint& at) const
{
    const int r = rowAt(at);
    if (r < 0) return {};
    const Line& l = m_lines.at(r);
    const QTimeZone zone = m_from.timeZone();
    for (const Mark& m : marksOf(r)) {
        if (!m.box.adjusted(-3, -6, 3, 6).contains(at)) continue;
        const QString when = cron::shortMoment(QDateTime::fromSecsSinceEpoch(m.from, zone), m_now);
        if (m.runs > 1) {
            const QDateTime to = QDateTime::fromSecsSinceEpoch(m.to, zone);
            return q("%1\n%2 to %3: %4 runs").arg(l.name, when, cron::clock(to.time().hour(), to.time().minute())).arg(m.runs);
        }
        return l.length > 0 ? q("%1\n%2, usually %3").arg(l.name, when, tookWords(l.length)) : q("%1\n%2").arg(l.name, when);
    }
    return l.starts.size() > 1 ? q("%1\n%2, %3 runs").arg(l.name, l.words).arg(l.starts.size()) : q("%1\n%2").arg(l.name, l.words);
}

bool Timeline::event(QEvent* e)
{
    if (e->type() == QEvent::Resize || e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange || e->type() == QEvent::LocaleChange) forget();
    if (e->type() == QEvent::ToolTip) {
        auto* h = static_cast<QHelpEvent*>(e);
        const QString tip = tipAt(h->pos());
        if (tip.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(h->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(e);
}

void Timeline::mousePressEvent(QMouseEvent* e)
{
    const int r = rowAt(e->position().toPoint());
    if (e->button() != Qt::LeftButton || r < 0) return QWidget::mousePressEvent(e);
    emit chosen(m_lines.at(r).key);
}
void Timeline::mouseDoubleClickEvent(QMouseEvent* e)
{
    const int r = rowAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && r >= 0) emit opened(m_lines.at(r).key);
}
void Timeline::mouseMoveEvent(QMouseEvent* e)
{
    const int r = rowAt(e->position().toPoint());
    if (r == m_hover) return;
    updateRow(m_hover);
    updateRow(r);
    if ((r >= 0) != (m_hover >= 0)) setCursor(r >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    m_hover = r;
}
void Timeline::leaveEvent(QEvent*)
{
    updateRow(m_hover);
    m_hover = -1;
}

// ---------------------------------------------------------------------------------------------------------------
// Beside a title

HeadLine::HeadLine() { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred); }

void HeadLine::setParts(const QList<Part>& parts, const QString& right)
{
    if (parts == m_parts && right == m_right) return;
    m_parts = parts;
    m_right = right;
    setAccessibleName(text());
    update();
}

void HeadLine::setWord(const QString& text, const QString& tone)
{
    if (text == m_word && tone == m_tone) return;
    m_word = text;
    m_tone = tone;
    setAccessibleName(text);
    update();
}

QString HeadLine::text() const
{
    QStringList l;
    if (!m_word.isEmpty()) l << m_word;
    for (const Part& p : m_parts) l << p.text;
    if (!m_right.isEmpty()) l << m_right;
    return l.join(q(", "));
}

void HeadLine::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm = fontMetrics();
    const QColor quiet = palette().color(QPalette::PlaceholderText);
    if (!m_word.isEmpty()) {
        p.setPen(m_tone.isEmpty() ? quiet : dash::tone(palette(), m_tone));
        p.drawText(rect(), int(Qt::AlignLeft | Qt::AlignVCenter), fm.elidedText(m_word, Qt::ElideRight, width()));
        return;
    }
    int x = 2;
    p.setPen(quiet);
    for (const Part& part : m_parts) {
        const int w = 11 + 8 + fm.horizontalAdvance(part.text);
        if (x + w > width()) break;                                  // (the last ones go first; the bars' tips say it too)
        p.setPen(Qt::NoPen);
        p.setBrush(barOf(palette(), part.tone));
        p.drawRoundedRect(QRectF(x, height() / 2.0 - 5.5, 11, 11), 3, 3);
        p.setPen(quiet);
        p.drawText(QRect(x + 19, 0, w, height()), int(Qt::AlignLeft | Qt::AlignVCenter), part.text);
        x += w + 18;
    }
    const int right = fm.horizontalAdvance(m_right);
    if (!m_right.isEmpty() && x + right + 4 <= width()) p.drawText(rect().adjusted(0, 0, -4, 0), int(Qt::AlignRight | Qt::AlignVCenter), m_right);
}

// ---------------------------------------------------------------------------------------------------------------
// The list

QRect JobCell::box(const QRect& cell, const QWidget* w)
{
    const int side = w->style()->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, w);
    return QRect(cell.left() + 10, cell.top() + (cell.height() - side) / 2, side, side);
}

void JobCell::initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const
{
    HoverDelegate::initStyleOption(o, i);
    o->features &= ~QStyleOptionViewItem::HasCheckIndicator;
    const QString tone = i.data(pagetable::kToneRole).toString(), icon = i.data(pagetable::kStateRole).toString();
    const QColor ink = onChosen(dash::tone(m_table->palette(), tone), o->state & QStyle::State_Selected);
    if (!tone.isEmpty() && tone != QLatin1String("ok"))
        for (const QPalette::ColorRole role : {QPalette::Text, QPalette::HighlightedText})
            for (const QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive}) o->palette.setColor(g, role, ink);
    if (icon.isEmpty() || i.column() == 0) return;
    const QPixmap pm = icons::pixmap(icon, ink, 15, m_table->window()->devicePixelRatioF());
    o->features |= QStyleOptionViewItem::HasDecoration;
    o->icon = QIcon(pm);
    o->icon.addPixmap(pm, QIcon::Selected);
    o->decorationSize = QSize(15, 15);
}

void JobCell::paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    if (i.column() != 0) return HoverDelegate::paintCell(p, o, i);
    QStyleOptionViewItem ground(o);
    initStyleOption(&ground, i);
    ground.text.clear();
    m_table->style()->drawControl(QStyle::CE_ItemViewItem, &ground, p, m_table);
    const int state = i.data(pagetable::kMoreRole).toInt();         // 0: none, 1: off, 2: on; + 4: it can't be switched
    if (!(state & 3)) return;
    QStyleOptionViewItem box(o);
    box.rect = JobCell::box(o.rect, m_table);
    box.state &= ~(QStyle::State_HasFocus | QStyle::State_Selected | QStyle::State_On | QStyle::State_Off);
    box.state |= (state & 3) == 2 ? QStyle::State_On : QStyle::State_Off;
    p->save();
    if (state & 4) p->setOpacity(0.4);
    m_table->style()->drawPrimitive(QStyle::PE_IndicatorItemViewItemCheck, &box, p, m_table);
    p->restore();
}

// ---------------------------------------------------------------------------------------------------------------
// The last runs

RunsView::RunsView(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(q("Last Runs"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void RunsView::setRuns(const QList<cron::Run>& runs, const QTimeZone& zone, const QDateTime& now, const QString& none)
{
    m_cells.clear();
    for (const cron::Run& r : runs) {
        const cron::Result res = cron::resultOf(r);
        m_cells << Cells{cron::shortMoment(QDateTime::fromSecsSinceEpoch(r.start, zone), now), r.now || r.left || r.cut ? QString(QChar(0x2013)) : cron::took(r.end - r.start), res.text, inkOf(res.tone), iconOf(res.tone)};
    }
    m_none = none;
    if (m_current >= shown()) m_current = -1;
    updateGeometry();
    update();
}

void RunsView::setCurrent(int i)
{
    m_current = i >= 0 && i < shown() ? i : -1;
    update();
}

QString RunsView::shownText() const
{
    QStringList l;
    for (const Cells& c : m_cells) l << c.started + q(" | ") + c.took + q(" | ") + c.result;
    return m_cells.isEmpty() ? m_none : l.join(QLatin1Char('\n'));
}

int RunsView::rowHeight() const { return fontMetrics().height() + 11; }
QSize RunsView::sizeHint() const
{
    if (m_cells.isEmpty()) return {240, qMax(rowHeight() * 2, fontMetrics().boundingRect(QRect(0, 0, qMax(120, width() - 28), 1000), Qt::TextWordWrap, m_none).height() + 24)};
    return {240, rowHeight() * (shown() + 1) + 2};
}
QSize RunsView::minimumSizeHint() const { return {180, sizeHint().height()}; }

int RunsView::rowAt(const QPoint& at) const
{
    const int r = (at.y() - 1) / rowHeight() - 1;
    return rect().contains(at) && r >= 0 && r < shown() ? r : -1;
}

void RunsView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = palette();
    const QFontMetrics fm = fontMetrics();
    const int rh = rowHeight();
    const QRectF all = rect();
    frame(&p, all, pal);
    if (m_cells.isEmpty()) {
        p.setPen(dash::tone(pal, q("muted")));
        p.drawText(rect().adjusted(14, 8, -14, -8), int(Qt::AlignCenter | Qt::TextWordWrap), m_none);
        return edge(&p, all, pal);
    }
    QPainterPath clip;
    clip.addRoundedRect(all, 6, 6);
    p.setClipPath(clip);
    int tookW = fm.horizontalAdvance(q("Took")), startW = fm.horizontalAdvance(q("Started"));
    for (int r = 0; r < shown(); ++r) {
        tookW = qMax(tookW, fm.horizontalAdvance(m_cells.at(r).took));
        startW = qMax(startW, fm.horizontalAdvance(m_cells.at(r).started));
    }
    // In a narrow card the time it took goes first, then the day is shortened: the result is what one looks for.
    const int least = 22 + fm.averageCharWidth() * 12;
    const bool took = 12 + startW + 14 + tookW + 14 + least <= width();
    const int resultX = took ? 12 + startW + 14 + tookW + 16 : qMin(12 + startW + 14, qMax(90, width() - least));
    const auto row = [&](int y, const Cells& c, bool head, bool chosen) {
        QFont f = font();
        if (head) f.setWeight(QFont::DemiBold);
        p.setFont(f);
        const QColor text = pal.color(QPalette::WindowText);
        p.setPen(text);
        p.drawText(QRect(12, y, (took ? startW : resultX - 24) + 2, rh), int(Qt::AlignLeft | Qt::AlignVCenter), QFontMetrics(f).elidedText(c.started, Qt::ElideRight, (took ? startW : resultX - 24) + 2));
        if (took) {
            if (!head) p.setPen(onChosen(dash::tone(pal, q("muted")), chosen));
            p.drawText(QRect(12 + startW + 14, y, tookW + 2, rh), int(Qt::AlignRight | Qt::AlignVCenter), c.took);
        }
        int x = resultX;
        if (!head) {
            const QColor ink = onChosen(dash::tone(pal, c.tone), chosen);
            icons::paint(&p, c.icon, QRectF(x, y + (rh - 15) / 2.0, 15, 15), ink);
            x += 22;
            p.setPen(c.tone == QLatin1String("err") ? ink : text);
        }
        p.drawText(QRect(x, y, width() - x - 10, rh), int(Qt::AlignLeft | Qt::AlignVCenter), fm.elidedText(c.result, Qt::ElideRight, width() - x - 10));
    };
    row(1, {q("Started"), q("Took"), q("Result"), {}, {}}, true, false);
    p.setPen(theme(q("border"), pal));
    p.setRenderHint(QPainter::Antialiasing, false);
    p.drawLine(0, rh, width(), rh);
    p.setRenderHint(QPainter::Antialiasing);
    for (int r = 0; r < shown(); ++r) {
        const QRectF at(0, 1 + (r + 1) * rh, width(), rh);
        if (r == m_current) p.fillRect(at, fileviews::chosenColor(pal));
        else if (r == m_hover) p.fillRect(at, dash::thin(pal, 0.05));
        row(int(at.top()), m_cells.at(r), false, r == m_current);
    }
    p.setClipping(false);
    edge(&p, all, pal);
}

bool RunsView::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip) {
        auto* h = static_cast<QHelpEvent*>(e);
        const int r = rowAt(h->pos());
        if (r < 0) QToolTip::hideText();
        else QToolTip::showText(h->globalPos(), q("%1, %2\n%3").arg(m_cells.at(r).started, m_cells.at(r).took, m_cells.at(r).result), this);
        return true;
    }
    return QWidget::event(e);
}

void RunsView::mousePressEvent(QMouseEvent* e)
{
    const int r = rowAt(e->position().toPoint());
    if (e->button() != Qt::LeftButton || r < 0) return QWidget::mousePressEvent(e);
    setCurrent(r);
    emit picked(r);
}
void RunsView::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (const int r = rowAt(e->position().toPoint()); e->button() == Qt::LeftButton && r >= 0) emit opened(r);
}
void RunsView::mouseMoveEvent(QMouseEvent* e)
{
    const int r = rowAt(e->position().toPoint());
    if (r == m_hover) return;
    m_hover = r;
    setCursor(r >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}
void RunsView::leaveEvent(QEvent*)
{
    m_hover = -1;
    update();
}
void RunsView::keyPressEvent(QKeyEvent* e)
{
    const int step = e->key() == Qt::Key_Down ? 1 : e->key() == Qt::Key_Up ? -1 : 0;
    if (step && shown()) {
        setCurrent(qBound(0, m_current + step, shown() - 1));
        emit picked(m_current);
        return;
    }
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && m_current >= 0) {
        emit opened(m_current);
        return;
    }
    QWidget::keyPressEvent(e);
}

}  // namespace schedparts
