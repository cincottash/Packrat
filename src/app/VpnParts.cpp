#include "VpnParts.h"

#include "DashParts.h"
#include "Fields.h"
#include "FileIcons.h"
#include "TerminalScreen.h"
#include "MenuHelp.h"
#include "core/Format.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

using core::vpn::Phase;
using core::vpn::Place;

namespace vpnparts {

namespace {

// A color over another one, both without transparency.
QColor mix(const QColor& over, const QColor& under, double share)
{
    const auto one = [share](int a, int b) { return int(a * share + b * (1 - share) + 0.5); };
    return QColor(one(over.red(), under.red()), one(over.green(), under.green()), one(over.blue(), under.blue()));
}

// What is written on the accent color.
QColor onAccent(const QPalette& pal) { return pal.color(QPalette::HighlightedText); }

// What can be read on this color: a dark or a white ink.
QColor inkOn(const QColor& c)
{
    const auto part = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    const double bright = 0.2126 * part(c.redF()) + 0.7152 * part(c.greenF()) + 0.0722 * part(c.blueF());
    return bright > 0.2 ? QColor(0x0c, 0x12, 0x1a) : QColor(Qt::white);
}

QFont sized(QFont f, double points, int weight = QFont::Normal)
{
    f.setPointSizeF(points);
    f.setWeight(QFont::Weight(weight));
    return f;
}

double pointsOf(const QWidget* w) { return w->font().pointSizeF() > 0 ? w->font().pointSizeF() : 10; }

// The keyboard is here, and is used: after a click on a tab its first control has the focus too, and nobody asked for a ring.
bool reached(const QWidget* w) { return w->hasFocus() && w->window()->testAttribute(Qt::WA_KeyboardFocusChange); }

void ring(QPainter& p, const QWidget* w, const QRectF& r, double radius)
{
    p.setPen(QPen(w->palette().color(QPalette::Highlight), 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, radius, radius);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Flags

// Flags with a dozen thin stripes turn pink as small as they are here: these few are drawn, with fewer and whole stripes.
static QPixmap striped(const QString& code, int height, qreal dpr)
{
    struct Look {
        QColor stripe, corner, sign;
    };
    static const QHash<QString, Look> all = {{QStringLiteral("us"), {QColor(0xb2, 0x22, 0x34), QColor(0x3c, 0x3b, 0x6e), QColor(Qt::white)}},
                                             {QStringLiteral("lr"), {QColor(0xbf, 0x0a, 0x30), QColor(0x00, 0x28, 0x68), QColor(Qt::white)}},
                                             {QStringLiteral("my"), {QColor(0xcc, 0x00, 0x01), QColor(0x01, 0x00, 0x66), QColor(0xff, 0xcc, 0x00)}}};
    const auto it = all.constFind(code);
    if (it == all.cend() || height * dpr > 40) return {};
    const int stripes = 7, one = qMax(1, qRound(height * dpr / stripes)), high = one * stripes, wide = qRound(high * 1.5);
    QPixmap out(wide, high);
    out.fill(Qt::white);
    QPainter p(&out);
    for (int i = 0; i < stripes; i += 2) p.fillRect(0, i * one, wide, one, it->stripe);
    const QRect corner(0, 0, qRound(wide * 0.42), one * 4);
    p.fillRect(corner, it->corner);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(it->sign);
    if (code == QLatin1String("us")) {
        const double r = qMax(0.55, one * 0.28);
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x) p.drawEllipse(QPointF(corner.width() * (x + 0.5) / 3, corner.height() * (y + 0.5) / 3), r, r);
    } else {
        p.drawEllipse(QRectF(corner).center(), one * 1.1, one * 1.1);
    }
    return out;
}

QPixmap flag(const QString& code, int height, qreal dpr)
{
    // The order they have in resources/flags.png: 16 in a row, each in a cell of 54 x 36.
    static const QStringList order = QStringLiteral(
        "ad ae af al am ao ar at au az ba bb bd be bf bg bh bj bm bn bo br bs bt bw by bz ca cd cg ch ci cl cm cn co cr cu cv cy cz de dj dk dm do dz ec "
        "ee eg es et fi fj fr ga gb gd ge gf gg gh gi gl gm gn gp gr gt gu gy hk hn hr ht hu id ie il im in iq ir is it je jm jo jp ke kg kh km kr kw ky kz la "
        "lb lc li lk lr ls lt lu lv ly ma mc md me mg mk ml mm mn mo mr mt mu mv mw mx my mz na ne ng ni nl no np nz om pa pe pg ph pk pl pr ps pt py qa ro "
        "rs ru rw sa sc sd se sg si sk sl sm sn so sr sv sy sz td tg th tj tm tn tr tt tw tz ua ug us uy uz va ve vn xk ye za zm zw").split(QLatin1Char(' '));
    static const QImage sheet = QImage(QStringLiteral(":/flags.png")).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    static QHash<QString, QPixmap> kept;
    const int at = int(order.indexOf(code == QLatin1String("uk") ? QStringLiteral("gb") : code));
    if (at < 0 || sheet.isNull() || height <= 0) return {};
    const QString key = QStringLiteral("%1|%2|%3").arg(code).arg(height).arg(dpr);
    if (const auto it = kept.constFind(key); it != kept.cend()) return *it;
    const QImage cell = sheet.copy(at % 16 * 54, at / 16 * 36, 54, 36);
    // Without the empty edges around it (Switzerland's is a square).
    QRect whole;
    for (int y = 0; y < cell.height(); ++y)
        for (int x = 0; x < cell.width(); ++x)
            if (qAlpha(cell.pixel(x, y)) > 40) whole |= QRect(x, y, 1, 1);
    if (whole.isEmpty()) return {};
    const QSize room(qRound(height * 1.5 * dpr), qRound(height * dpr));
    const QPixmap drawn = striped(code, height, dpr);
    const QImage small = drawn.isNull() ? cell.copy(whole).scaled(room, Qt::KeepAspectRatio, Qt::SmoothTransformation) : drawn.toImage();
    QPixmap out(small.size());
    out.fill(Qt::transparent);
    {
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath round;
        round.addRoundedRect(QRectF(out.rect()), 2 * dpr, 2 * dpr);
        p.setClipPath(round);
        p.drawImage(0, 0, small);
        p.setClipping(false);
        p.setPen(QPen(QColor(128, 128, 128, 110), dpr));    // a white one on a white page can be seen
        p.drawRoundedRect(QRectF(out.rect()).adjusted(dpr / 2, dpr / 2, -dpr / 2, -dpr / 2), 2 * dpr, 2 * dpr);
    }
    out.setDevicePixelRatio(dpr);
    kept.insert(key, out);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Switch

Switch::Switch(QWidget* parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setFixedSize(sizeHint());
    setAttribute(Qt::WA_Hover);
}

void Switch::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    const bool on = isChecked();
    if (!isEnabled()) p.setOpacity(0.45);
    p.setPen(Qt::NoPen);
    p.setBrush(on ? palette().color(QPalette::Highlight) : dash::thin(palette(), underMouse() ? 0.34 : 0.26));
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    const double d = r.height() - 5;
    // (white in the light themes too: a dark knob looked like a hole)
    const bool light = palette().color(QPalette::Window).lightness() > 140;
    p.setBrush(on ? onAccent(palette()) : light ? QColor(Qt::white) : palette().color(QPalette::WindowText));
    p.drawEllipse(QRectF(on ? r.right() - d - 2.5 : r.left() + 2.5, r.top() + 2.5, d, d));
    if (reached(this)) ring(p, this, QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), height() / 2.0);
}

SwitchLine::SwitchLine(const QString& title, const QString& note, QWidget* parent) : QWidget(parent)
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 12, 0);                  // (the card's corner is there)
    h->setSpacing(12);
    auto* v = new QVBoxLayout;
    v->setSpacing(1);
    m_title = new QLabel(title);
    m_title->setMinimumWidth(40);
    m_note = new QLabel(note);
    m_note->setObjectName(QStringLiteral("muted"));
    m_note->setWordWrap(true);
    m_note->setVisible(!note.isEmpty());
    m_usual = note;
    v->addStretch(1);
    v->addWidget(m_title);
    v->addWidget(m_note);
    v->addStretch(1);
    h->addLayout(v, 1);
    m_switch = new Switch;
    m_switch->setAccessibleName(title);
    h->addWidget(m_switch, 0, Qt::AlignVCenter);
    connect(m_switch, &QAbstractButton::clicked, this, &SwitchLine::switched);
}

void SwitchLine::dropTitle()
{
    m_title->hide();
    m_note->setObjectName(QString());
}

void SwitchLine::setOn(bool on, bool known)
{
    m_switch->setChecked(on);
    m_switch->setEnabled(known && m_switch->toolTip().isEmpty());
}

void SwitchLine::setWhyNot(const QString& why)
{
    m_switch->setToolTip(why);
    if (!why.isEmpty()) m_switch->setEnabled(false);
    const QString note = m_usual.isEmpty() ? why : why.isEmpty() ? m_usual : m_usual + QLatin1Char(' ') + why;
    if (m_note->text() != note) m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
}

// ---------------------------------------------------------------------------------------------------------------
// The rail

RailButton::RailButton(const QString& icon, const QString& text, QWidget* parent) : QAbstractButton(parent), m_icon(icon)
{
    setText(text);
    setCheckable(true);
    setAutoExclusive(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void RailButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor c = isChecked() ? palette().color(QPalette::Highlight) : palette().color(underMouse() || hasFocus() ? QPalette::WindowText : QPalette::PlaceholderText);
    const QRectF box = QRectF(rect()).adjusted(4, 1, -4, -1);
    if (isChecked()) {                                    // as it is seen on its field: some light themes have a pale accent
        const QColor a = palette().color(QPalette::Highlight), w = palette().color(QPalette::Window);
        const auto on = [](float x, float y) { return x * 0.16f + y * 0.84f; };
        c = TerminalScreen::readable(a, QColor::fromRgbF(on(a.redF(), w.redF()), on(a.greenF(), w.greenF()), on(a.blueF(), w.blueF())));
    }
    if (isChecked() || underMouse()) {                    // the chosen one: a field behind it too, some themes have nearly one color
        QColor back = palette().color(isChecked() ? QPalette::Highlight : QPalette::WindowText);
        back.setAlphaF(isChecked() ? 0.16f : 0.06f);
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.drawRoundedRect(box, 8, 8);
    }
    if (reached(this)) ring(p, this, box, 8);
    icons::paint(&p, m_icon, QRectF(width() / 2.0 - 11, 7, 22, 22), c);
    p.setPen(c);
    p.setFont(sized(font(), pointsOf(this) - 1));
    p.drawText(QRectF(0, 31, width(), 20), Qt::AlignCenter, p.fontMetrics().elidedText(text(), Qt::ElideRight, width() - 4));
}

// ---------------------------------------------------------------------------------------------------------------
// The large round button

PowerButton::PowerButton(QWidget* parent) : QAbstractButton(parent), m_run(new QVariantAnimation(this))
{
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setFixedSize(sizeHint());
    m_run->setStartValue(0.0);
    m_run->setEndValue(360.0);
    m_run->setDuration(1100);
    m_run->setLoopCount(-1);
    connect(m_run, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

void PowerButton::setLook(const QColor& color, bool busy)
{
    m_color = color;
    m_busy = busy;
    if (busy && isVisible()) {
        if (m_run->state() != QAbstractAnimation::Running) m_run->start();
    } else {
        m_run->stop();
    }
    update();
}

void PowerButton::setDiameter(int d)
{
    if (d == m_diameter) return;
    m_diameter = d;
    setFixedSize(d, d);
    update();
}

void PowerButton::showEvent(QShowEvent* e)
{
    QAbstractButton::showEvent(e);
    if (m_busy) m_run->start();
}

void PowerButton::hideEvent(QHideEvent* e)
{
    QAbstractButton::hideEvent(e);
    m_run->stop();
}

bool PowerButton::hitButton(const QPoint& at) const
{
    const QPointF d = QPointF(at) - QPointF(width() / 2.0, height() / 2.0);
    return d.x() * d.x() + d.y() * d.y() <= width() * width() / 4.0;
}

void PowerButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    const QColor page = palette().color(QPalette::Button);
    p.setPen(Qt::NoPen);
    p.setBrush(isDown() ? mix(m_color, page, 0.22) : underMouse() && isEnabled() ? mix(m_color, page, 0.12) : page);
    p.drawEllipse(r);
    const QRectF line = r.adjusted(1.5, 1.5, -1.5, -1.5);
    if (!m_busy) {                                        // its edge, also where the page behind it has its color
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(mix(isEnabled() ? m_color : palette().color(QPalette::PlaceholderText), page, 0.55), 2));
        p.drawEllipse(r);
    }
    if (m_busy) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(mix(m_color, page, 0.25), 3));
        p.drawEllipse(line);
        p.setPen(QPen(m_color, 3, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(line, int((90 - m_run->currentValue().toDouble()) * 16), -80 * 16);
    }
    if (reached(this)) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(palette().color(QPalette::Highlight), 1.5));
        p.drawEllipse(r.adjusted(4, 4, -4, -4));
    }
    const double sign = m_diameter * 0.48;
    icons::paint(&p, QStringLiteral("power"), QRectF((width() - sign) / 2, (height() - sign) / 2, sign, sign), isEnabled() ? m_color : palette().color(QPalette::PlaceholderText));
}

// ---------------------------------------------------------------------------------------------------------------
// The top of the page

static constexpr int kArcs = 118, kLowArcs = 80;         // where they end; in a low window

Hero::Hero(QWidget* parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_power = new PowerButton(this);
    auto* v = new QVBoxLayout(this);
    v->setSpacing(3);
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("vpnState"));
    m_text->setAlignment(Qt::AlignCenter);
    m_text->setTextFormat(Qt::PlainText);
    v->addWidget(m_text);
    m_hint = new QLabel;
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setWordWrap(true);
    m_hint->setTextFormat(Qt::PlainText);
    m_hint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_hint);
    m_action = new QPushButton;
    m_action->setObjectName(QStringLiteral("primary"));
    m_action->hide();
    v->addSpacing(3);
    v->addWidget(m_action, 0, Qt::AlignHCenter);
    connect(m_power, &QAbstractButton::clicked, this, &Hero::pressed);
    connect(m_action, &QAbstractButton::clicked, this, &Hero::actionWanted);
    place();
    apply(m_says);
}

QString Hero::text() const { return m_text->text(); }
QString Hero::hint() const { return m_says.hint; }

// Of the arcs: quiet while nothing is protected.
QColor Hero::color() const
{
    switch (m_says.phase) {
    case Phase::On: return dash::tone(palette(), QStringLiteral("ok"));
    case Phase::Interrupted: return dash::tone(palette(), QStringLiteral("warn"));
    case Phase::Off: return palette().color(QPalette::PlaceholderText);
    default: return palette().color(QPalette::Highlight);
    }
}

void Hero::set(const Says& s)
{
    if (s != m_says) apply(s);
}

void Hero::apply(const Says& s)
{
    m_says = s;
    m_text->setText(s.text);
    const QString tone = s.phase == Phase::On ? QStringLiteral("ok") : s.phase == Phase::Interrupted || s.open ? QStringLiteral("warn") : QString();
    if (m_text->property("tone").toString() != tone) {   // its color is the style sheet's
        m_text->setProperty("tone", tone);
        m_text->style()->unpolish(m_text);
        m_text->style()->polish(m_text);
    }
    fields::say(m_hint, s.hint.isEmpty() ? QString(QChar(0xa0)) : s.hint, s.bad ? QStringLiteral("err") : QString());
    m_action->setText(s.action);
    m_action->setVisible(!s.action.isEmpty());
    const bool busy = s.phase == Phase::Connecting || s.phase == Phase::Disconnecting;
    m_power->setLook(s.phase == Phase::Off ? palette().color(QPalette::Highlight) : color(), busy);
    m_power->setAccessibleName(s.phase == Phase::Off ? QStringLiteral("Connect") : QStringLiteral("Disconnect"));
    m_power->setToolTip(s.phase == Phase::Off ? QStringLiteral("Connect") : s.phase == Phase::Connecting ? QStringLiteral("Stop connecting") : QStringLiteral("Disconnect"));
    update();
}

void Hero::setCompact(bool on)
{
    if (on == m_compact) return;
    m_compact = on;
    place();
    update();
}

void Hero::place()
{
    const int arcs = m_compact ? kLowArcs : kArcs, d = m_compact ? 70 : 92;
    m_power->setDiameter(d);
    layout()->setContentsMargins(24, arcs + (m_compact ? 24 : 34), 24, 8);
    m_power->move((width() - d) / 2, arcs - d / 2 - (m_compact ? 14 : 20));
}

void Hero::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange) apply(Says(m_says));
}

void Hero::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    place();
}

void Hero::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor c = color();
    const bool light = palette().color(QPalette::WindowText).lightnessF() < 0.5;
    const double strength = light ? 0.8 : 1;
    const int all = m_compact ? kLowArcs : kArcs;
    const auto tint = [&](double a) {
        QColor t = c;
        t.setAlphaF(float(a * strength));
        return t;
    };
    p.setPen(Qt::NoPen);
    p.setClipRect(QRect(0, 0, width(), all));
    p.fillRect(QRect(0, 0, width(), all), tint(0.05));
    const QPointF middle(width() / 2.0, all);
    const std::pair<double, double> arcs[] = {{290, 0.09}, {180, 0.13}, {90, 0.20}};
    for (const auto& [radius, a] : arcs) {
        const double r = radius * all / kArcs;
        p.setBrush(tint(a));
        p.drawEllipse(middle, r, r);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The small cards

PlaceCard::PlaceCard(const QString& label, QWidget* parent) : QWidget(parent), m_label(label)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void PlaceCard::set(const QString& value, const QString& flagCode)
{
    if (value == m_value && flagCode == m_flag) return;
    m_value = value;
    m_flag = flagCode;
    setAccessibleName(m_label + QStringLiteral(": ") + value);
    update();
}

void PlaceCard::setLabel(const QString& label)
{
    m_label = label;
    update();
}

void PlaceCard::setClickable(bool on)
{
    if (on == m_clickable) return;
    m_clickable = on;
    setFocusPolicy(on ? Qt::TabFocus : Qt::NoFocus);
    if (on) setCursor(Qt::PointingHandCursor);
    else unsetCursor();
    update();
}

QSize PlaceCard::sizeHint() const { return QSize(180, minimumSizeHint().height()); }

QSize PlaceCard::minimumSizeHint() const
{
    return QSize(90, QFontMetrics(sized(font(), pointsOf(this) - 1)).height() + 2 + fontMetrics().height());
}

void PlaceCard::enterEvent(QEnterEvent* e)
{
    QWidget::enterEvent(e);
    update();
}

void PlaceCard::leaveEvent(QEvent* e)
{
    QWidget::leaveEvent(e);
    update();
}

void PlaceCard::keyPressEvent(QKeyEvent* e)
{
    if (m_clickable && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space)) emit activated();
    else QWidget::keyPressEvent(e);
}

void PlaceCard::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QFont small = sized(font(), pointsOf(this) - 1), strong = m_accent ? sized(font(), pointsOf(this), QFont::DemiBold) : font();
    const int first = QFontMetrics(small).height(), second = QFontMetrics(strong).height(), all = first + 2 + second, top = qMax(0, (height() - all) / 2);
    int left = 0;
    if (!m_flag.isEmpty()) {
        const QPixmap f = flag(m_flag, 18, devicePixelRatioF());
        if (!f.isNull()) {
            const QSizeF z = f.deviceIndependentSize();
            p.drawPixmap(QPointF(0, (height() - z.height()) / 2), f);
            left = 38;
        }
    }
    const int right = width() - (m_arrow ? 30 : 0);
    p.setFont(small);
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(QRect(left, top, right - left, first), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(small).elidedText(m_label, Qt::ElideRight, right - left));
    p.setFont(strong);
    const bool over = m_clickable && (underMouse() || hasFocus());
    p.setPen(m_accent ? palette().color(QPalette::Highlight) : palette().color(QPalette::WindowText));
    const QString shown = QFontMetrics(strong).elidedText(m_value, Qt::ElideRight, right - left);
    const QRect line(left, top + first + 2, right - left, second);
    p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, shown);
    if (m_accent && over && !m_value.isEmpty()) {
        const int w = QFontMetrics(strong).horizontalAdvance(shown);
        p.drawLine(QPointF(line.left(), line.bottom() + 0.5), QPointF(line.left() + w, line.bottom() + 0.5));
    }
    if (m_arrow) icons::paint(&p, QStringLiteral("right"), QRectF(width() - 30, (height() - 18) / 2.0, 18, 18), palette().color(over ? QPalette::Highlight : QPalette::WindowText));
    if (reached(this)) ring(p, this, QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), 4);
}

WeekCard::WeekCard(QWidget* parent) : QWidget(parent) { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }

void WeekCard::setDays(const QList<qint64>& seconds, const QStringList& names, int today)
{
    if (seconds == m_days && names == m_names && today == m_today) return;
    m_days = seconds;
    m_names = names;
    m_today = today;
    update();
}

QString WeekCard::sum() const
{
    qint64 all = 0;
    for (const qint64 s : m_days) all += s;
    return core::vpn::hours(all);
}

QSize WeekCard::sizeHint() const { return {320, 72}; }

QFont WeekCard::letters() const { return sized(font(), qMax(8.0, pointsOf(this) - 1.5)); }

int WeekCard::below() const { return height() >= 66 ? QFontMetrics(letters()).height() : 0; }

QRectF WeekCard::bar(int day) const
{
    const int n = qMax(1, int(m_days.size()));
    const double top = QFontMetrics(sized(font(), pointsOf(this) - 1)).height() + 2, high = qMax(14.0, height() - top - below());
    const double step = qBound(12.0, (width() * 0.42) / n, 23.0), wide = qMin(13.0, step - 4);
    return QRectF(width() - 12 - step * n + step * day + (step - wide), top, wide, high - 1);
}

QString WeekCard::tip(int day) const
{
    const qint64 s = m_days.value(day);
    return QStringLiteral("%1: %2").arg(m_names.value(day), day > m_today ? QStringLiteral("still to come") : s <= 0 ? QStringLiteral("not on") : s < 60 ? QStringLiteral("under a minute") : core::vpn::hours(s));
}

void WeekCard::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFont small = sized(font(), pointsOf(this) - 1);
    p.setFont(small);
    p.setPen(palette().color(QPalette::PlaceholderText));
    const int first = QFontMetrics(small).height();
    p.drawText(QRect(0, 0, width(), first), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(small).elidedText(QStringLiteral("Time Protected This Week"), Qt::ElideRight, width() - 40));
    const double room = m_days.isEmpty() ? width() : bar(0).left() - 8;
    QFont big = sized(font(), qBound(12.0, (height() - first) * 0.42, 24.0), QFont::DemiBold);
    while (big.pointSizeF() > 10 && QFontMetrics(big).horizontalAdvance(sum()) > room) big.setPointSizeF(big.pointSizeF() - 1);
    p.setFont(big);
    p.setPen(palette().color(QPalette::WindowText));
    p.drawText(QRectF(0, first, room, height() - first - below() / 2.0), Qt::AlignLeft | Qt::AlignBottom, sum());
    qint64 most = 3600;                                   // an hour at least: a few minutes aren't a full bar
    for (const qint64 s : m_days) most = qMax(most, s);
    for (int i = 0; i < m_days.size(); ++i) {
        const QRectF r = bar(i);
        if (below()) {
            p.setFont(letters());
            p.setPen(palette().color(i == m_today ? QPalette::WindowText : QPalette::PlaceholderText));
            p.drawText(QRectF(r.center().x() - 12, r.bottom() + 1, 24, below()), Qt::AlignCenter, m_names.value(i).left(1));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(dash::thin(palette(), i > m_today ? 0.06 : 0.13));   // a day to come: fainter
        p.drawRoundedRect(r, 3, 3);
        if (m_days.at(i) <= 0) continue;
        const double h = qMax(4.0, r.height() * double(m_days.at(i)) / double(most));
        p.setPen(Qt::NoPen);
        p.setBrush(palette().color(QPalette::Highlight));
        p.drawRoundedRect(QRectF(r.left(), r.bottom() - h, r.width(), h), 3, 3);
    }
}

bool WeekCard::event(QEvent* e)
{
    if (e->type() != QEvent::ToolTip) return QWidget::event(e);
    auto* h = static_cast<QHelpEvent*>(e);
    QString text = QStringLiteral("Counted while " APP_NAME " is open.");
    for (int i = 0; i < m_days.size() && i < m_names.size(); ++i)
        if (bar(i).adjusted(-5, -4, 5, 4 + below()).contains(h->pos())) text = tip(i);
    QToolTip::showText(h->globalPos(), text, this);
    return true;
}

DataCard::DataCard(QWidget* parent) : QWidget(parent) { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }
QSize DataCard::sizeHint() const { return {320, 72}; }

void DataCard::set(double left, double most, bool unlimited)
{
    m_known = unlimited || left >= 0;
    m_share = most > 0 && left >= 0 ? qBound(0.0, left / most, 1.0) : -1;
    m_big = unlimited ? QStringLiteral("No limit") : left < 0 ? QStringLiteral("Not known yet") : core::fmt::size(qint64(left));
    m_small = most > 0 ? QStringLiteral("of %1").arg(core::fmt::size(qint64(most))) : QString();
    update();
}

void DataCard::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFont small = sized(font(), pointsOf(this) - 1);
    const int first = QFontMetrics(small).height();
    p.setFont(small);
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(QRect(0, 0, width() - 40, first), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(small).elidedText(QStringLiteral("Data Left This Month"), Qt::ElideRight, width() - 40));
    const QRectF line(0, height() - 8, width() - 12, 7);
    const QRectF words(0, first, width() - 12, line.top() - first - 4);
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.setFont(font());
    p.drawText(words, Qt::AlignRight | Qt::AlignBottom, m_small);
    // (What isn't known isn't the largest thing on the page.)
    p.setPen(palette().color(m_known ? QPalette::WindowText : QPalette::PlaceholderText));
    p.setFont(m_known ? sized(font(), qBound(12.0, words.height() * 0.62, 24.0), QFont::DemiBold) : font());
    p.drawText(words, Qt::AlignLeft | (m_known ? Qt::AlignBottom : Qt::AlignTop), m_big);
    if (m_share < 0) return;
    p.setPen(Qt::NoPen);
    p.setBrush(dash::thin(palette(), 0.13));
    p.drawRoundedRect(line, 3.5, 3.5);
    if (m_share <= 0) return;
    p.setBrush(m_share < 0.1 ? dash::tone(palette(), QStringLiteral("warn")) : palette().color(QPalette::Highlight));
    p.drawRoundedRect(QRectF(line.left(), line.top(), qMax(7.0, line.width() * m_share), line.height()), 3.5, 3.5);
}

// ---------------------------------------------------------------------------------------------------------------
// Measured values

static constexpr int kFigureGap = 18;

Figures::Figures(QWidget* parent) : QWidget(parent)
{
    QSizePolicy p(QSizePolicy::Expanding, QSizePolicy::Fixed);
    p.setHeightForWidth(true);
    setSizePolicy(p);
}

void Figures::set(const QList<One>& all)
{
    if (all == m_all) return;
    const bool other = all.size() != m_all.size();
    m_all = all;
    QStringList l;
    for (const One& o : all) l << o.name + QStringLiteral(": ") + o.value;
    setAccessibleName(l.join(QStringLiteral(", ")));
    if (other) updateGeometry();
    update();
}

int Figures::columns(int width) const
{
    const int n = qMax(1, int(m_all.size()));
    return width / n >= 104 || n < 4 ? n : (n + 1) / 2;
}

QFont Figures::big(int width) const
{
    const int n = columns(width), room = (width - (n - 1) * kFigureGap) / n;
    double times = 1.8;
    for (;; times -= 0.1) {
        const QFont f = sized(font(), pointsOf(this) * times, QFont::DemiBold);
        const QFontMetrics fm(f);
        if (times <= 1.05 || std::all_of(m_all.cbegin(), m_all.cend(), [&](const One& o) { return fm.horizontalAdvance(o.value) <= room; })) return f;
    }
}

int Figures::heightForWidth(int width) const
{
    const int n = columns(width), lines = (int(qMax<qsizetype>(1, m_all.size())) + n - 1) / n;
    const int one = QFontMetrics(sized(font(), pointsOf(this) * 1.8, QFont::DemiBold)).height() + QFontMetrics(sized(font(), pointsOf(this) - 1)).height();
    return lines * one + (lines - 1) * 8;
}

void Figures::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int n = columns(width()), room = (width() - (n - 1) * kFigureGap) / n;
    const QFont number = big(width()), small = sized(font(), pointsOf(this) - 1);
    const QFontMetrics nm(number), sm(small);
    const int line = QFontMetrics(sized(font(), pointsOf(this) * 1.8, QFont::DemiBold)).height();
    for (int i = 0; i < m_all.size(); ++i) {
        const One& o = m_all.at(i);
        const int x = i % n * (room + kFigureGap), y = i / n * (line + sm.height() + 8);
        p.setFont(number);
        p.setPen(o.value == QStringLiteral("–") ? palette().color(QPalette::PlaceholderText) : dash::tone(palette(), o.tone));
        p.drawText(QRect(x, y, room, line), Qt::AlignLeft | Qt::AlignBottom, nm.elidedText(o.value, Qt::ElideRight, room));
        p.setFont(small);
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(QRect(x, y + line, room, sm.height()), Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(o.name, Qt::ElideRight, room));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The map

namespace {

// The outlines of the land (Natural Earth, public domain), two units to a degree: x = (lon + 180) * 2, y = (90 - lat) * 2.
const QPainterPath& land()
{
    static const QPainterPath all = [] {
        QPainterPath path;
        QFile f(QStringLiteral(":/world.txt"));
        if (!f.open(QIODevice::ReadOnly)) return path;
        const QByteArray d = f.readAll();
        qsizetype i = 0;
        const auto number = [&] {
            while (i < d.size() && (d.at(i) == ' ' || d.at(i) == ',')) ++i;
            const qsizetype from = i;
            while (i < d.size() && (isdigit(uchar(d.at(i))) || d.at(i) == '.' || d.at(i) == '-')) ++i;
            return d.mid(from, i - from).toDouble();
        };
        while (i < d.size()) {
            const char c = d.at(i++);
            if (c == 'M' || c == 'L') {
                const double x = number(), y = number();
                if (c == 'M') path.moveTo(x, y);
                else path.lineTo(x, y);
            } else if (c == 'Z') {
                path.closeSubpath();
            }
        }
        path.setFillRule(Qt::WindingFill);
        return path;
    }();
    return all;
}

// What is shown of it: all the way round from the Bering Strait, where a map cuts no land, and down to Cape Horn.
constexpr double kLeft = 22, kWide = 720, kTop = 8, kHigh = 288;
constexpr double kDot = 11;                               // a dot's radius

}  // namespace

WorldMap::WorldMap(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void WorldMap::setPlaces(const QList<Place>& places)
{
    if (places == m_places) return;
    m_places = places;
    m_grouped = false;
    m_hover = -1;
    update();
}

void WorldMap::setHere(const Place& p)
{
    if (p == m_here) return;
    m_here = p;
    update();
}

double WorldMap::scale() const { return qMin(width() / kWide, height() / kHigh); }

QPointF WorldMap::at(double lat, double lon) const
{
    const double s = scale();
    const QPointF origin((width() - kWide * s) / 2, (height() - kHigh * s) / 2);
    const double x = qBound(8.0, std::fmod((lon + 180) * 2 - kLeft + 720, 720), kWide - 8), y = qBound(8.0, (90 - lat) * 2 - kTop, kHigh - 8);
    return origin + QPointF(x * s, y * s);
}

const QList<WorldMap::Dot>& WorldMap::dots() const
{
    if (!m_grouped) group();
    return m_dots;
}

void WorldMap::group() const
{
    m_grouped = true;
    m_dots.clear();
    QList<int> all;
    QList<QPointF> where;
    QStringList countries;
    for (int i = 0; i < m_places.size(); ++i) {
        const Place& p = m_places.at(i);
        where << (p.located ? at(p.lat, p.lon) : QPointF());
        if (!p.located) continue;
        all << i;
        if (!countries.contains(p.country)) countries << p.country;
    }
    const auto away = [](const QPointF& a, const QPointF& b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); };
    QList<QList<int>> groups;
    const bool few = countries.size() <= 14;
    if (few) {
        for (const QString& c : std::as_const(countries)) {
            QList<int> g;
            for (const int i : std::as_const(all))
                if (m_places.at(i).country == c) g << i;
            groups << g;
        }
    } else {
        // The places with the most others near them come first, each with everything near it: the same dots on a small
        // map as on a large one, until they would be far apart.
        const double reach = qBound(26.0, 0.095 * kWide * scale(), 75.0);
        QList<int> left = all;
        while (!left.isEmpty()) {
            QList<int> best;
            for (const int i : std::as_const(left)) {
                QList<int> near;
                for (const int j : std::as_const(left))
                    if (away(where.at(i), where.at(j)) <= reach) near << j;
                if (near.size() > best.size()) best = near;
            }
            groups << best;
            left.removeIf([&best](int i) { return best.contains(i); });
        }
    }
    const auto middle = [&](const QList<int>& g) {
        QPointF sum;
        for (const int i : g) sum += where.at(i);
        return sum / double(g.size());
    };
    QList<QPointF> centers;
    for (const QList<int>& g : std::as_const(groups)) centers << middle(g);
    // Dots that would cover each other: put together, or (countries with their letters) moved apart.
    if (!few) {
        for (bool again = true; again;) {
            again = false;
            for (int a = 0; a < groups.size() && !again; ++a)
                for (int b = a + 1; b < groups.size() && !again; ++b) {
                    if (away(centers.at(a), centers.at(b)) >= 2 * kDot + 6) continue;
                    groups[a] += groups.at(b);
                    centers[a] = middle(groups.at(a));
                    groups.removeAt(b);
                    centers.removeAt(b);
                    again = true;
                }
        }
    } else {
        for (int round = 0; round < 80; ++round) {
            bool moved = false;
            for (int a = 0; a < centers.size(); ++a)
                for (int b = a + 1; b < centers.size(); ++b) {
                    QPointF d = centers.at(b) - centers.at(a);
                    double far = std::hypot(d.x(), d.y());
                    if (far >= 2 * kDot + 3) continue;
                    if (far < 0.01) {
                        d = QPointF(1, 0.3);
                        far = 1.05;
                    }
                    const QPointF by = d / far * (2 * kDot + 3.5 - far) / 2;
                    centers[a] -= by;
                    centers[b] += by;
                    moved = true;
                }
            if (!moved) break;
        }
    }
    for (int g = 0; g < groups.size(); ++g) {
        Dot d;
        d.at = QPointF(qBound(kDot + 1, centers.at(g).x(), qMax(kDot + 1, width() - kDot - 1)), qBound(kDot + 1, centers.at(g).y(), qMax(kDot + 1, height() - kDot - 1)));
        QStringList names;
        for (const int i : std::as_const(groups.at(g))) {
            const Place& p = m_places.at(i);
            d.ids << p.id;
            if (!names.contains(p.country)) names << p.country;
            if (!d.countries.contains(p.code)) d.countries << p.code;
        }
        names.sort();
        const QString some = names.size() <= 6 ? names.join(QStringLiteral(", ")) : QStringLiteral("%1 and %2 more").arg(names.mid(0, 5).join(QStringLiteral(", "))).arg(names.size() - 5);
        d.name = d.ids.size() == 1 ? m_places.at(groups.at(g).first()).name() : names.size() == 1 ? QStringLiteral("%1: %2 locations").arg(some).arg(d.ids.size()) : QStringLiteral("%1 locations: %2").arg(d.ids.size()).arg(some);
        d.text = few ? d.countries.value(0).toUpper() : QString::number(d.ids.size());
        d.title = names.size() == 1 ? names.first() : QStringLiteral("%1 Locations").arg(d.ids.size());
        m_dots << d;
    }
}

int WorldMap::dotAt(const QPointF& p) const
{
    int best = -1;
    double near = kDot + 4;
    for (int i = 0; i < dots().size(); ++i) {
        const QPointF d = m_dots.at(i).at - p;
        if (const double far = std::hypot(d.x(), d.y()); far < near) {
            near = far;
            best = i;
        }
    }
    return best;
}

void WorldMap::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    m_grouped = false;
    m_hover = -1;
}

// The dot with the location in it; else (one that isn't in the list) the nearest one of its country.
int WorldMap::hereDot() const
{
    int own = -1;
    if (!m_here.located) return own;
    double nearest = 1e9;
    for (int i = 0; i < dots().size(); ++i) {
        const Dot& d = m_dots.at(i);
        if (d.ids.contains(m_here.id)) return i;
        const QPointF by = d.at - at(m_here.lat, m_here.lon);
        if (const double away = std::hypot(by.x(), by.y()); d.countries.contains(m_here.code) && away < nearest) {
            own = i;
            nearest = away;
        }
    }
    return own;
}

void WorldMap::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal dpr = devicePixelRatioF();
    const double s = scale();
    const QColor color = dash::thin(palette(), 0.36);
    if (m_land.deviceIndependentSize().toSize() != size() || m_landColor != color || m_land.devicePixelRatio() != dpr) {
        m_land = QPixmap(size() * dpr);
        m_land.setDevicePixelRatio(dpr);
        m_land.fill(Qt::transparent);
        m_landColor = color;
        QPainter q(&m_land);
        q.setRenderHint(QPainter::Antialiasing);
        const QPointF origin((width() - kWide * s) / 2, (height() - kHigh * s) / 2);
        q.setClipRect(QRectF(origin, QSizeF(kWide * s, kHigh * s)));
        q.translate(origin);
        q.scale(s, s);
        q.translate(-kLeft, -kTop);
        q.fillPath(land(), color);
        q.translate(720, 0);                              // the end of Siberia, on the other side of the date line
        q.fillPath(land(), color);
    }
    p.drawPixmap(0, 0, m_land);
    const QColor accent = palette().color(QPalette::Highlight), green = dash::tone(palette(), QStringLiteral("ok"));
    // The dot of its country is green. Only where there is none: a small one of its own.
    const int own = hereDot();
    p.setFont(sized(font(), qMax(8.0, pointsOf(this) - 1.7), QFont::Bold));
    for (int i = 0; i < dots().size(); ++i) {
        const Dot& d = m_dots.at(i);
        QColor c = i == own ? green : accent;
        const double r = i == m_hover ? kDot + 1 : kDot;
        QColor around = c;
        around.setAlphaF(i == m_hover ? 0.55f : 0.32f);
        p.setPen(Qt::NoPen);
        p.setBrush(around);
        p.drawEllipse(d.at, r + 2.5, r + 2.5);
        p.setBrush(c);
        p.drawEllipse(d.at, r - 0.5, r - 0.5);
        p.setPen(inkOn(c));
        p.drawText(QRectF(d.at.x() - 16, d.at.y() - 10, 32, 20), Qt::AlignCenter, d.text);
    }
    if (m_here.located && own < 0) {
        const QPointF h = at(m_here.lat, m_here.lon);
        QColor around = green;
        around.setAlphaF(0.35f);
        p.setPen(Qt::NoPen);
        p.setBrush(around);
        p.drawEllipse(h, 6.5, 6.5);
        p.setBrush(green);
        p.drawEllipse(h, 4, 4);
    }
}

void WorldMap::mouseMoveEvent(QMouseEvent* e)
{
    const int was = m_hover;
    m_hover = dotAt(e->position());
    if (m_hover != was) {
        setCursor(m_hover >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (m_hover < 0) unsetCursor();
        QToolTip::showText(e->globalPosition().toPoint(), m_hover >= 0 ? m_dots.at(m_hover).name : QString(), this);
        update();
    }
    e->setAccepted(m_pressed >= 0);                       // (a click beside the dots is the card's)
}

void WorldMap::mousePressEvent(QMouseEvent* e)
{
    m_pressed = e->button() == Qt::LeftButton ? dotAt(e->position()) : -1;
    e->setAccepted(m_pressed >= 0);
}

void WorldMap::mouseReleaseEvent(QMouseEvent* e)
{
    const int i = std::exchange(m_pressed, -1);
    e->setAccepted(i >= 0);
    if (i >= 0 && i == dotAt(e->position())) {
        const Dot d = m_dots.at(i);
        emit chosen(d.ids, d.title);
    }
}

void WorldMap::leaveEvent(QEvent* e)
{
    QWidget::leaveEvent(e);
    m_hover = -1;
    update();
}

// ---------------------------------------------------------------------------------------------------------------
// The list of locations

class PlaceList::Model : public QAbstractListModel {
public:
    struct Row {
        PlaceList::Kind kind = City;
        QString id = {}, name = {}, note = {}, flag = {}, country = {};
        int count = 0;
        bool open = false, off = false, paid = false;
    };
    explicit Model(PlaceList* l) : QAbstractListModel(l), m_list(l) {}
    void set(const QList<Row>& rows)
    {
        beginResetModel();
        m_rows = rows;
        endResetModel();
    }
    void again() { if (!m_rows.isEmpty()) emit dataChanged(index(0), index(int(m_rows.size()) - 1)); }
    const Row& row(const QModelIndex& i) const { return m_rows.at(i.row()); }
    const QList<Row>& rows() const { return m_rows; }
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex& i, int role) const override
    {
        if (!i.isValid()) return {};
        const Row& r = m_rows.at(i.row());
        switch (role) {
        case Qt::DisplayRole:
        case Qt::AccessibleTextRole: return r.kind == City ? QStringLiteral("%1 - %2").arg(r.country, r.name) : r.name;
        case IdRole: return r.id;
        case NameRole: return r.name;
        case NoteRole: return r.note;
        case FlagRole: return r.flag;
        case KindRole: return r.kind;
        case CountRole: return r.count;
        case OpenRole: return r.open;
        case PaidRole: return r.paid;
        case Qt::ToolTipRole: return PlaceList::whyNot(i);
        case StateRole: {
            const PlaceList::State& s = m_list->m_state;
            if (r.id.isEmpty()) return QString();
            if (r.id == s.going) return QStringLiteral("busy");
            if (r.id == s.here || (s.best && r.id == m_list->m_specialId)) return QStringLiteral("here");
            return r.id == s.chosen ? QStringLiteral("chosen") : r.off || r.paid ? QStringLiteral("off") : QString();
        }
        default: return {};
        }
    }
    Qt::ItemFlags flags(const QModelIndex& i) const override
    {
        if (!i.isValid() || m_rows.at(i.row()).kind == Message) return Qt::NoItemFlags;
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemNeverHasChildren;
    }

private:
    PlaceList* m_list;
    QList<Row> m_rows;
};

class PlaceList::Delegate : public QStyledItemDelegate {
public:
    explicit Delegate(PlaceList* l) : QStyledItemDelegate(l), m_list(l) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& i) const override { return QSize(100, i.data(KindRole).toInt() == Message ? 60 : 34); }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QPalette pal = m_list->palette();
        const Kind kind = Kind(i.data(KindRole).toInt());
        const QRect r = o.rect;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        if (kind == Message) {                            // (the list draws it, in its middle)
            p->restore();
            return;
        }
        const bool over = i == m_list->m_over, chosen = o.state & QStyle::State_Selected;
        if (chosen || over) {
            QColor back = chosen ? pal.color(QPalette::Highlight) : pal.color(QPalette::WindowText);
            back.setAlphaF(chosen ? 0.22f : 0.07f);
            p->setPen(Qt::NoPen);
            p->setBrush(back);
            p->drawRoundedRect(QRectF(r).adjusted(3, 1, -3, -1), 6, 6);
        }
        int left = r.left() + 12;
        const QString code = i.data(FlagRole).toString();
        if (kind != City) {
            if (const QPixmap f = flag(code, 15, m_list->devicePixelRatioF()); !f.isNull()) p->drawPixmap(QPointF(left, r.center().y() - f.deviceIndependentSize().height() / 2 + 0.5), f);
            else icons::paint(p, code.isEmpty() ? QStringLiteral("pin") : code, QRectF(left + 2, r.center().y() - 9, 18, 18), pal.color(QPalette::Highlight));
        }
        left += 34;
        int right = r.right() - 10;
        const QString state = i.data(StateRole).toString();
        const QFont small = sized(o.font, pointsOf(m_list) - 1);
        if (kind == Country) {
            icons::paint(p, i.data(OpenRole).toBool() ? QStringLiteral("down") : QStringLiteral("right"), QRectF(right - 16, r.center().y() - 7, 16, 16), pal.color(QPalette::PlaceholderText));
            right -= 24;
            p->setFont(small);
            p->setPen(pal.color(QPalette::PlaceholderText));
            const QString n = QString::number(i.data(CountRole).toInt());
            const int w = QFontMetrics(small).horizontalAdvance(n);
            p->drawText(QRect(right - w, r.top(), w, r.height()), Qt::AlignVCenter, n);
            right -= w + 10;
        } else if (over && PlaceList::canConnect(state)) {
            const QRect go = m_list->goRect(i);
            p->setPen(Qt::NoPen);
            p->setBrush(m_list->m_overGo ? pal.color(QPalette::Highlight) : [&] {
                QColor c = pal.color(QPalette::Highlight);
                c.setAlphaF(0.25f);
                return c;
            }());
            p->drawRoundedRect(QRectF(go), 6, 6);
            p->setFont(small);
            p->setPen(m_list->m_overGo ? onAccent(pal) : pal.color(QPalette::WindowText));
            p->drawText(go, Qt::AlignCenter, QStringLiteral("Connect"));
            right = go.left() - 8;
        } else if (!state.isEmpty()) {
            const QString text = state == QLatin1String("here") ? QStringLiteral("● Connected") : state == QLatin1String("busy") ? m_list->m_state.goingText : state != QLatin1String("off") ? QStringLiteral("Selected") : i.data(PaidRole).toBool() ? QStringLiteral("Paid Plan Only") : QStringLiteral("Not Available Now");
            p->setFont(small);
            p->setPen(state == QLatin1String("here") ? dash::tone(pal, QStringLiteral("ok")) : pal.color(state == QLatin1String("busy") ? QPalette::Highlight : QPalette::PlaceholderText));
            const int w = QFontMetrics(small).horizontalAdvance(text);
            p->drawText(QRect(right - w, r.top(), w, r.height()), Qt::AlignVCenter, text);
            right -= w + 10;
        }
        p->setFont(o.font);
        p->setPen(pal.color(state == QLatin1String("off") ? QPalette::PlaceholderText : QPalette::WindowText));
        const QString name = o.fontMetrics.elidedText(i.data(NameRole).toString(), Qt::ElideRight, right - left);
        p->drawText(QRect(left, r.top(), right - left, r.height()), Qt::AlignVCenter, name);
        if (const QString note = i.data(NoteRole).toString(); !note.isEmpty()) {
            const int from = left + o.fontMetrics.horizontalAdvance(name) + 10;
            p->setFont(small);
            p->setPen(pal.color(QPalette::PlaceholderText));
            if (right - from > 30) p->drawText(QRect(from, r.top(), right - from, r.height()), Qt::AlignVCenter, QFontMetrics(small).elidedText(note, Qt::ElideRight, right - from));
        }
        p->restore();
    }

private:
    PlaceList* m_list;
};

QString PlaceList::whyNot(const QModelIndex& i)
{
    if (i.data(StateRole).toString() != QLatin1String("off")) return {};
    return i.data(PaidRole).toBool() ? QStringLiteral("This location comes with the paid plan.") : QStringLiteral("This location is switched off right now.");
}

void PlaceList::want(const QModelIndex& i)
{
    const QString state = i.data(StateRole).toString(), id = i.data(IdRole).toString();
    if (id.isEmpty()) return;
    if (canConnect(state)) emit connectWanted(id);
    else if (const QString why = whyNot(i); !why.isEmpty()) emit refused(why, i.data(PaidRole).toBool());
}

void PlaceList::paintEvent(QPaintEvent* e)
{
    QListView::paintEvent(e);
    const QModelIndex first = m_model->index(0);
    if (!first.isValid() || first.data(KindRole).toInt() != Message) return;
    QPainter p(viewport());
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(viewport()->rect().adjusted(16, 8, -16, -8), Qt::AlignCenter | Qt::TextWordWrap, first.data(NameRole).toString());
}

PlaceList::PlaceList(QWidget* parent) : QListView(parent), m_model(new Model(this)), m_empty(QStringLiteral("No Locations Yet"))
{
    setModel(m_model);
    setItemDelegate(new Delegate(this));
    setMouseTracking(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setMinimumHeight(60);
    fill();
}

void PlaceList::setPlaces(const QList<Place>& places)
{
    if (places == m_places) return;
    m_places = places;
    fill();
}

void PlaceList::setSpecial(const QString& id, const QString& name, const QString& note)
{
    if (id == m_specialId && name == m_specialName && note == m_specialNote) return;
    m_specialId = id;
    m_specialName = name;
    m_specialNote = note;
    fill();
}

void PlaceList::setState(const State& s)
{
    if (s == m_state) return;
    m_state = s;
    m_model->again();
}

void PlaceList::setEmptyText(const QString& text)
{
    if (text == m_empty) return;
    m_empty = text;
    fill();
}

void PlaceList::setFlat(bool on)
{
    m_flat = on;
    fill();
}

void PlaceList::find(const QString& text)
{
    if (text.trimmed() == m_text) return;
    m_text = text.trimmed();
    fill();
    scrollToTop();
}

void PlaceList::showOnly(const QStringList& ids, const QString& name)
{
    m_only = ids;
    m_onlyName = ids.isEmpty() ? QString() : name;
    fill();
    scrollToTop();
}

QStringList PlaceList::shown() const
{
    QStringList l;
    for (const Model::Row& r : m_model->rows()) l << r.name;
    return l;
}

void PlaceList::fill()
{
    using Row = Model::Row;
    const QString keep = currentIndex().isValid() ? currentIndex().data(IdRole).toString() : QString();
    const int scrolled = verticalScrollBar() ? verticalScrollBar()->value() : 0;
    QList<Row> rows;
    const QStringList words = m_text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const auto fits = [&words](const QString& s) { return std::all_of(words.cbegin(), words.cend(), [&s](const QString& w) { return s.contains(w, Qt::CaseInsensitive); }); };
    if (!m_specialId.isEmpty() && m_only.isEmpty() && fits(m_specialName)) rows << Row{.kind = Only, .id = m_specialId, .name = m_specialName, .note = m_specialNote, .flag = QStringLiteral("power")};
    if (m_flat)
        for (const Place& p : std::as_const(m_places))
            rows << Row{.kind = Only, .id = p.id, .name = p.city.isEmpty() ? p.country : QStringLiteral("%1 - %2").arg(p.country, p.city), .note = p.note, .flag = p.code, .country = p.country, .off = p.off, .paid = p.paid};
    // The countries by name, each with its locations by theirs.
    std::map<QString, QList<const Place*>> all;
    static const QList<Place> none;
    for (const Place& p : m_flat ? none : std::as_const(m_places)) {
        if (!m_only.isEmpty() && !m_only.contains(p.id)) continue;
        if (!fits(QStringLiteral("%1 %2 %3").arg(p.country, p.city, p.note))) continue;
        all[p.country] << &p;
    }
    const bool some = !words.isEmpty() || !m_only.isEmpty();
    for (auto& [country, places] : all) {
        std::stable_sort(places.begin(), places.end(), [](const Place* a, const Place* b) { return a->city.localeAwareCompare(b->city) < 0; });
        if (places.size() == 1) {
            const Place* p = places.first();
            rows << Row{.kind = Only, .id = p->id, .name = p->city.isEmpty() ? p->country : QStringLiteral("%1 - %2").arg(p->country, p->city), .note = p->note, .flag = p->code, .country = country, .off = p->off, .paid = p->paid};
            continue;
        }
        const bool open = m_open.contains(country) || (some && all.size() <= 6);
        rows << Row{.kind = Country, .name = country, .flag = places.first()->code, .country = country, .count = int(places.size()), .open = open};
        if (!open) continue;
        for (const Place* p : std::as_const(places)) rows << Row{.kind = City, .id = p->id, .name = p->city.isEmpty() ? country : p->city, .note = p->note, .flag = p->code, .country = country, .off = p->off, .paid = p->paid};
    }
    if (rows.isEmpty()) rows << Row{.kind = Message, .name = m_places.isEmpty() ? m_empty : QStringLiteral("No Location Found\n\nNothing in the list has “%1” in its name.").arg(m_text)};
    m_over = {};
    m_model->set(rows);
    for (int i = 0; i < rows.size() && !keep.isEmpty(); ++i)
        if (rows.at(i).id == keep) setCurrentIndex(m_model->index(i));
    doItemsLayout();
    if (verticalScrollBar()) verticalScrollBar()->setValue(scrolled);
}

QRect PlaceList::goRect(const QModelIndex& i) const
{
    const QRect r = visualRect(i);
    const int w = QFontMetrics(sized(font(), pointsOf(this) - 1)).horizontalAdvance(QStringLiteral("Connect")) + 22;
    return QRect(r.right() - 10 - w, r.top() + 5, w, r.height() - 10);
}

void PlaceList::toggle(const QModelIndex& i)
{
    const QString country = m_model->row(i).country;
    if (!m_open.removeAll(country)) m_open << country;
    const int row = i.row();
    fill();
    setCurrentIndex(m_model->index(row));
}

void PlaceList::mouseMoveEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    const bool go = i.isValid() && !i.data(IdRole).toString().isEmpty() && canConnect(i.data(StateRole).toString()) && goRect(i).contains(e->position().toPoint());
    if (i != m_over || go != m_overGo) {
        m_over = i;
        m_overGo = go;
        viewport()->setCursor(go || (i.isValid() && i.data(KindRole).toInt() == Country) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        viewport()->update();
    }
    e->accept();
}

void PlaceList::leaveEvent(QEvent* e)
{
    QListView::leaveEvent(e);
    m_over = {};
    m_overGo = false;
    viewport()->update();
}

void PlaceList::mousePressEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    m_pressedGo = false;
    if (i.isValid() && e->button() == Qt::LeftButton) {
        setCurrentIndex(i);
        if (i.data(KindRole).toInt() == Country) toggle(i);
        else m_pressedGo = goRect(i).contains(e->position().toPoint());
    } else if (i.isValid()) {
        setCurrentIndex(i);
    }
    e->accept();
}

void PlaceList::mouseReleaseEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    if (std::exchange(m_pressedGo, false) && i.isValid() && i == currentIndex() && goRect(i).contains(e->position().toPoint())) {
        if (canConnect(i.data(StateRole).toString())) emit connectWanted(i.data(IdRole).toString());
    }
    e->accept();
}

void PlaceList::mouseDoubleClickEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    e->accept();
    if (!i.isValid() || e->button() != Qt::LeftButton) return;
    if (i.data(KindRole).toInt() == Country) {
        toggle(i);
        return;
    }
    if (!goRect(i).contains(e->position().toPoint()) || !canConnect(i.data(StateRole).toString())) want(i);
}

void PlaceList::keyPressEvent(QKeyEvent* e)
{
    const QModelIndex i = currentIndex();
    const bool country = i.isValid() && i.data(KindRole).toInt() == Country;
    const bool open = country && i.data(OpenRole).toBool();
    if (country && ((e->key() == Qt::Key_Right && !open) || (e->key() == Qt::Key_Left && open) || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) {
        toggle(i);
        return;
    }
    if (i.isValid() && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) {
        want(i);
        return;
    }
    if (m_removable && e->key() == Qt::Key_Delete && i.isValid() && !i.data(IdRole).toString().isEmpty()) {
        emit removeWanted(i.data(IdRole).toString());
        return;
    }
    QListView::keyPressEvent(e);
}

void PlaceList::contextMenuEvent(QContextMenuEvent* e)
{
    const QModelIndex i = indexAt(e->pos());
    if (!i.isValid() || i.data(KindRole).toInt() == Message) return;
    setCurrentIndex(i);
    auto* m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->setToolTipsVisible(true);
    const QString id = i.data(IdRole).toString(), state = i.data(StateRole).toString(), name = i.data(Qt::DisplayRole).toString();
    if (i.data(KindRole).toInt() == Country) {
        m->addAction(i.data(OpenRole).toBool() ? QStringLiteral("Close") : QStringLiteral("Open"), this, [this, at = QPersistentModelIndex(i)] { if (at.isValid()) toggle(at); });
    } else {
        const QString off = whyNot(i);
        if (state == QLatin1String("here") || state == QLatin1String("busy")) m->addAction(QStringLiteral("Disconnect"), this, [this] { emit disconnectWanted(); });
        else menus::setAvailable(m->addAction(QStringLiteral("Connect"), this, [this, id] { emit connectWanted(id); }), state != QLatin1String("off"), off);
        menus::setAvailable(m->addAction(QStringLiteral("Select Without Connecting"), this, [this, id] { emit chooseWanted(id); }), state != QLatin1String("off") && id != m_state.chosen,
                            state == QLatin1String("off") ? off : QStringLiteral("It's selected already."), QStringLiteral("Used the next time you connect."));
    }
    m->addSeparator();
    m->addAction(QStringLiteral("Copy Name"), this, [this, name] {
        QApplication::clipboard()->setText(name);
        emit copied();
    });
    if (m_removable && !id.isEmpty()) m->addAction(QStringLiteral("Remove From This List"), this, [this, id] { emit removeWanted(id); });
    m->popup(e->globalPos());
}

}  // namespace vpnparts
