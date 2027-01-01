#include "Bubble.h"

#include "FileIcons.h"
#include "Themes.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QToolButton>

namespace {
QColor color(const char* key)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QString::fromLatin1(key))) : QColor(Qt::gray);
}
// What stands at the bottom of a page: the bubble is above it.
bool atTheBottom(const QWidget* w) { return w->objectName() == QLatin1String("bottomBar") || w->objectName() == QLatin1String("chosenBar"); }
}  // namespace

Bubble::Bubble(QWidget* page) : QFrame(page), m_page(page)
{
    setObjectName(QStringLiteral("bubble"));
    setAttribute(Qt::WA_Hover);
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(14, 9, 9, 9);
    h->setSpacing(9);
    m_sign = new QLabel;
    m_sign->setFixedSize(18, 18);
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("bubbleText"));
    m_text->setTextFormat(Qt::PlainText);
    m_text->setProperty("noPlace", true);      // (the whole bubble leads there, not only its words)
    m_text->setWordWrap(true);
    m_link = new QToolButton;
    m_link->setObjectName(QStringLiteral("link"));
    m_link->setCursor(Qt::PointingHandCursor);
    m_close = new QToolButton;
    m_close->setObjectName(QStringLiteral("tabClose"));
    m_close->setIconSize(QSize(14, 14));
    m_close->setToolTip(QStringLiteral("Close"));
    m_close->setAccessibleName(QStringLiteral("Close"));
    h->addWidget(m_sign, 0, Qt::AlignTop);
    h->addWidget(m_text, 1);
    h->addWidget(m_link, 0, Qt::AlignTop);
    h->addWidget(m_close, 0, Qt::AlignTop);
    connect(m_close, &QToolButton::clicked, this, &QWidget::hide);
    connect(m_link, &QToolButton::clicked, this, &Bubble::follow);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        if (underMouse()) m_timer.start(1500);   // being read
        else hide();
    });
    page->installEventFilter(this);
    hide();
}

Bubble* Bubble::of(const QWidget* page) { return page->findChild<Bubble*>(QStringLiteral("bubble"), Qt::FindDirectChildrenOnly); }

void Bubble::say(QWidget* page, const Says& what)
{
    if (what.text.trimmed().isEmpty()) return clear(page);
    // Nobody sees the page: what went wrong waits until it is looked at, the rest is in its Activity.
    if (!page->isVisible() && what.tone != QLatin1String("err")) return;
    Bubble* b = of(page);
    if (!b) b = new Bubble(page);
    b->start(what);
}

void Bubble::clear(QWidget* page)
{
    if (Bubble* b = of(page)) b->hide();
}

QString Bubble::text() const { return m_says.text; }

void Bubble::follow()
{
    const auto run = m_says.run;
    hide();
    if (run) run();
}

void Bubble::mousePressEvent(QMouseEvent* e)
{
    m_pressed = e->button() == Qt::LeftButton && isWhole();
    e->setAccepted(m_pressed);
}

void Bubble::mouseReleaseEvent(QMouseEvent* e)
{
    if (std::exchange(m_pressed, false) && e->button() == Qt::LeftButton && rect().contains(e->position().toPoint())) follow();
}

int Bubble::stays() const
{
    const int read = int(m_says.text.size()) * 55;
    return m_says.tone == QLatin1String("err") ? qMax(10000, 3000 + read) : m_says.run ? qMax(7000, 2500 + read) : qMax(3500, 1500 + read);
}

void Bubble::start(const Says& what)
{
    m_timer.stop();
    m_says = what;
    m_says.text = what.text.simplified();
    const bool bad = what.tone == QLatin1String("err");
    setProperty("tone", what.tone);
    m_text->setProperty("tone", bad ? what.tone : QString());
    const QString sign = what.tone == QLatin1String("ok") ? QStringLiteral("check") : what.tone.isEmpty() ? QString() : QStringLiteral("alert");
    m_sign->setVisible(!sign.isEmpty());
    if (!sign.isEmpty()) m_sign->setPixmap(icons::pixmap(sign, color(what.tone.toLatin1().constData()), 18, devicePixelRatioF()));
    m_link->setVisible(what.run && !what.action.isEmpty());
    m_link->setText(what.action);
    if (isWhole()) setCursor(Qt::PointingHandCursor);
    else unsetCursor();
    m_close->setCursor(Qt::ArrowCursor);
    m_close->setVisible(bad);
    m_close->setIcon(icons::icon(QStringLiteral("close"), color("err"), 14));
    for (QWidget* w : {static_cast<QWidget*>(this), static_cast<QWidget*>(m_text)}) {
        w->style()->unpolish(w);
        w->style()->polish(w);
    }
    m_text->setText(m_says.text);
    // What it must stay above; found now, the page may have been built since.
    for (QWidget* w : m_page->findChildren<QWidget*>())
        if (atTheBottom(w)) {
            w->removeEventFilter(this);
            w->installEventFilter(this);
        }
    show();
    place();
    raise();
    if (isVisible()) m_timer.start(stays());
}

void Bubble::place()
{
    const int most = qBound(240, m_page->width() - 60, 640);
    layout()->invalidate();
    // As wide as its words in one line, or up to the most in several.
    const int beside = layout()->sizeHint().width() - m_text->sizeHint().width();
    const int words = m_text->fontMetrics().horizontalAdvance(m_text->text()) + 6;
    const int w = qMin(most, words + beside);
    m_text->setMinimumWidth(w - beside);
    resize(w, qMax(layout()->minimumSize().height(), layout()->hasHeightForWidth() ? layout()->heightForWidth(w) : layout()->sizeHint().height()));
    int floor = m_page->height();
    for (const QWidget* b : m_page->findChildren<QWidget*>())
        if (atTheBottom(b) && b->isVisible()) floor = qMin(floor, b->mapTo(m_page, QPoint(0, 0)).y());
    const auto* over = qobject_cast<QWidget*>(m_page->property("bubbleOver").value<QObject*>());   // a part of the page it belongs to
    const int middle = over && over->isVisible() ? over->mapTo(m_page, QPoint(over->width() / 2, 0)).x() : m_page->width() / 2;
    move(qBound(8, middle - width() / 2, qMax(8, m_page->width() - width() - 8)), qMax(8, floor - height() - 14));
}

bool Bubble::eventFilter(QObject* o, QEvent* e)
{
    switch (e->type()) {
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::Show:
    case QEvent::Hide:
        if (!isHidden()) {
            if (o == m_page) place();
            else QTimer::singleShot(0, this, [this] { if (!isHidden()) place(); });   // (the page lays itself out first)
        }
        break;
    default: break;
    }
    return false;
}

void Bubble::showEvent(QShowEvent* e)
{
    QFrame::showEvent(e);
    if (!m_timer.isActive() && !m_says.text.isEmpty()) m_timer.start(stays());   // seen from now on
}

void Bubble::enterEvent(QEnterEvent* e)
{
    QFrame::enterEvent(e);
    m_timer.stop();
}

void Bubble::leaveEvent(QEvent* e)
{
    QFrame::leaveEvent(e);
    m_timer.start(qMin(stays(), 3000));
}

void Bubble::paintEvent(QPaintEvent*)
{
    const bool bad = m_says.tone == QLatin1String("err");
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color(bad ? "err" : "border"), 1));
    p.setBrush(color(bad ? "err_bg" : "card"));
    if (!bad) {   // lifted off the cards behind it, which have the same color
        const QColor c = color("card"), t = color("text");
        const auto mix = [](int a, int b) { return int(a * 0.1 + b * 0.9 + 0.5); };
        p.setBrush(QColor(mix(t.red(), c.red()), mix(t.green(), c.green()), mix(t.blue(), c.blue())));
        const QColor m = color("muted");
        p.setPen(QPen(QColor((m.red() + c.red()) / 2, (m.green() + c.green()) / 2, (m.blue() + c.blue()) / 2), 1));
    }
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
}
