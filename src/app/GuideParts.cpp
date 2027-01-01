#include "GuideParts.h"

#include "FileIcons.h"
#include "FilesChrome.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QSvgRenderer>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

namespace guideparts {

QColor mix(const QColor& a, const QColor& b, double part)
{
    const auto one = [part](int x, int y) { return int(x * part + y * (1 - part) + 0.5); };
    return QColor(one(a.red(), b.red()), one(a.green(), b.green()), one(a.blue(), b.blue()));
}

bool dark(const QPalette& pal) { return pal.color(QPalette::Window).lightnessF() < 0.5; }

QColor link(const QPalette& pal)
{
    const QColor a = pal.color(QPalette::Highlight);
    return dark(pal) && a.lightnessF() < 0.66 ? mix(a, Qt::white, 0.66) : a;
}

QColor good(const QPalette& pal) { return dark(pal) ? QColor(0x4a, 0xde, 0x80) : QColor(0x16, 0x8a, 0x44); }

QString html(const QString& text, const QPalette& pal)
{
    return QStringLiteral("<div style=\"line-height:138%;\">%1</div>")
        .arg(core::guide::html(text, link(pal).name(), mix(pal.color(QPalette::WindowText), pal.color(QPalette::Window), 0.11).name()));
}

}  // namespace guideparts

using namespace guideparts;

// ---------------------------------------------------------------------------------------------------------------

namespace {
constexpr int kArt = 132;           // a card's drawing
constexpr int kTile = 38;           // a topic's icon
}

GuideButton::GuideButton(Look look, QWidget* parent) : QAbstractButton(parent), m_look(look)
{
    QSizePolicy p(QSizePolicy::Preferred, QSizePolicy::Preferred);
    p.setHeightForWidth(true);
    setSizePolicy(p);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
}

void GuideButton::set(const QString& title, const QString& info, const QString& foot, const QString& picture)
{
    if (title == m_title && info == m_info && foot == m_foot && picture == m_picture) return;
    m_title = title;
    m_info = info;
    m_foot = foot;
    m_picture = picture;
    setAccessibleName(info.isEmpty() ? title : title + QStringLiteral(". ") + info);
    updateGeometry();
    update();
}

void GuideButton::setHere(bool on)
{
    if (on == m_here) return;
    m_here = on;
    update();
}

QFont GuideButton::bigFont() const
{
    QFont f = font();
    if (m_look == Card) f.setPointSizeF(f.pointSizeF() * 1.22);
    if (m_look == Row) f.setPointSizeF(f.pointSizeF() * 1.03);
    if (m_look != Row && m_look != Heading) f.setWeight(QFont::DemiBold);
    return f;
}

QFont GuideButton::smallFont() const
{
    QFont f = font();
    if (m_look != Card) f.setPointSizeF(f.pointSizeF() * 0.95);
    return f;
}

int GuideButton::textHeight(const QFont& f, const QString& text, int w)
{
    if (text.isEmpty()) return 0;
    return QFontMetrics(f).boundingRect(QRect(0, 0, qMax(20, w), 100000), Qt::TextWordWrap, text).height();
}

int GuideButton::heightForWidth(int w) const
{
    const QFont big = bigFont(), small = smallFont();
    const int line = QFontMetrics(small).height();
    switch (m_look) {
    case Card: return kArt + 14 + textHeight(big, m_title, w - 36) + 5 + textHeight(small, m_info, w - 36) + 8 + line + 16;
    case Topic: return qMax(kTile, textHeight(big, m_title, w - kTile - 33) + 1 + textHeight(small, m_info, w - kTile - 33)) + 18;
    case Row: return textHeight(big, m_title, w - 40) + 21;
    case Result: return textHeight(big, m_title, w - 28) + 3 + textHeight(small, m_info, w - 28) + (m_foot.isEmpty() ? 0 : line + 3) + 20;
    case Heading: return textHeight(big, m_title, w - 17) + 9;
    }
    return 40;
}

QSize GuideButton::sizeHint() const
{
    const int w = m_look == Card ? 300 : m_look == Topic ? 262 : m_look == Heading ? 180 : 400;
    return QSize(w, heightForWidth(w));
}

void GuideButton::enterEvent(QEnterEvent* e)
{
    QAbstractButton::enterEvent(e);
    update();
}

void GuideButton::leaveEvent(QEvent* e)
{
    QAbstractButton::leaveEvent(e);
    update();
}

void GuideButton::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) return click();
    QAbstractButton::keyPressEvent(e);
}

void GuideButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = window()->palette();
    // (the window's own palette has its background as every button's too: its style sheet puts it there)
    const QColor bg = pal.color(QPalette::Window), card = QApplication::palette().color(QPalette::Button), text = pal.color(QPalette::WindowText),
                 muted = pal.color(QPalette::PlaceholderText), border = pal.color(QPalette::Mid), accent = link(pal);
    const bool over = underMouse() || isDown();
    const QFont big = bigFont(), small = smallFont();
    const int w = width();
    // Draws a text and says where it ends.
    const auto write = [&p](const QFont& f, const QColor& c, const QString& t, int x, int y, int wide) {
        if (t.isEmpty()) return y;
        p.setFont(f);
        p.setPen(c);
        const int h = textHeight(f, t, wide);
        p.drawText(QRect(x, y, wide, h + 2), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, t);
        return y + h;
    };
    if (m_look == Card) {
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(Qt::NoPen);
        p.setBrush(over ? mix(text, card, 0.03) : card);
        p.drawRoundedRect(r, 13, 13);
        p.save();
        p.setClipRect(QRectF(0, 0, w, kArt));
        p.setBrush(mix(bg, card, 0.6));
        p.drawRoundedRect(r, 13, 13);
        p.restore();
        const double scale = qMin((w - 30) / 234.0, kArt / 122.0);
        QSvgRenderer(core::guide::drawing(m_picture, dark(pal))).render(&p, QRectF((w - 234 * scale) / 2, (kArt - 122 * scale) / 2, 234 * scale, 122 * scale));
        p.setPen(QPen(hasFocus() || over ? pal.color(QPalette::Highlight) : border, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 13, 13);
        int y = write(big, text, m_title, 18, kArt + 14, w - 36);
        y = write(small, muted, m_info, 18, y + 5, w - 36);
        write(small, accent, m_foot, 18, height() - 16 - QFontMetrics(small).height(), w - 36);
        return;
    }
    const bool next = m_look == Result && m_here;     // Enter opens this one
    if (over || hasFocus() || next) {
        p.setPen(hasFocus() ? QPen(pal.color(QPalette::Highlight), 1) : QPen(Qt::NoPen));
        p.setBrush(next ? mix(accent, bg, 0.15) : over && m_look != Heading ? mix(text, bg, 0.05) : QBrush(Qt::NoBrush));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), m_look == Topic ? 11 : 8, m_look == Topic ? 11 : 8);
    }
    if (m_look == Topic) {
        const QRectF tile(10, 9, kTile, kTile);
        p.setPen(Qt::NoPen);
        p.setBrush(mix(text, bg, 0.07));
        p.drawRoundedRect(tile, 10, 10);
        icons::paint(&p, m_picture, tile.adjusted(9.5, 9.5, -9.5, -9.5), accent);
        const int x = 10 + kTile + 13, wide = w - x - 10;
        const int y = write(big, text, m_title, x, qMax(8, 9 + (kTile - textHeight(big, m_title, wide) - 1 - textHeight(small, m_info, wide)) / 2), wide);
        write(small, muted, m_info, x, y + 1, wide);
    } else if (m_look == Row) {
        write(big, text, m_title, over ? 6 : 0, 10, w - 40);
        icons::paint(&p, QStringLiteral("right"), QRectF(w - 20, (height() - 13) / 2.0, 13, 13), over ? accent : muted);
        if (!over) p.fillRect(QRectF(0, height() - 1, w, 1), border);
    } else if (m_look == Result) {
        int y = write(big, text, m_title, 14, 10, w - 28);
        if (!m_foot.isEmpty()) y = write(small, accent, QFontMetrics(small).elidedText(m_foot, Qt::ElideRight, w - 28), 14, y + 3, w - 28);
        write(small, muted, m_info, 14, y + 3, w - 28);
    } else {
        p.fillRect(QRectF(0, 0, 2, height()), m_here ? accent : border);
        write(big, m_here || over ? text : muted, m_title, 15, 4, w - 17);
    }
}

// ---------------------------------------------------------------------------------------------------------------

StepMark::StepMark(int number, State state, bool byItself, QWidget* parent) : QAbstractButton(parent), m_number(number), m_state(state)
{
    setFixedSize(30, 30);
    setFocusPolicy(byItself ? Qt::NoFocus : Qt::TabFocus);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    if (!byItself) setCursor(Qt::PointingHandCursor);
    setToolTip(byItself ? QStringLiteral("%1 sees automatically that this is done.").arg(QStringLiteral(APP_NAME))
               : state == Done ? QStringLiteral("Ticked off. Click to take the tick away.") : QStringLiteral("Click to tick it off."));
    setAccessibleName(state == Done ? QStringLiteral("Step %1, done").arg(number) : QStringLiteral("Step %1: tick it off").arg(number));
}

void StepMark::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = window()->palette();
    const QColor bg = pal.color(QPalette::Window), text = pal.color(QPalette::WindowText), muted = pal.color(QPalette::PlaceholderText);
    const bool over = underMouse() && cursor().shape() == Qt::PointingHandCursor;
    const QColor ring = m_state == Done ? good(pal) : m_state == Now ? pal.color(QPalette::Highlight) : over || hasFocus() ? link(pal) : mix(text, bg, 0.3);
    p.setPen(QPen(ring, 1.4));
    p.setBrush(m_state == Done ? mix(ring, bg, 0.16) : m_state == Now ? ring : bg);
    p.drawEllipse(QRectF(rect()).adjusted(1, 1, -1, -1));
    if (m_state == Done) return icons::paint(&p, QStringLiteral("check"), QRectF(7.5, 7.5, 15, 15), ring);
    QFont f = font();
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(m_state == Now ? pal.color(QPalette::HighlightedText) : muted);
    p.drawText(rect(), Qt::AlignCenter, QString::number(m_number));
}

// ---------------------------------------------------------------------------------------------------------------

CommandBox::CommandBox(const QString& command, bool forServer, QWidget* parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("guideCode"));
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(15, 7, 8, 7);
    h->setSpacing(2);
    auto* text = new QLabel(command);
    text->setObjectName(QStringLiteral("guideCommand"));
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    h->addWidget(text, 1);
    h->addSpacing(8);
    if (forServer) {
        auto* type = new ToolIcon(QStringLiteral("console"), QStringLiteral("Type it in the console: a session on your server opens, and Enter runs it"));
        type->setText(QStringLiteral("Console"));
        type->setTextBeside(true);
        h->addWidget(type);
        connect(type, &QToolButton::clicked, this, [this, command] { emit consoleWanted(command); });
    }
    auto* copy = new ToolIcon(QStringLiteral("copy"), QStringLiteral("Copy the command"));
    copy->setText(QStringLiteral("Copy"));
    copy->setTextBeside(true);
    h->addWidget(copy);
    connect(copy, &QToolButton::clicked, this, [copy, command] {
        QApplication::clipboard()->setText(command);
        copy->setText(QStringLiteral("Copied"));
        copy->setIconName(QStringLiteral("check"));
        QTimer::singleShot(1600, copy, [copy] {
            copy->setText(QStringLiteral("Copy"));
            copy->setIconName(QStringLiteral("copy"));
        });
    });
}

// ---------------------------------------------------------------------------------------------------------------

NoteBox::NoteBox(core::guide::Block::Kind kind, const QString& text, const QPalette& pal, QWidget* parent) : QFrame(parent)
{
    using core::guide::Block;
    const bool tip = kind == Block::Tip, important = kind == Block::Important;
    const QColor tone = tip ? good(pal) : important ? (dark(pal) ? QColor(0xfb, 0xbf, 0x24) : QColor(0x9a, 0x5b, 0x00)) : link(pal);
    m_back = mix(tone, pal.color(QPalette::Window), dark(pal) ? 0.17 : 0.12);
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(16, 12, 16, 13);
    h->setSpacing(12);
    auto* icon = new QLabel;
    icon->setPixmap(icons::pixmap(tip ? QStringLiteral("tip") : important ? QStringLiteral("alert") : QStringLiteral("info"), tone, 18, devicePixelRatioF()));
    h->addWidget(icon, 0, Qt::AlignTop);
    auto* v = new QVBoxLayout;
    v->setSpacing(2);
    h->addLayout(v, 1);
    auto* head = new QLabel(QStringLiteral("<b style=\"color:%1;\">%2</b>").arg(tone.name(), tip ? QStringLiteral("Tip") : important ? QStringLiteral("Important") : QStringLiteral("Note")));
    auto* words = new QLabel(html(text, pal));
    words->setObjectName(QStringLiteral("guideText"));
    words->setWordWrap(true);
    words->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    v->addWidget(head);
    v->addWidget(words);
    connect(words, &QLabel::linkActivated, this, &NoteBox::linkActivated);
}

void NoteBox::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(m_back);
    p.drawRoundedRect(rect(), 9, 9);
}
