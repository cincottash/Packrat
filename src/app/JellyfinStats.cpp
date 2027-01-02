#include "JellyfinStats.h"

#include "BackupParts.h"
#include "Dashboard.h"
#include "DashParts.h"
#include "FileDialogs.h"
#include "FilesChrome.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "PageTable.h"
#include "ReadOnly.h"
#include "TailscaleDialogs.h"
#include "Themes.h"
#include "core/Format.h"

#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QFont>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QRegion>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QStyle>
#include <QThreadPool>
#include <QTimeZone>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>

using namespace core::watch;
namespace fmt = core::fmt;
namespace jelly = core::jelly;
using Kind = DashGrid::Kind;
using P = JellyfinClient;
using watchparts::HoursChart;
using watchparts::Names;
using watchparts::TopBars;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QTimeZone zone() { return QTimeZone::systemTimeZone(); }
QFont small(QFont f)
{
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.9 : 9);
    return f;
}
QFont strong(QFont f)
{
    f.setWeight(QFont::DemiBold);
    return f;
}

// How much two colors differ in brightness, as WCAG counts it: 1 to 21.
double contrast(const QColor& a, const QColor& b)
{
    const auto light = [](const QColor& c) {
        const auto one = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * one(c.redF()) + 0.7152 * one(c.greenF()) + 0.0722 * one(c.blueF());
    };
    const double x = light(a) + 0.05, y = light(b) + 0.05;
    return x > y ? x / y : y / x;
}
QColor mixed(const QColor& a, const QColor& b, double t)
{
    return QColor(qRound(a.red() + (b.red() - a.red()) * t), qRound(a.green() + (b.green() - a.green()) * t), qRound(a.blue() + (b.blue() - a.blue()) * t));
}

constexpr int kSwatch = 10, kLine = 20;
constexpr qint64 kFresh = 60;                                     // seconds: what was read just now isn't read again by opening the page

// The kept choices of the drop-downs, in this order in the settings.
enum Choice { HoursRange, WhoSeen, MostRange, NeverAge };
const QString kPlugin = QStringLiteral("Playback Reporting");

enum { kWhen, kWho, kWhat, kEnded };                              // the columns of Who Watched What
enum { kTitle, kAdded, kSize };                                   // ... of Never Watched

QString valueOf(Range r) { return r == Weeks12 ? q("12w") : r == Months12 ? q("12m") : r == Start ? q("start") : q("4w"); }
Range rangeOf(const QString& s) { return s == QLatin1String("12w") ? Weeks12 : s == QLatin1String("12m") ? Months12 : s == QLatin1String("start") ? Start : Weeks4; }
QString inTime(Range r) { return r == Weeks12 ? q("in the last 12 weeks") : r == Months12 ? q("in the last 12 months") : q("in the last 4 weeks"); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The parts of the cards

namespace watchparts {

QColor color(int lane, const QColor& card)
{
    // Checked on the lightest, the darkest and the strongest cards of the themes: next to each other they also differ for
    // eyes that don't tell red from green. The order is fixed, a user keeps the color whatever is shown.
    static constexpr QRgb kDark[kColors] = {0xff3b82f6, 0xffc26bb8, 0xfffd6e39, 0xff0bd593, 0xffa070ff, 0xffb3a620, 0xff4bb6e5, 0xff349c38};
    static constexpr QRgb kLight[kColors] = {0xff2563eb, 0xff8c1b77, 0xffff4810, 0xff089686, 0xffa53aeb, 0xffb08904, 0xff025a86, 0xff385e0a};
    const bool dark = contrast(card, Qt::black) < contrast(card, Qt::white);
    const QColor to = dark ? Qt::white : Qt::black;
    if (lane < 0 || lane >= kColors) return mixed(card, to, dark ? 0.55 : 0.52);
    QColor c(dark ? kDark[lane] : kLight[lane]);
    for (int k = 0; k < 40 && contrast(c, card) < 3; ++k) c = mixed(c, to, 0.04);
    return c;
}

QColor color(int lane, const QPalette& pal)
{
    const QColor card = pal.color(QPalette::Button);              // (the card's own: themes::palette)
    return color(lane, card.alpha() == 255 || !themes::now() ? card : QColor(themes::now()->c(QStringLiteral("card"))));
}

Names::Names(bool wraps, QWidget* parent) : QWidget(parent), m_wraps(wraps)
{
    QSizePolicy p(QSizePolicy::Expanding, wraps ? QSizePolicy::Minimum : QSizePolicy::Preferred);
    p.setHeightForWidth(wraps);
    setSizePolicy(p);
}

void Names::set(const QList<Name>& names)
{
    if (names == m_names) return;
    m_names = names;
    setAccessibleName(shownText());
    updateGeometry();
    update();
    check();
}

QString Names::shownText() const
{
    QStringList l;
    for (const Name& n : m_names) l << (n.value.isEmpty() ? n.text : n.text + QLatin1Char(' ') + n.value);
    return l.join(QStringLiteral(", "));
}

// On a scaled screen letters have a fraction of a pixel in their width: rounded down, the last one would be cut.
static int widthOf(const QString& text, const QFont& f) { return int(std::ceil(QFontMetricsF(f).horizontalAdvance(text))) + 1; }

int Names::wide(const Name& n) const
{
    return (n.lane >= 0 ? kSwatch + 8 : 0) + widthOf(n.text, font()) + (n.value.isEmpty() ? 0 : 6 + widthOf(n.value, font()));
}

QList<QRect> Names::places(int width) const
{
    QList<QRect> l;
    int x = 0, y = m_wraps ? 0 : qMax(0, (height() - kLine) / 2);   // (one line stands level with the title beside it)
    for (const Name& n : m_names) {
        const int w = wide(n);
        if (m_wraps && x > 0 && x + w > width) {
            x = 0;
            y += kLine;
        }
        l << QRect(x, y, w, kLine);
        x += w + 18;
    }
    return l;
}

bool Names::fitsHere() const { return m_names.isEmpty() || places(width()).last().right() < width(); }
QSize Names::sizeHint() const { return {m_names.isEmpty() ? 0 : places(100000).last().right() + 1, kLine}; }
QSize Names::minimumSizeHint() const
{
    int w = 0;
    if (m_wraps)
        for (const Name& n : m_names) w = qMax(w, qMin(wide(n), 120));
    return {w, kLine};
}
int Names::heightForWidth(int width) const { return m_names.isEmpty() ? kLine : places(width).last().bottom() + 1; }

void Names::check()
{
    const int now = fitsHere();
    if (now == m_fits) return;
    m_fits = now;
    update();
    emit fits(now);
}

void Names::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    check();
}

void Names::paintEvent(QPaintEvent*)
{
    if (!m_wraps && !fitsHere()) return;                          // half of it would be wrong: it is said elsewhere
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QList<QRect> at = places(width());
    const QColor quiet = dash::tone(palette(), q("muted"));
    for (qsizetype i = 0; i < at.size(); ++i) {
        const Name& n = m_names.at(i);
        QRect r = at.at(i).intersected(rect());
        if (n.lane >= 0) {
            p.setPen(Qt::NoPen);
            p.setBrush(color(n.lane, palette()));
            p.drawRoundedRect(QRectF(r.left(), r.top() + (r.height() - kSwatch) / 2.0, kSwatch, kSwatch), 3, 3);
            r.setLeft(r.left() + kSwatch + 8);
        }
        p.setPen(n.lane >= 0 ? palette().color(QPalette::WindowText) : quiet);
        p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(n.text, Qt::ElideRight, r.width()));
        if (n.value.isEmpty()) continue;
        r.setLeft(r.left() + widthOf(n.text, font()) + 6);
        p.setPen(quiet);
        p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, n.value);
    }
}

// ---- the hours ----

HoursChart::HoursChart(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void HoursChart::set(const Chart& c, const Lanes& l, Range r, const QDate& today, const QString& none)
{
    m_chart = c;
    m_lanes = l;
    m_range = r;
    m_today = today;
    m_none = none;
    qint64 most = 0;
    for (const Bar& b : c.bars) most = qMax(most, b.all());
    m_scale = scale(most);
    m_hover = -1;
    QStringList words;
    for (const Chart::Group& g : c.groups) words << g.text + QStringLiteral(": ") + hours(g.all);
    setAccessibleName(q("Hours watched"));
    setAccessibleDescription(words.join(QStringLiteral(", ")));
    update();
}

QStringList HoursChart::ticks() const
{
    QStringList l;
    for (int i = 0; i <= 3; ++i) l << QLocale::system().toString(m_scale.step * i, 'f', 0) + (i < 3 ? QString() : m_scale.minutes ? QStringLiteral(" min") : QStringLiteral(" h"));
    return l;
}

HoursChart::Shape HoursChart::shape() const
{
    const QFontMetrics fm(small(font())), bold(strong(font()));
    int left = 0;
    for (const QString& t : ticks()) left = qMax(left, widthOf(t, small(font())));
    left += 9;
    const double top = fm.height() / 2.0;
    Shape s;
    s.under = fm.height() + bold.height() + 8;
    if (height() - top - s.under < 45) s.under = 0;               // too low for both: the bars, and the words are in the tips
    s.plot = QRectF(left, std::floor(top), qMax(10.0, double(width() - left - 1)), qMax(10.0, std::floor(height() - top - (s.under ? s.under : fm.height() / 2.0 + 1))));
    s.slot = m_chart.bars.isEmpty() ? 0 : s.plot.width() / double(m_chart.bars.size());
    return s;
}

QRect HoursChart::slotOf(int bar) const
{
    const Shape s = shape();
    return QRectF(s.plot.left() + s.slot * bar, s.plot.top(), s.slot, s.plot.height()).toAlignedRect();
}

QString HoursChart::tipOf(int bar) const
{
    if (bar < 0 || bar >= m_chart.bars.size()) return {};
    const Bar& b = m_chart.bars.at(bar);
    const QLocale en(QLocale::English, QLocale::UnitedStates);
    const QString day = m_range == Weeks4 ? en.toString(b.from, q("dddd, ")) + dayText(b.from, m_today, true) : m_range == Weeks12 ? spanText(b.from, b.to) : en.toString(b.from, q("MMMM yyyy"));
    QStringList l{QStringLiteral("<b>%1</b>").arg(day.toHtmlEscaped())};
    for (qsizetype i = 0; i < b.each.size(); ++i)
        if (b.each.at(i) > 0) l << QStringLiteral("<span style=\"color:%1\">■</span> %2 %3").arg(color(m_lanes.others && i == m_lanes.lanes.size() - 1 ? kColors : int(i), palette()).name(), m_lanes.lanes.at(i).name.toHtmlEscaped(), hours(b.each.at(i)));
    if (l.size() > 2) l << QStringLiteral("Together %1").arg(hours(b.all()));
    if (l.size() == 1) l << (b.kept ? q("Nobody watched anything.") : q("Jellyfin has nothing written down from that time."));
    return QStringLiteral("<p style=\"white-space:pre\">%1</p>").arg(l.join(QStringLiteral("<br>")));
}

void HoursChart::paintEvent(QPaintEvent*)
{
    if (m_chart.bars.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Shape s = shape();
    const QFont words = small(font()), bold = strong(font());
    const QFontMetrics fm(words), bm(bold);
    const QColor ink = palette().color(QPalette::WindowText), quiet = dash::tone(palette(), q("muted"));
    const QColor grid = dash::thin(palette(), 0.07), base = dash::thin(palette(), 0.18);
    const QStringList marks = ticks();
    const double bottom = s.plot.bottom();

    if (m_hover >= 0) p.fillRect(QRectF(s.plot.left() + s.slot * m_hover, s.plot.top(), s.slot, s.plot.height()), dash::thin(palette(), 0.06));
    // The time before Jellyfin's log begins: not a time when nobody watched.
    int unknown = 0;
    while (unknown < m_chart.bars.size() && !m_chart.bars.at(unknown).kept) ++unknown;
    const QRectF before(s.plot.left(), s.plot.top(), s.slot * unknown, s.plot.height());
    const bool empty = !m_none.isEmpty();                     // nothing to measure: no lines through the words, no sums
    if (unknown && !empty) p.fillRect(before, dash::thin(palette(), 0.035));

    p.setFont(words);
    for (int i = 0; i <= (empty ? 0 : 3); ++i) {
        const double y = std::round(bottom - s.plot.height() * i / 3) + 0.5;
        p.setPen(QPen(i ? grid : base, 1));
        p.drawLine(QPointF(s.plot.left(), y), QPointF(s.plot.right(), y));
        if (empty) break;
        p.setPen(quiet);
        p.drawText(QRectF(0, y - fm.height() / 2.0, s.plot.left() - 9, fm.height()), Qt::AlignRight | Qt::AlignVCenter, marks.at(i));
    }
    // Between the weeks, down to their sums (but not through the words that lie there).
    const QString away = q("Not Written Down");
    QRectF said;
    if (unknown && m_none.isEmpty() && before.width() > fm.horizontalAdvance(away) + 12) {
        said = QRectF(0, 0, fm.horizontalAdvance(away) + 12, fm.height() + 6);
        said.moveCenter(before.center());
        p.setPen(quiet);
        p.drawText(said, Qt::AlignCenter, away);
        p.setClipRegion(QRegion(rect()).subtracted(said.toAlignedRect()));
    }
    double x = s.plot.left();
    for (qsizetype i = 0; !empty && i + 1 < m_chart.groups.size() && m_chart.groups.at(i).bars > 1; ++i) {
        x += s.slot * m_chart.groups.at(i).bars;
        p.setPen(QPen(grid, 1));
        p.drawLine(QPointF(std::round(x) + 0.5, s.plot.top()), QPointF(std::round(x) + 0.5, s.under ? height() - 2 : bottom));
    }
    p.setClipping(false);

    const double wide = qBound(3.0, std::floor(s.slot * 0.6), 24.0), perMs = s.plot.height() / m_scale.top();
    p.setPen(Qt::NoPen);
    for (qsizetype i = 0; i < m_chart.bars.size(); ++i) {
        const Bar& b = m_chart.bars.at(i);
        const double left = std::round(s.plot.left() + s.slot * (double(i) + 0.5) - wide / 2);
        qsizetype last = -1;
        for (qsizetype k = 0; k < b.each.size(); ++k)
            if (b.each.at(k) > 0) last = k;
        double y = std::round(bottom);
        for (qsizetype k = 0; k <= last; ++k) {
            if (b.each.at(k) <= 0) continue;
            // (a gap of 2 px between two users; whoever watched for a minute is still seen)
            const double high = qMax(2.0, double(b.each.at(k)) * perMs - (k == last ? 0 : 2));
            const QRectF r(left, y - high, wide, high);
            QColor c = color(m_lanes.others && k == m_lanes.lanes.size() - 1 ? kColors : int(k), palette());
            if (i == m_hover) c = mixed(c, ink, 0.15);
            p.setBrush(c);
            if (k == last && high >= 4) {
                const double round = qMin(3.0, wide / 3);
                QPainterPath top;
                top.moveTo(r.bottomLeft());
                top.lineTo(r.left(), r.top() + round);
                top.quadTo(r.topLeft(), QPointF(r.left() + round, r.top()));
                top.lineTo(r.right() - round, r.top());
                top.quadTo(r.topRight(), QPointF(r.right(), r.top() + round));
                top.lineTo(r.bottomRight());
                top.closeSubpath();
                p.drawPath(top);
            } else {
                p.drawRect(r);
            }
            y -= high + 2;
        }
    }

    if (s.under) {
        // Every name whole: the shorter form where the week is narrow, and with twelve of them every second one if need be.
        x = s.plot.left();
        const double step = s.slot * m_chart.groups.first().bars;
        const auto name = [&](const Chart::Group& g) { return fm.horizontalAdvance(g.text) + 6 <= step ? g.text : g.text.section(QStringLiteral(" to "), 0, 0); };
        int every = 1;
        for (const Chart::Group& g : m_chart.groups)
            if (fm.horizontalAdvance(name(g)) + 6 > step || bm.horizontalAdvance(hours(g.all)) + 6 > step) every = 2;
        for (qsizetype i = 0; i < m_chart.groups.size(); ++i, x += step) {
            if (every > 1 && (m_chart.groups.size() - 1 - i) % every) continue;
            const Chart::Group& g = m_chart.groups.at(i);
            const QRectF r(x - (every - 1) * step / 2, bottom + 6, step * every, fm.height());
            p.setFont(words);
            p.setPen(quiet);
            p.drawText(r, Qt::AlignCenter, name(g));
            bool known = false;
            for (int k = 0; k < g.bars; ++k) known = known || m_chart.bars.at(i * g.bars + k).kept;
            if (!known || empty) continue;
            p.setFont(bold);
            p.setPen(ink);
            // (whole at the right edge, too)
            const QString all = g.all > 0 ? hours(g.all) : q("0");
            const double wide = bm.horizontalAdvance(all) + 2, left = qMin(r.center().x() - wide / 2, width() - wide - 1.0);
            p.drawText(QRectF(left, r.bottom() + 1, wide, bm.height()), Qt::AlignCenter, all);
        }
    }
    if (!m_none.isEmpty()) {
        p.setFont(font());
        p.setPen(quiet);
        p.drawText(s.plot, Qt::AlignCenter | Qt::TextWordWrap, m_none);
    }
}

void HoursChart::mouseMoveEvent(QMouseEvent* e)
{
    const Shape s = shape();
    const double x = e->position().x() - s.plot.left();
    const int now = s.slot > 0 && x >= 0 && x < s.plot.width() ? qMin(int(x / s.slot), int(m_chart.bars.size()) - 1) : -1;
    if (now != m_hover) {
        m_hover = now;
        update();
        // Said at once and beside the bar: this is what a chart is pointed at for.
        if (now < 0) QToolTip::hideText();
        else QToolTip::showText(mapToGlobal(slotOf(now).topRight() + QPoint(6, 0)), tipOf(now), this);
    }
    e->ignore();
}

void HoursChart::leaveEvent(QEvent* e)
{
    QWidget::leaveEvent(e);
    m_hover = -1;
    update();
}

bool HoursChart::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip) {
        const QPoint at = static_cast<QHelpEvent*>(e)->pos();
        const Shape s = shape();
        const int bar = s.slot > 0 ? int((at.x() - s.plot.left()) / s.slot) : -1;
        if (at.x() < s.plot.left() || bar < 0 || bar >= m_chart.bars.size()) QToolTip::hideText();
        else if (!QToolTip::isVisible()) QToolTip::showText(mapToGlobal(slotOf(bar).topRight() + QPoint(6, 0)), tipOf(bar), this);
        return true;
    }
    return QWidget::event(e);
}

// ---- what is watched most ----

TopBars::TopBars(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void TopBars::set(const Most& m, const Lanes& l, const QString& none)
{
    m_most = m;
    m_lanes = l;
    m_none = none;
    m_hover = {false, -1};
    QStringList words;
    for (const bool shows : {false, true})
        for (const Top& t : list(shows).mid(0, 5)) words << QStringLiteral("%1: %2").arg(t.name).arg(t.all);
    setAccessibleName(q("Most watched"));
    setAccessibleDescription(words.join(QStringLiteral(", ")));
    update();
}

int TopBars::headHeight() const { return QFontMetrics(small(font())).height() + 6; }
int TopBars::rowHeight() const { return fontMetrics().height() + 18; }
int TopBars::shownRows() const { return qMax(1, (height() - headHeight() + 6) / rowHeight()); }

QRect TopBars::rowRect(bool shows, int row) const
{
    const int gap = qBound(14, width() / 16, 30), wide = (width() - gap) / 2;
    return QRect(shows ? wide + gap : 0, headHeight() + row * rowHeight(), wide, rowHeight());
}

QString TopBars::tipOf(bool shows, int row) const
{
    if (row < 0 || row >= list(shows).size()) return {};
    const Top& t = list(shows).at(row);
    QStringList l{QStringLiteral("<b>%1</b>").arg(t.name.toHtmlEscaped())};
    for (qsizetype i = 0; i < t.each.size(); ++i)
        if (t.each.at(i) > 0) l << QStringLiteral("<span style=\"color:%1\">■</span> %2 %3").arg(color(m_lanes.others && i == m_lanes.lanes.size() - 1 ? kColors : int(i), palette()).name(), m_lanes.lanes.at(i).name.toHtmlEscaped(), shows ? fmt::countOf(t.each.at(i), q("episode"), q("episodes")) : fmt::countOf(t.each.at(i), q("time"), q("times")));
    return QStringLiteral("<p style=\"white-space:pre\">%1</p>").arg(l.join(QStringLiteral("<br>")));
}

void TopBars::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = palette().color(QPalette::WindowText), quiet = dash::tone(palette(), q("muted"));
    QFont capitals = small(font());
    capitals.setWeight(QFont::DemiBold);
    capitals.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    const QFont words = small(font());
    const QFontMetrics fm(font());
    for (const bool shows : {false, true}) {
        const QRect column = rowRect(shows, 0);
        const QRect head(column.left(), 0, column.width(), headHeight() - 6);
        p.setPen(quiet);
        p.setFont(capitals);
        const int here = qMin(shownRows(), int(list(shows).size()));
        const QString name = (shows ? q("SHOWS") : q("FILMS")) + (here < list(shows).size() ? QStringLiteral("  %1 OF %2").arg(here).arg(list(shows).size()) : QString()), what = shows ? q("Episodes Played") : q("Times Played");
        p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, name);
        p.setFont(words);
        if (QFontMetrics(capitals).horizontalAdvance(name) + QFontMetrics(words).horizontalAdvance(what) + 10 < head.width()) p.drawText(head, Qt::AlignRight | Qt::AlignVCenter, what);
        p.setFont(font());
        if (list(shows).isEmpty()) {
            p.drawText(QRect(column.left(), column.top(), column.width(), height() - column.top()), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, !m_none.isEmpty() ? m_none : shows ? q("No episode was played.") : q("No film was played."));
            continue;
        }
        const double most = list(shows).first().all;
        for (int i = 0; i < here; ++i) {
            const Top& t = list(shows).at(i);
            const QRect r = rowRect(shows, i);
            if (m_hover == qMakePair(shows, i)) {
                p.setPen(Qt::NoPen);
                p.setBrush(dash::thin(palette(), 0.06));
                p.drawRoundedRect(QRectF(r).adjusted(-6, 0, 6, -4), 5, 5);
            }
            const QRect line(r.left(), r.top() + 1, r.width(), fm.height());
            const QString n = fmt::count(t.all);
            p.setPen(ink);
            p.drawText(line, Qt::AlignRight | Qt::AlignVCenter, n);
            p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(t.name, Qt::ElideRight, line.width() - widthOf(n, font()) - 10));
            // One bar, round at both ends, cut where the next user begins.
            const QRectF bar(r.left(), line.bottom() + 4, qMax(6.0, r.width() * t.all / most), 6);
            QPainterPath shape;
            shape.addRoundedRect(bar, 3, 3);
            p.save();
            p.setClipPath(shape);
            double x = bar.left();
            for (qsizetype k = 0, left = t.all; k < t.each.size(); ++k) {
                if (t.each.at(k) <= 0) continue;
                left -= t.each.at(k);
                const double w = bar.width() * t.each.at(k) / t.all;
                p.fillRect(QRectF(x, bar.top(), left > 0 ? qMax(1.0, w - 2) : w + 1, bar.height()), color(m_lanes.others && k == m_lanes.lanes.size() - 1 ? kColors : int(k), palette()));
                x += w;
            }
            p.restore();
        }
    }
}

QPair<bool, int> TopBars::at(const QPoint& p) const
{
    for (const bool shows : {false, true})
        for (int i = 0; i < qMin(shownRows(), int(list(shows).size())); ++i)
            if (rowRect(shows, i).contains(p)) return {shows, i};
    return {false, -1};
}

void TopBars::mouseMoveEvent(QMouseEvent* e)
{
    if (const auto now = at(e->position().toPoint()); now != m_hover) {
        m_hover = now;
        update();
    }
    e->ignore();
}

void TopBars::leaveEvent(QEvent* e)
{
    QWidget::leaveEvent(e);
    m_hover = {false, -1};
    update();
}

void TopBars::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (const auto [shows, row] = at(e->position().toPoint()); row >= 0 && e->button() == Qt::LeftButton) emit opened(list(shows).at(row).id, shows);
}

void TopBars::contextMenuEvent(QContextMenuEvent* e)
{
    const auto [shows, row] = at(e->pos());
    QMenu* m = row >= 0 && menuFor ? menuFor(list(shows).at(row).id, shows) : nullptr;
    if (!m) return e->ignore();                                   // the card's own menu
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->popup(e->globalPos());
}

bool TopBars::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip) {
        const auto* h = static_cast<QHelpEvent*>(e);
        const auto [shows, row] = at(h->pos());
        if (row < 0) QToolTip::hideText();
        else QToolTip::showText(h->globalPos(), tipOf(shows, row), this, rowRect(shows, row));
        return true;
    }
    return QWidget::event(e);
}

}  // namespace watchparts

// ---------------------------------------------------------------------------------------------------------------
// Reading

StatsReader::StatsReader(JellyfinClient& c, QObject* parent) : QObject(parent), m_c(c) {}

void StatsReader::ask(const QString& path, const P::Query& query, std::function<void(const QByteArray&)> then, bool needed)
{
    m_c.get(path, query, [self = QPointer<StatsReader>(this), round = m_round, then = std::move(then), needed](const P::Answer& a) {
        if (!self || round != self->m_round) return;
        if (!a.ok() && needed) return self->fail(a.error);
        then(a.ok() ? a.body : QByteArray());
    }, 60000);
}

template <class T>
void StatsReader::away(std::function<T()> work, std::function<void(T)> then)
{
    QThreadPool::globalInstance()->start([self = QPointer<StatsReader>(this), round = m_round, work = std::move(work), then = std::move(then)] {
        const auto r = std::make_shared<T>(work());
        QMetaObject::invokeMethod(qApp, [self, round, r, then] {
            if (self && round == self->m_round) then(std::move(*r));
        }, Qt::QueuedConnection);
    });
}

void StatsReader::say(const QString& doing)
{
    m_doing = doing;
    emit changed();
}

void StatsReader::fail(const QString& why)
{
    stop();
    m_problem = why.isEmpty() ? q("Jellyfin didn't answer.") : why;
    emit changed();
}

void StatsReader::stop()
{
    ++m_round;
    const bool was = m_reading;
    m_reading = false;
    m_doing.clear();
    m_new.reset();
    m_log.clear();
    if (was) emit changed();
}

void StatsReader::read()
{
    ++m_round;
    m_reading = true;
    m_problem.clear();
    m_new = std::make_shared<All>();
    m_new->me = jelly::plainId(m_c.userId());
    m_log.clear();
    m_now.clear();
    m_devices.clear();
    say(q("who is watching"));
    // First what plays now: whatever ends or begins after this is in the log.
    ask(q("/Sessions"), {}, [this](const QByteArray& body) {
        for (const jelly::Session& s : jelly::parseSessions(QJsonDocument::fromJson(body))) {
            if (s.on) m_now << Playing{jelly::plainId(s.userId), jelly::plainId(s.item.id)};
            m_devices << s.device;
        }
        devices();
    });
}

void StatsReader::devices()
{
    ask(q("/Devices"), {}, [this](const QByteArray& body) {
        for (const jelly::Device& d : jelly::parseDevices(QJsonDocument::fromJson(body))) m_devices << d.name;
        m_devices.removeAll(QString());
        m_devices.removeDuplicates();
        people();
    }, false);
}

void StatsReader::people()
{
    ask(q("/Users"), {}, [this](const QByteArray& body) {
        for (const jelly::User& u : jelly::parseUsers(QJsonDocument::fromJson(body))) m_new->people << Person{jelly::plainId(u.id), u.name, {}};
        log(0);
    });
}

void StatsReader::log(int from)
{
    if (!from) say(q("the activity"));
    ask(q("/System/ActivityLog/Entries"), {{q("startIndex"), QString::number(from)}, {q("limit"), q("1000")}}, [this, from](const QByteArray& body) {
        away<LogPage>([body] { return parseLog(body); }, [this, from](LogPage p) {
            if (!p.ok) return fail(q("Jellyfin's activity couldn't be read."));
            m_log += p.entries;
            if (p.oldest.isValid() && (!m_new->since.isValid() || p.oldest < m_new->since)) m_new->since = p.oldest;
            const int next = from + p.read;
            if (p.read <= 0 || next >= p.total) return person(0, true, 0);
            say(QStringLiteral("the activity, %1 of %2 entries").arg(fmt::count(next), fmt::count(p.total)));
            log(next);
        });
    });
}

void StatsReader::take(const ItemPage& p, const QString& user)
{
    for (const jelly::Item& i : p.items) m_new->items.insert(jelly::plainId(i.id), i);
    if (user.isEmpty()) return;
    for (Person& one : m_new->people)
        if (one.id == user) one.seen.insert(p.seen);
}

// What one user has watched: first what has the mark, then what was started without being watched to its end (the most
// often started ones first: after the first one with none, there are no more).
void StatsReader::person(int which, bool played, int from)
{
    if (which >= m_new->people.size()) return films(0);
    const Person& one = m_new->people.at(which);
    if (played && !from) say(QStringLiteral("what %1 watched").arg(one.name));
    P::Query query{{q("userId"), one.id}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Movie,Episode")}, {q("isPlayed"), played ? q("true") : q("false")}, {q("enableUserData"), q("true")}, {q("enableImages"), q("false")},
                   {q("collapseBoxSetItems"), q("false")}, {q("startIndex"), QString::number(from)}, {q("limit"), q("500")}};
    if (played) query << qMakePair(q("sortBy"), q("SortName")) << qMakePair(q("sortOrder"), q("Ascending"));
    else query << qMakePair(q("sortBy"), q("PlayCount")) << qMakePair(q("sortOrder"), q("Descending"));
    ask(q("/Items"), query, [this, which, played, from, id = one.id, name = one.name](const QByteArray& body) {
        // (a user who may see nothing, or whom the server doesn't tell of: the others are told all the same)
        if (body.isEmpty()) {
            if (!m_new->unread.contains(name)) m_new->unread << name;
            return person(which + 1, true, 0);
        }
        away<ItemPage>([body, played] {
            ItemPage p = parsePage(body);
            if (!played) p.items.removeIf([&p](const jelly::Item& i) { return !p.seen.contains(jelly::plainId(i.id)); });
            return p;
        }, [this, which, played, from, id, name](ItemPage p) {
            if (!p.ok) return fail(QStringLiteral("What %1 watched couldn't be read.").arg(name));
            take(p, id);
            const int next = from + p.read;
            if (p.read > 0 && next < p.total && (played || p.lastTimes > 0)) {
                if (played) say(QStringLiteral("what %1 watched, %2 of %3").arg(name, fmt::count(next), fmt::count(p.total)));
                return person(which, played, next);
            }
            played ? person(which, false, 0) : person(which + 1, true, 0);
        });
    }, false);
}

void StatsReader::films(int from)
{
    if (!from) say(q("the films"));
    ask(q("/Items"), {{q("userId"), m_new->me}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Movie")}, {q("fields"), q("DateCreated,Path")}, {q("enableUserData"), q("true")}, {q("enableImages"), q("false")}, {q("collapseBoxSetItems"), q("false")},
                      {q("sortBy"), q("SortName")}, {q("sortOrder"), q("Ascending")}, {q("startIndex"), QString::number(from)}, {q("limit"), q("500")}}, [this, from](const QByteArray& body) {
        away<ItemPage>([body] { return parsePage(body); }, [this, from](ItemPage p) {
            if (!p.ok) return fail(q("The films couldn't be read."));
            take(p, {});
            for (const jelly::Item& i : p.items) m_new->films << jelly::plainId(i.id);
            const int next = from + p.read;
            if (p.read > 0 && next < p.total) {
                say(QStringLiteral("the films, %1 of %2").arg(fmt::count(next), fmt::count(p.total)));
                return films(next);
            }
            m_new->films.removeDuplicates();
            QStringList ids;                                      // in the log, and not among what was read
            QSet<QString> had;
            for (const Entry& e : std::as_const(m_log)) {
                if (e.item.isEmpty() || had.contains(e.item)) continue;
                had.insert(e.item);
                if (!m_new->items.contains(e.item)) ids << e.item;
            }
            missing(ids, 0);
        });
    });
}

void StatsReader::missing(const QStringList& ids, int from)
{
    if (from >= ids.size()) return pair();
    ask(q("/Items"), {{q("ids"), ids.mid(from, 100).join(QLatin1Char(','))}, {q("enableImages"), q("false")}}, [this, ids, from](const QByteArray& body) {
        away<ItemPage>([body] { return parsePage(body); }, [this, ids, from](ItemPage p) {
            take(p, {});                                          // (those that were deleted don't come: the log has their names)
            missing(ids, from + 100);
        });
    }, false);
}

void StatsReader::pair()
{
    Facts f;
    f.devices = m_devices;
    f.now = m_now;
    f.nowKnown = true;
    f.at = QDateTime::currentDateTimeUtc();
    away<QStringList>([all = m_new, log = m_log, f]() mutable {
        f.ticks = [all](const QString& id) {
            const auto i = all->items.constFind(id);
            return i == all->items.constEnd() ? qint64(0) : i->ticks;
        };
        f.title = [all](const QString& id) {
            const auto i = all->items.constFind(id);
            return i == all->items.constEnd() ? QString() : logTitle(*i);
        };
        all->viewings = viewings(log, f);
        settle(all->viewings, all->people);
        return neverOpened(*all);
    }, [this](QStringList never) { sizes(never, 0); });
}

void StatsReader::sizes(const QStringList& ids, int from)
{
    if (from < ids.size()) {
        say(ids.size() > 100 ? QStringLiteral("sizes, %1 of %2 films").arg(fmt::count(from), fmt::count(ids.size())) : q("sizes"));
        ask(q("/Items"), {{q("ids"), ids.mid(from, 100).join(QLatin1Char(','))}, {q("fields"), q("MediaSources")}, {q("enableImages"), q("false")}}, [this, ids, from](const QByteArray& body) {
            away<ItemPage>([body] { return parsePage(body); }, [this, ids, from](ItemPage p) {
                for (const jelly::Item& i : p.items) m_new->sizes.insert(jelly::plainId(i.id), i.size);
                sizes(ids, from + 100);
            });
        });
        return;
    }
    m_new->at = QDateTime::currentDateTimeUtc();
    m_all = m_new;
    m_new.reset();
    m_log.clear();
    m_reading = false;
    m_doing.clear();
    emit done();
}

// ---------------------------------------------------------------------------------------------------------------
// The place

StatsPlace::StatsPlace(P& c, Settings& s, JellyActions& a)
    : JellyPlace(c, s, a, q("jellyfin_statistics"), {{P::Sessions, 5}, {P::Config, 0}, {P::Plugins, 0}, {P::Info, 30}}), m_reader(c)
{
    // The row at the bottom of the page: it belongs to the whole page, as those of the other pages do.
    m_foot = new QFrame;
    m_foot->setObjectName(q("bottomBar"));
    auto* f = new QHBoxLayout(m_foot);
    f->setContentsMargins(14, 10, 14, 10);
    f->setSpacing(10);
    m_said = new ElideLabel;
    m_said->setObjectName(q("muted"));
    m_save = new QPushButton(q("Save as Table…"));
    m_save->setToolTip(q("Saves one of the lists as a file for a spreadsheet (CSV)."));
    m_again = new QPushButton(q("Read Again"));
    m_again->setObjectName(q("primary"));
    jellyparts::roomFor(m_again, {q("Read Again"), q("Stop")});
    f->addWidget(m_said, 1);
    f->addWidget(m_save);
    f->addWidget(m_again);
    m_foot->hide();
    connect(m_save, &QPushButton::clicked, this, &StatsPlace::saveMenu);
    connect(m_again, &QPushButton::clicked, this, [this] { m_reader.isReading() ? m_reader.stop() : m_reader.read(); });
    askFile = [this](const QString& name) {
        const QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        return QFileDialog::getSaveFileName(this, q("Save as Table"), QDir(folder.isEmpty() ? QDir::homePath() : folder).filePath(name), q("Tables (*.csv);;All Files (*)"), nullptr, filedialogs::options());
    };

    // Each card as high and as wide as its content wants to be, not in the large steps of the other places.
    DashGrid* g = m_board->grid();
    g->setFine(240, 760);
    g->setRowHeights(7.5 - DashGrid::kGap, 26 - DashGrid::kGap, 8);
    const QList<QPair<QString, QString>> times{{q("Last 4 Weeks"), q("4w")}, {q("Last 12 Weeks"), q("12w")}, {q("Last 12 Months"), q("12m")}};
    m_board->add(Kind{.id = q("watching"), .name = q("Watching Now"), .usual = QRect(0, 0, 120, 24), .least = QSize(70, 14), .fill = [this](QVBoxLayout* l) {
        m_watching = new jellyparts::Watching(m_c, nullptr, true);
        l->addWidget(dash::scrolled(m_watching), 1);
        connect(m_watching, &jellyparts::Watching::opened, &m_do, &JellyActions::openWanted);
    }, .tip = q("What is being played, for whom, and whether Jellyfin has to convert it."), .low = 24});
    m_board->add(Kind{.id = q("hours"), .name = q("Hours Watched"), .usual = QRect(0, 24, 120, 33), .least = QSize(70, 24), .fill = [this](QVBoxLayout* l) { makeHours(l); },
                      .tip = q("How long each user watched, for every day."), .low = 34, .beside = [this, times] { return beside(&m_hoursText, &m_hoursRange, q("The time that is shown"), times, HoursRange); }, .control = true});
    m_board->add(Kind{.id = q("what"), .name = q("Who Watched What"), .usual = QRect(0, 57, 120, 37), .least = QSize(70, 22), .fill = [this](QVBoxLayout* l) { makeWhat(l); },
                      .tip = q("Every film and episode that was watched, the latest first."), .low = 38, .beside = [this] { return beside(nullptr, &m_who, q("Whose"), {{q("Everyone"), QString()}}, WhoSeen); }, .control = true});
    m_board->add(Kind{.id = q("most"), .name = q("Most Watched"), .usual = QRect(120, 0, 120, 37), .least = QSize(70, 20), .fill = [this](QVBoxLayout* l) { makeMost(l); },
                      .tip = q("The films that were played most often, and the shows with the most episodes played."), .low = 36,
                      .beside = [this, times] { return beside(&m_mostNames, &m_mostRange, q("The time that is counted"), QList<QPair<QString, QString>>{{q("Since the Start"), q("start")}} + times, MostRange); }, .control = true});
    m_board->add(Kind{.id = q("never"), .name = q("Never Watched"), .usual = QRect(120, 37, 120, 40), .least = QSize(70, 22), .fill = [this](QVBoxLayout* l) { makeNever(l); },
                      .tip = q("The films that nobody has started yet, the largest first."), .low = 38,
                      .beside = [this] { return beside(&m_neverText, &m_neverAge, q("How long they are here"), {{q("Here for a Month"), q("1")}, {q("Here for 3 Months"), q("3")}, {q("Here for 6 Months"), q("6")}, {q("Here for a Year"), q("12")}, {q("All of Them"), q("0")}}, NeverAge); }, .control = true});
    m_board->add(Kind{.id = q("plugin"), .name = q("Not Known Without a Plugin"), .usual = QRect(120, 77, 120, 17), .least = QSize(70, 12), .fill = [this](QVBoxLayout* l) {
        m_plugin = jellyparts::text({}, "muted");
        auto* in = new QWidget;
        auto* v = new QVBoxLayout(in);
        v->setContentsMargins(0, 0, 0, 0);
        v->addWidget(m_plugin);
        v->addStretch(1);
        l->addWidget(dash::scrolled(in), 1);
    }, .tip = q("What Jellyfin alone doesn't write down."), .link = q("Show Plugin…"), .linked = [this] { emit placeWanted(q("plugins/") + kPlugin); }, .low = 15});
    start();

    connect(&m_reader, &StatsReader::changed, this, [this] {
        showFoot();
        if (!m_reader.all()) fillAll();                           // "Reading…", or why there is nothing
    });
    connect(&m_reader, &StatsReader::done, this, &StatsPlace::fillAll);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] { showKept(); });
    connect(&c, &P::stateChanged, this, [this] { if (m_c.state() == P::SignedOut) m_reader.stop(); });
    m_clock.setInterval(30 * 1000);
    connect(&m_clock, &QTimer::timeout, this, [this] { if (m_day != QDate::currentDate()) fillAll(); });   // "Today" is another day now
    m_clock.start();
    fillAll();
}

StatsPlace::~StatsPlace()
{
    m_reader.disconnect(this);
    delete m_foot;                                                // (it lies in the page, not in this place)
}

void StatsPlace::look()
{
    JellyPlace::look();
    if (m_c.state() != P::Ready || m_reader.isReading()) return;
    if (!m_reader.all() || m_reader.all()->at.secsTo(QDateTime::currentDateTimeUtc()) >= kFresh) m_reader.read();
}

void StatsPlace::refill()
{
    if (m_watching) m_watching->refresh();
    showKept();
    showPlugin();
    showFoot();
}

QString StatsPlace::kept(int which, const QString& usual) const
{
    const auto it = m_s.jellyfinSort.find(q("statistics"));
    const QString now = it == m_s.jellyfinSort.end() ? QString() : it->second.value(which);
    return now.isEmpty() ? usual : now;
}

void StatsPlace::keep(int which, const QString& value)
{
    QStringList& l = m_s.jellyfinSort[q("statistics")];
    while (l.size() <= which) l << QString();
    if (l.at(which) == value) return;
    l[which] = value;
    emit settingsChanged();
}

Range StatsPlace::range(int which) const { return rangeOf(kept(which, which == MostRange ? q("start") : q("4w"))); }

QWidget* StatsPlace::beside(Names** names, QComboBox** box, const QString& name, const QList<QPair<QString, QString>>& choices, int which)
{
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(4, 0, 8, 0);
    h->setSpacing(10);
    if (names) {
        *names = new Names(false);
        h->addWidget(*names, 1);
    } else {
        h->addStretch(1);
    }
    auto* b = new QComboBox;
    *box = b;
    b->setAccessibleName(name);
    b->setToolTip(name);
    b->setFixedHeight(28);
    b->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    for (const auto& [text, value] : choices) b->addItem(text, value);
    b->setCurrentIndex(qMax(0, b->findData(kept(which, which == NeverAge ? q("3") : which == MostRange ? q("start") : which == HoursRange ? q("4w") : QString()))));
    connect(b, &QComboBox::currentIndexChanged, this, [this, b, which] {
        keep(which, b->currentData().toString());
        if (which == HoursRange) fillHours();
        else if (which == WhoSeen) fillWhat();
        else if (which == MostRange) fillMost();
        else fillNever();
    });
    h->addWidget(b, 0, Qt::AlignVCenter);
    return w;
}

// ---- the cards ----

void StatsPlace::makeHours(QVBoxLayout* l)
{
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_hoursNames = new Names(true);
    m_keeps = jellyparts::text({}, "muted");
    m_keeps->setWordWrap(false);
    m_keepYear = new QToolButton;
    m_keepYear->setObjectName(q("link"));
    m_keepYear->setText(q("Keep a Year…"));
    m_keepYear->setCursor(Qt::PointingHandCursor);
    connect(m_keepYear, &QToolButton::clicked, this, [this] { keepLonger(); });
    m_keeps->setFixedHeight(kLine);
    m_keepYear->setFixedHeight(kLine);
    row->addWidget(m_hoursNames, 1, Qt::AlignTop);
    row->addWidget(m_keeps, 0, Qt::AlignTop);
    row->addWidget(m_keepYear, 0, Qt::AlignTop);
    l->addLayout(row);
    m_chart = new HoursChart;
    l->addWidget(m_chart, 1);
    showKept();
    fillHours();
}

void StatsPlace::openList(ListTable* t, std::function<QString(const QModelIndex&)> idOf)
{
    t->setTabKeyNavigation(false);
    t->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(t, &ListTable::columnsChanged, this, &JellyPlace::settingsChanged);
    connect(t, &QAbstractItemView::activated, this, [this, idOf](const QModelIndex& i) {
        const jelly::Item one = itemOf(idOf(i));
        if (one.id.isEmpty()) return void(emit said(q("It isn't on the server any more."), true));
        emit m_do.openWanted(one);
    });
    connect(t, &QWidget::customContextMenuRequested, this, [this, t, idOf](const QPoint& at) {
        const QModelIndex i = t->indexAt(at);
        if (!i.isValid()) return;
        QMenu* m = menuFor(itemOf(idOf(i)));
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(t->viewport()->mapToGlobal(at));
    });
}

void StatsPlace::makeWhat(QVBoxLayout* l)
{
    m_what = pagetable::table(this, {q("When"), q("Who"), q("What"), q("Ended")}, &m_whatRows);
    m_what->setObjectName(q("watched"));
    m_what->setAccessibleName(q("Who Watched What"));
    m_what->setItemDelegate(new backupparts::ToneCell(m_what));
    m_what->verticalHeader()->setDefaultSectionSize(29);
    m_what->setMinimumHeight(70);
    ListColumns c;
    c.key = q("jellyfin_watched");
    c.widths = {122, 58, 190, 108};
    c.fill = kWhat;
    c.fillMin = 130;
    c.sortColumn = kWhen;
    c.sortOrder = Qt::DescendingOrder;
    c.goFirst = {kEnded};
    m_what->setColumns(c, &m_s.listStates[c.key], &m_s.tablesKeepWidths);
    m_noWhat = new pagetable::EmptyText(m_what);
    openList(m_what, [](const QModelIndex& i) { return i.siblingAtColumn(0).data(pagetable::kIdRole).toString().section(QLatin1Char(' '), 0, 0); });
    l->addWidget(m_what, 1);
    fillWhat();
}

void StatsPlace::makeMost(QVBoxLayout* l)
{
    m_mostUnder = new Names(true);
    m_mostUnder->hide();
    l->addWidget(m_mostUnder);
    m_most = new TopBars;
    m_most->menuFor = [this](const QString& id, bool show) {
        jelly::Item i = itemOf(id);
        if (show) {
            i.id = id;
            i.type = q("Series");
            i.folder = true;
        }
        return menuFor(i);
    };
    connect(m_most, &TopBars::opened, this, [this](const QString& id, bool show) {
        jelly::Item i = itemOf(id);
        i.id = id;
        if (show) {
            i.type = q("Series");
            i.folder = true;
        }
        emit m_do.openWanted(i);
    });
    // The colors' names stand beside the title; where there is no room for them, under it.
    if (m_mostNames) connect(m_mostNames, &Names::fits, m_mostUnder, [this](bool on) { m_mostUnder->setVisible(!on); });
    l->addWidget(m_most, 1);
    fillMost();
}

void StatsPlace::makeNever(QVBoxLayout* l)
{
    m_never = pagetable::table(this, {q("Title"), q("Added"), q("Size")}, &m_neverRows);
    m_never->setObjectName(q("neverWatched"));
    m_never->setAccessibleName(q("Never Watched"));
    m_never->setItemDelegate(new backupparts::ToneCell(m_never));
    m_never->verticalHeader()->setDefaultSectionSize(33);
    m_never->setMinimumHeight(70);
    m_neverRows->setHeaderData(kSize, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    ListColumns c;
    c.key = q("jellyfin_never");
    c.widths = {220, 130, 90};
    c.fill = kTitle;
    c.fillMin = 150;
    c.sortColumn = kSize;
    c.sortOrder = Qt::DescendingOrder;
    c.goFirst = {kAdded};
    m_never->setColumns(c, &m_s.listStates[c.key], &m_s.tablesKeepWidths);
    m_noNever = new pagetable::EmptyText(m_never);
    openList(m_never, [](const QModelIndex& i) { return i.siblingAtColumn(0).data(pagetable::kIdRole).toString(); });
    l->addWidget(m_never, 1);
    fillNever();
}

QString StatsPlace::none(const QString& words) const
{
    if (m_reader.all()) return words;
    return m_reader.problem().isEmpty() || m_reader.isReading() ? q("Reading from Jellyfin…") : m_reader.problem();
}

void StatsPlace::fillAll()
{
    m_day = QDate::currentDate();
    m_lanes = m_reader.all() ? lanes(*m_reader.all()) : Lanes();
    fillHours();
    fillWhat();
    fillMost();
    fillNever();
    showKept();
    showPlugin();
    showFoot();
}

namespace {
// The users as a legend; one alone needs none. times: what stands beside each name.
QList<Names::Name> legend(const Lanes& l, const std::function<QString(int)>& value = {})
{
    QList<Names::Name> names;
    if (l.lanes.size() < 2) return names;
    for (qsizetype i = 0; i < l.lanes.size(); ++i) {
        const QString v = value ? value(int(i)) : QString();
        if (value && v.isEmpty()) continue;
        names << Names::Name{l.others && i == l.lanes.size() - 1 ? kColors : int(i), l.lanes.at(i).name, v};
    }
    return names;
}
}  // namespace

void StatsPlace::fillHours()
{
    const Range r = range(HoursRange);
    m_board->grid()->setTitle(q("hours"), r == Months12 ? q("Hours per Month") : q("Hours per Week"));
    if (!m_chart) return;
    const All* all = m_reader.all().get();
    const Chart c = all ? chart(all->viewings, m_lanes, r, m_day, zone(), all->since.isValid() ? all->since.toTimeZone(zone()).date() : QDate()) : chart({}, m_lanes, r, m_day, zone(), {});
    if (m_hoursText) m_hoursText->set(c.all > 0 ? QList<Names::Name>{{-1, m_lanes.lanes.size() > 1 ? QStringLiteral("%1 together").arg(hoursLong(c.all)) : hoursLong(c.all)}} : QList<Names::Name>());
    m_hoursNames->set(legend(m_lanes, [&c](int i) { return c.each.value(i) > 0 ? hours(c.each.at(i)) : QString(); }));
    m_chart->set(c, m_lanes, r, m_day, c.all > 0 ? QString() : none(QStringLiteral("Nobody watched anything %1.").arg(inTime(r))));
}

void StatsPlace::fillWhat()
{
    if (!m_what) return;
    const All* all = m_reader.all().get();
    QString who = kept(WhoSeen, {});
    // Whose viewings there are: the drop-down is only there when there is a choice.
    QList<QPair<QString, QString>> people;
    if (all) {
        QSet<QString> had;
        for (const Viewing& v : all->viewings) {
            if (had.contains(v.user)) continue;
            had.insert(v.user);
            people << qMakePair(whoOf(*all, v), v.user);
        }
        std::sort(people.begin(), people.end(), [all](const auto& a, const auto& b) {   // in the colors' order
            if ((a.second == all->me) != (b.second == all->me)) return a.second == all->me;
            return QString::localeAwareCompare(a.first, b.first) < 0;
        });
        if (!had.contains(who)) who.clear();
    }
    if (m_who) {
        const QSignalBlocker quiet(m_who);
        m_who->clear();
        m_who->addItem(q("Everyone"), QString());
        for (const auto& [name, id] : std::as_const(people)) m_who->addItem(name, id);
        m_who->setCurrentIndex(qMax(0, m_who->findData(who)));
        m_who->setVisible(people.size() > 1);
    }
    QList<QList<QStandardItem*>> rows;
    const QDateTime now = QDateTime::currentDateTime();
    const QTimeZone here = zone();
    if (all)
        for (const Viewing& v : all->viewings) {
            if (v.running || (!who.isEmpty() && v.user != who)) continue;
            auto* when = pagetable::cell(whenText(v.from, now, here), v.from);
            when->setData(QStringLiteral("%1 %2 %3").arg(v.item, v.user).arg(v.from.toMSecsSinceEpoch()), pagetable::kIdRole);
            when->setData(q("muted"), pagetable::kToneRole);
            auto* whose = pagetable::cell(whoOf(*all, v));
            auto* what = pagetable::cell(nameOf(*all, v));
            auto* ended = pagetable::cell(v.end == Finished ? q("Finished") : v.end == Left ? QStringLiteral("Left at %1").arg(jelly::clock(v.at)) : q("Not Known"));
            ended->setData(v.end == Finished ? q("ok") : q("muted"), pagetable::kToneRole);
            const auto i = all->items.constFind(v.item);
            QStringList tip;
            if (i != all->items.constEnd()) tip << (i->series.isEmpty() ? i->name : jelly::fullName(*i));
            else tip << QStringLiteral("%1 isn't on the server any more.").arg(nameOf(*all, v));
            tip << (v.to.isValid() ? QStringLiteral("%1, watched for %2").arg(whenText(v.from, now, here), hoursLong(v.ms())) : QStringLiteral("%1, and Jellyfin has no end written down").arg(whenText(v.from, now, here)));
            if (!v.device.isEmpty()) tip << QStringLiteral("On %1").arg(v.device);
            if (v.end == NotKnown) tip << q("How it ended isn't known: Jellyfin keeps that only for the last time a user played it.");
            if (i != all->items.constEnd() && !i->path.isEmpty()) tip << i->path;
            const QList<QStandardItem*> row{when, whose, what, ended};
            for (QStandardItem* it : row) it->setToolTip(tip.join(QLatin1Char('\n')));
            rows << row;
        }
    const bool empty = rows.isEmpty();
    pagetable::refill(m_what, m_whatRows, rows);
    m_noWhat->show(none(q("Nobody watched anything in the time that Jellyfin remembers.")), empty);
}

void StatsPlace::fillMost()
{
    if (!m_most) return;
    const All* all = m_reader.all().get();
    const Range r = range(MostRange);
    const Most m = all ? most(*all, m_lanes, r, m_day, zone()) : Most();
    const QList<Names::Name> names = legend(m_lanes);
    m_mostUnder->set(names);
    if (m_mostNames) m_mostNames->set(names);
    m_mostUnder->setVisible(!names.isEmpty() && m_mostNames && !m_mostNames->fitsHere());
    m_most->set(m, m_lanes, all ? QString() : none({}));
}

void StatsPlace::fillNever()
{
    if (!m_never) return;
    const All* all = m_reader.all().get();
    const int months = kept(NeverAge, q("3")).toInt();
    const QStringList l = all ? never(*all, months, m_day, zone()) : QStringList();
    qint64 size = 0;
    QList<QList<QStandardItem*>> rows;
    for (const QString& id : l) {
        const jelly::Item i = all->items.value(id);
        const qint64 bytes = all->sizes.value(id);
        size += bytes;
        const QDate added = i.added.toTimeZone(zone()).date();
        auto* name = pagetable::cell(title(i));
        name->setData(id, pagetable::kIdRole);
        auto* since = pagetable::cell(i.added.isValid() ? dayText(added, m_day, true) : QString(), i.added.isValid() ? i.added : QDateTime(QDate(1970, 1, 1), QTime(0, 0)));
        since->setData(q("muted"), pagetable::kToneRole);
        auto* much = pagetable::cell(bytes > 0 ? fmt::size(bytes) : QString(), bytes);
        much->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        const QList<QStandardItem*> row{name, since, much};
        for (QStandardItem* it : row) it->setToolTip(i.path.isEmpty() ? title(i) : title(i) + QLatin1Char('\n') + i.path);
        rows << row;
    }
    if (m_neverText) m_neverText->set(l.isEmpty() ? QList<Names::Name>() : QList<Names::Name>{{-1, QStringLiteral("%1, %2").arg(fmt::countOf(l.size(), q("film"), q("films")), fmt::size(size))}});
    pagetable::refill(m_never, m_neverRows, rows);
    const QString time = months == 1 ? q("a month") : months == 12 ? q("a year") : QStringLiteral("%1 months").arg(months);
    m_noNever->show(none(all && all->films.isEmpty() ? q("There are no films on the server.") : months > 0 ? QStringLiteral("No film has been here for %1 without anybody starting it.").arg(time) : q("Every film was started at least once.")), l.isEmpty());
}

// ---- how far back Jellyfin remembers ----

int StatsPlace::keptDays() const
{
    if (!m_c.has(P::Config)) return -1;
    const QJsonValue v = m_c.settingsOf(P::Config).value(q("ActivityLogRetentionDays"));
    return v.isDouble() ? v.toInt() : 0;                          // (nothing stands for ever)
}

QString StatsPlace::readOnly() const
{
    return m_do.readOnly();
}

void StatsPlace::showKept()
{
    if (!m_keeps) return;
    const int days = keptDays();
    const bool offer = days > 0 && days < 365;
    m_keeps->setText(offer ? QStringLiteral("Jellyfin keeps %1.").arg(fmt::countOf(days, q("day"), q("days"))) : QString());
    m_keeps->setVisible(offer);
    m_keepYear->setVisible(offer);
    jellyparts::may(m_keepYear, readOnly(), q("Lets this page look back a whole year. It asks first."));
}

AskDialog* StatsPlace::keepLonger()
{
    const int days = keptDays();
    if (days <= 0 || days >= 365 || !readOnly().isEmpty()) return nullptr;
    AskDialog* d = ask(q("Keep a Year of Activity"), q("Keep a Year"));
    d->say(QStringLiteral("Jellyfin deletes what is older than %1 from its activity. This page can only look back as far as that. What was deleted already doesn't come back.").arg(fmt::countOf(days, q("day"), q("days"))));
    auto* change = new QLabel(QStringLiteral("%1  →  %2").arg(fmt::countOf(days, q("Day"), q("Days")), q("1 Year")));
    change->setObjectName(q("value"));
    d->form()->addRow(q("Keep the Activity For"), change);
    d->say(QStringLiteral("Only this one setting of the server is changed (ActivityLogRetentionDays, from %1 to 365), everything else stays as it is. It is also under Settings, in the menu at the left.").arg(days), true);
    d->setWork([this](P::Done done) {
        m_c.changeSettings(P::Config, [](QJsonObject& o) {
            const QJsonValue v = o.value(q("ActivityLogRetentionDays"));
            if (v.isDouble() && v.toInt() < 365) o[q("ActivityLogRetentionDays")] = 365;   // (not when somebody has chosen longer meanwhile)
        }, [self = QPointer<StatsPlace>(this), done](bool ok, const QString& why) {
            done(ok, why);
            if (self && ok) emit self->said(q("Jellyfin keeps its activity for a year from now on."), false);
        });
    });
    d->open();
    return d;
}

void StatsPlace::showPlugin()
{
    if (!m_plugin) return;
    bool there = false;
    for (const jelly::Plugin& p : m_c.plugins()) there = there || (p.name == kPlugin && p.status != QLatin1String("Deleted"));
    const int days = keptDays();
    const QString before = days > 0 ? QStringLiteral(" And single viewings from more than %1 ago: of those Jellyfin only knows how often and when last.").arg(days == 365 ? q("a year") : fmt::countOf(days, q("day"), q("days"))) : QString();
    m_plugin->setText(there ? q("Exact minutes: a pause counts as watched here.") + before + q(" The plugin Playback Reporting is installed and writes both down, but Packrat doesn't read it yet.")
                            : q("Exact minutes: a pause counts as watched here.") + before + (before.isEmpty() ? q(" The plugin Playback Reporting writes them down, from the day it is installed.") : q(" The plugin Playback Reporting writes both down, from the day it is installed.")));
}

// ---- the row at the bottom ----

void StatsPlace::showFoot()
{
    const All* all = m_reader.all().get();
    QString t;
    if (all) {
        const QDateTime at = all->at.toLocalTime();
        const qint64 ago = at.date().daysTo(QDate::currentDate());
        const QString day = ago == 0 ? q("today") : ago == 1 ? q("yesterday") : QStringLiteral("on ") + dayText(at.date(), QDate::currentDate());
        t = QStringLiteral("Read from Jellyfin %1 at %2.").arg(day, QLocale::system().toString(at.time(), QLocale::ShortFormat));
        bool playing = false;
        for (const jelly::Session& s : m_c.sessions()) playing = playing || s.on;
        if (playing) t += q(" What is playing now counts when it ends.");
    }
    if (m_reader.isReading()) t = QStringLiteral("Reading from Jellyfin: %1…").arg(m_reader.doing());
    else if (!m_reader.problem().isEmpty()) t = (all ? t + QLatin1Char(' ') : QString()) + QStringLiteral("It couldn't be read%1: %2").arg(all ? q(" again") : QString(), m_reader.problem());
    else if (!all) t = q("Nothing was read yet.");
    m_said->setText(t);
    m_said->setToolTip(t);
    m_again->setText(m_reader.isReading() ? q("Stop") : q("Read Again"));
    m_again->setToolTip(m_reader.isReading() ? q("Stops reading. What was read before stays.") : q("Asks Jellyfin for all of it again."));
    jellyparts::may(m_save, all ? QString() : q("There is nothing to save yet."), q("Saves one of the lists as a file for a spreadsheet (CSV)."));
}

QChar StatsPlace::separator()
{
#ifdef Q_OS_WIN
    wchar_t s[8] = {};
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SLIST, s, 8) > 1 && s[0] && s[0] != L' ') return QChar(s[0]);
#endif
    return QLocale::system().decimalPoint() == QLatin1String(",") ? QLatin1Char(';') : QLatin1Char(',');
}

void StatsPlace::saveMenu()
{
    if (!m_reader.all()) return;
    auto* m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    const QString day = QDate::currentDate().toString(Qt::ISODate);
    const auto put = [&](const QString& name, Table t) {
        m->addAction(name + QStringLiteral("…"), this, [this, name, day, t] {
            const QString file = askFile(QStringLiteral("%1 %2.csv").arg(name, day));
            if (!file.isEmpty()) save(t, file);
        });
    };
    put(q("Who Watched What"), WhatTable);
    put(range(HoursRange) == Months12 ? q("Hours per Month") : range(HoursRange) == Weeks12 ? q("Hours per Week") : q("Hours per Day"), HoursTable);
    put(q("Most Watched"), MostTable);
    put(q("Never Watched"), NeverTable);
    m->popup(m_save->mapToGlobal(QPoint(0, -m->sizeHint().height() - 4)));
}

bool StatsPlace::save(Table t, const QString& file)
{
    const All* all = m_reader.all().get();
    if (!all) return false;
    QList<QStringList> rows;
    if (t == WhatTable) rows = viewingTable(*all, zone(), kept(WhoSeen, {}));
    else if (t == HoursTable) rows = hoursTable(chart(all->viewings, m_lanes, range(HoursRange), m_day, zone(), all->since.isValid() ? all->since.toTimeZone(zone()).date() : QDate()), m_lanes);
    else if (t == MostTable) rows = mostTable(most(*all, m_lanes, range(MostRange), m_day, zone()), m_lanes);
    else rows = neverTable(*all, never(*all, kept(NeverAge, q("3")).toInt(), m_day, zone()), zone());
    QSaveFile f(file);
    const QByteArray text = csv(rows, separator());
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) {
        emit said(QStringLiteral("It couldn't be saved: %1").arg(f.errorString()), true);
        return false;
    }
    emit said(QStringLiteral("Saved %1 with %2.").arg(QDir::toNativeSeparators(file).section(QDir::separator(), -1), fmt::countOf(rows.size() - 1, q("line"), q("lines"))), false);
    return true;
}

// ---- one film ----

jelly::Item StatsPlace::itemOf(const QString& id) const { return m_reader.all() ? m_reader.all()->items.value(id) : jelly::Item(); }

QMenu* StatsPlace::menuFor(const jelly::Item& i)
{
    auto* m = new QMenu(this);
    const QString gone = i.id.isEmpty() ? q("It isn't on the server any more.") : QString();
    jellyparts::add(m, q("&Open"), gone, [this, i] { emit m_do.openWanted(i); }, q("Its page here."));
    jellyparts::add(m, q("Show in F&iles"), gone, [this, i] { m_do.showInFiles(i); }, q("Opens its folder on the Files page."));
    m->addSeparator();
    jellyparts::add(m, q("Open in &Browser"), gone, [this, i] { m_do.openInBrowser(i.id); }, q("Its page in Jellyfin itself."));
    return m;
}
