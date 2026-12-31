#include "BackupParts.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "PageTable.h"
#include "Themes.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFontInfo>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionButton>

#include <algorithm>

using namespace core::backup;

namespace backupparts {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

QColor themed(const char* key, const QWidget* w, QPalette::ColorRole role)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QLatin1String(key))) : w->palette().color(role);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------

HeadText::HeadText()
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void HeadText::setText(const QString& text)
{
    if (text == m_text) return;
    m_text = text;
    setAccessibleName(text);
    setToolTip(text);
    update();
}

void HeadText::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(rect(), int(Qt::AlignLeft | Qt::AlignVCenter), fontMetrics().elidedText(m_text, Qt::ElideRight, width()));
}

// ---------------------------------------------------------------------------------------------------------------

PartRow::PartRow(const QString& name) : QCheckBox(name)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
}

void PartRow::setUnder(const QString& under, bool look)
{
    if (under == m_under && look == m_look) return;
    m_under = under;
    m_look = look;
    setAccessibleDescription(under);
    update();
}

QFont PartRow::small() const
{
    QFont f = font();
    if (f.pointSizeF() > 0) f.setPointSizeF(f.pointSizeF() * 0.92);
    return f;
}

QSize PartRow::sizeHint() const
{
    return {260, QFontMetrics(font()).height() + QFontMetrics(small()).height() + 8};
}

void PartRow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    QStyleOptionButton o;
    initStyleOption(&o);
    const QSize box(style()->pixelMetric(QStyle::PM_IndicatorWidth, &o, this), style()->pixelMetric(QStyle::PM_IndicatorHeight, &o, this));
    QStyleOptionButton mark(o);
    mark.rect = QRect(QPoint(1, (height() - box.height()) / 2), box);
    style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &mark, &p, this);
    const int left = mark.rect.right() + 12, room = width() - left - 2;
    const QFontMetrics fm(font()), sm(small());
    const int top = (height() - fm.height() - sm.height()) / 2;
    const QPalette::ColorGroup group = isEnabled() ? QPalette::Active : QPalette::Disabled;
    QColor ink = palette().color(group, QPalette::WindowText), quiet = m_look ? dash::tone(palette(), q("warn")) : palette().color(QPalette::Active, QPalette::PlaceholderText);    // (the reason is read when it is grey)
    p.setPen(ink);
    p.setFont(font());
    const QString name = fm.elidedText(text(), Qt::ElideRight, room);
    p.drawText(QRect(left, top, room, fm.height()), int(Qt::AlignLeft | Qt::AlignVCenter), name);
    if (hasFocus() && (o.state & QStyle::State_KeyboardFocusChange)) {   // reached with the Tab key
        p.setPen(QPen(themed("accent", this, QPalette::Highlight), 1));
        p.setRenderHint(QPainter::Antialiasing);
        p.drawRoundedRect(QRectF(left - 5, top - 1, qMin(room, qMax(fm.horizontalAdvance(name), sm.horizontalAdvance(m_under))) + 9, height() - 2 * top + 2).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    }
    p.setPen(quiet);
    p.setFont(small());
    p.drawText(QRect(left, top + fm.height(), room, sm.height()), int(Qt::AlignLeft | Qt::AlignVCenter), sm.elidedText(m_under, Qt::ElideRight, room));
}

// ---------------------------------------------------------------------------------------------------------------

void ToneCell::paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    const QString tone = i.data(pagetable::kToneRole).toString(), icon = i.data(pagetable::kStateRole).toString();
    if (icon.isEmpty() && tone.isEmpty()) return HoverDelegate::paintCell(p, o, i);
    QStyleOptionViewItem opt(o);
    initStyleOption(&opt, i);
    const QColor ink = onChosen(dash::tone(o.palette, tone), o.state & QStyle::State_Selected);
    if (icon.isEmpty()) {
        for (const QPalette::ColorRole role : {QPalette::Text, QPalette::HighlightedText})
            for (const QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive}) opt.palette.setColor(g, role, ink);
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        return;
    }
    opt.text.clear();
    o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
    icons::paint(p, icon, QRectF(o.rect.left() + 10, o.rect.center().y() - 7, 15, 15), ink);
}

QString iconOf(State s)
{
    return s == State::New ? q("plus") : s == State::Gone ? q("minus") : s == State::Changed ? q("rename") : s == State::Unknown ? q("lock") : q("check");
}
QString toneOf(State s)
{
    return s == State::New ? q("ok") : s == State::Gone ? q("err") : s == State::Changed ? q("warn") : q("muted");
}
QString wordOf(State s)
{
    return s == State::New ? q("New Since") : s == State::Gone ? q("Gone Since") : s == State::Changed ? q("Changed") : s == State::Unknown ? q("Can't Be Read") : q("The Same");
}

// ---------------------------------------------------------------------------------------------------------------

LinesView::LinesView(QWidget* parent) : QAbstractScrollArea(parent)
{
    setObjectName(q("changedLines"));                     // (its frame: Themes.cpp)
    setAccessibleName(q("What Differs"));
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setAutoFillBackground(false);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_mono = QFont(q("Cascadia Mono"));
    if (!QFontInfo(m_mono).fixedPitch()) m_mono = QFont(q("Consolas"));
    m_mono.setStyleHint(QFont::Monospace);
    measure();
}

void LinesView::show(const QString& title, const Lines& lines)
{
    m_title = title;
    m_say.clear();
    m_lines = lines.lines;
    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);
    measure();
}

void LinesView::say(const QString& title, const QString& text)
{
    m_title = title;
    m_say = text;
    m_lines.clear();
    measure();
}

QString LinesView::asText() const
{
    QStringList l;
    for (const Line& one : m_lines) l << (one.kind == Line::Gap ? q("…") : (one.kind == Line::Then ? q("- ") : one.kind == Line::Now ? q("+ ") : q("  ")) + one.text);
    return l.join(QLatin1Char('\n'));
}

int LinesView::rowHeight() const { return QFontMetrics(m_mono).height() + 4; }
int LinesView::headHeight() const { return fontMetrics().height() + 18; }
int LinesView::footHeight() const { return m_lines.isEmpty() ? 0 : fontMetrics().height() + 22; }

void LinesView::measure()
{
    m_mono.setPointSizeF(qMax(8.0, font().pointSizeF() - 0.5));
    const QFontMetrics fm(m_mono);
    m_widest = 0;
    int most = 0;
    for (const Line& l : std::as_const(m_lines)) {
        m_widest = qMax(m_widest, fm.horizontalAdvance(l.text));
        most = qMax(most, l.number);
    }
    m_digits = qMax(2, int(QString::number(most).size()));
    const int left = 12 + fm.horizontalAdvance(QLatin1Char('0')) * m_digits + 34;
    const int room = viewport()->height() - headHeight() - footHeight(), all = int(m_lines.size()) * rowHeight();
    verticalScrollBar()->setRange(0, qMax(0, all - room));
    verticalScrollBar()->setPageStep(qMax(1, room));
    verticalScrollBar()->setSingleStep(rowHeight());
    horizontalScrollBar()->setRange(0, qMax(0, left + m_widest + 12 - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    horizontalScrollBar()->setSingleStep(24);
    viewport()->update();
}

void LinesView::resizeEvent(QResizeEvent* e)
{
    QAbstractScrollArea::resizeEvent(e);
    measure();
}

void LinesView::changeEvent(QEvent* e)
{
    QAbstractScrollArea::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) measure();
}

void LinesView::paintEvent(QPaintEvent*)
{
    QPainter p(viewport());
    const QColor text = themed("text", this, QPalette::Text), quiet = themed("muted", this, QPalette::PlaceholderText);
    const int w = viewport()->width(), h = viewport()->height(), head = headHeight(), foot = footHeight(), row = rowHeight();
    p.setFont(font());
    p.setPen(quiet);
    if (!m_title.isEmpty()) p.drawText(QRect(12, 8, w - 24, head - 10), int(Qt::AlignLeft | Qt::AlignVCenter), fontMetrics().elidedText(m_title, Qt::ElideMiddle, w - 24));
    if (m_lines.isEmpty()) {
        const int most = qMin(w - 40, 460);
        p.drawText(QRect((w - most) / 2, head, most, h - head - 12), int(Qt::AlignCenter | Qt::TextWordWrap), m_say);
        return;
    }
    const QFontMetrics fm(m_mono);
    const int digit = fm.horizontalAdvance(QLatin1Char('0')), across = horizontalScrollBar()->value(), down = verticalScrollBar()->value();
    p.save();
    p.setClipRect(QRect(0, head, w, h - head - foot));
    p.setFont(m_mono);
    for (int i = qMax(0, down / row); i < int(m_lines.size()); ++i) {
        const int y = head + i * row - down;
        if (y > h - foot) break;
        const Line& l = m_lines.at(i);
        const bool then = l.kind == Line::Then, now = l.kind == Line::Now;
        if (then || now) p.fillRect(QRect(0, y, w, row), then ? themed("err_bg", this, QPalette::Midlight) : themed("ok_bg", this, QPalette::Midlight));
        const QColor ink = then ? themed("err", this, QPalette::Text) : now ? themed("ok", this, QPalette::Text) : text;
        if (l.kind == Line::Gap) {
            p.setPen(quiet);
            p.drawText(QRect(12 - across, y, digit * m_digits, row), int(Qt::AlignRight | Qt::AlignVCenter), q("⋮"));
            continue;
        }
        p.setPen(quiet);
        p.drawText(QRect(12 - across, y, digit * m_digits, row), int(Qt::AlignRight | Qt::AlignVCenter), QString::number(l.number));
        p.setPen(ink);
        if (then || now) p.drawText(QRect(12 + digit * m_digits + 12 - across, y, digit + 4, row), int(Qt::AlignLeft | Qt::AlignVCenter), then ? q("−") : q("+"));
        p.drawText(QRect(12 + digit * m_digits + 34 - across, y, m_widest + 8, row), int(Qt::AlignLeft | Qt::AlignVCenter), l.text);
    }
    p.restore();
    // The legend
    p.setRenderHint(QPainter::Antialiasing);
    int x = 12;
    for (const bool then : {true, false}) {
        const QString word = then ? q("In the Backup") : q("On the Server Now");
        QFont f = font();
        f.setPointSizeF(qMax(7.5, f.pointSizeF() * 0.92));
        const QFontMetrics sm(f);
        const QRectF pill(x, h - foot + (foot - sm.height() - 4) / 2.0, sm.horizontalAdvance(word) + 12, sm.height() + 4);
        if (pill.right() > w - 4) break;
        p.setPen(Qt::NoPen);
        p.setBrush(then ? themed("err_bg", this, QPalette::Midlight) : themed("ok_bg", this, QPalette::Midlight));
        p.drawRoundedRect(pill, 4, 4);
        p.setFont(f);
        p.setPen(then ? themed("err", this, QPalette::Text) : themed("ok", this, QPalette::Text));
        p.drawText(pill, Qt::AlignCenter, word);
        x = int(pill.right()) + 7;
    }
}

void LinesView::keyPressEvent(QKeyEvent* e)
{
    if (e->matches(QKeySequence::Copy) && !m_lines.isEmpty()) return QApplication::clipboard()->setText(asText());
    QScrollBar *v = verticalScrollBar(), *x = horizontalScrollBar();
    switch (e->key()) {
    case Qt::Key_Down: return v->triggerAction(QAbstractSlider::SliderSingleStepAdd);
    case Qt::Key_Up: return v->triggerAction(QAbstractSlider::SliderSingleStepSub);
    case Qt::Key_PageDown: return v->triggerAction(QAbstractSlider::SliderPageStepAdd);
    case Qt::Key_PageUp: return v->triggerAction(QAbstractSlider::SliderPageStepSub);
    case Qt::Key_Home: return v->setValue(0);
    case Qt::Key_End: return v->setValue(v->maximum());
    case Qt::Key_Right: return x->triggerAction(QAbstractSlider::SliderSingleStepAdd);
    case Qt::Key_Left: return x->triggerAction(QAbstractSlider::SliderSingleStepSub);
    default: QAbstractScrollArea::keyPressEvent(e);
    }
}

void LinesView::contextMenuEvent(QContextMenuEvent* e)
{
    if (m_lines.isEmpty()) return;
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->add(q("copy"), q("Copy These Lines"), [this] { QApplication::clipboard()->setText(asText()); }, QKeySequence::Copy);
    m->popup(e->globalPos());
}

}  // namespace backupparts
