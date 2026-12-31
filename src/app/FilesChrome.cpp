#include "FilesChrome.h"

#include "FileIcons.h"
#include "FileViews.h"
#include "ReadOnly.h"
#include "Themes.h"
#include "core/Format.h"

#include <QDropEvent>
#include <QMimeData>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QStyle>
#include <QStyleOptionTab>
#include <QTimer>

// ---------------------------------------------------------------------------------------------------------------

QIcon PopMenu::picture(const QString& name, bool danger)
{
    const QPalette pal = QApplication::palette();
    const themes::Theme* t = themes::now();
    return icons::icon(name, danger && t ? QColor(t->c(QStringLiteral("err"))) : t ? QColor(t->c(QStringLiteral("text"))) : pal.color(QPalette::Text), 16);
}

PopMenu* PopMenu::sub(const QString& title, const QString& icon)
{
    auto* m = new PopMenu(this);
    m->setTitle(title);
    if (!icon.isEmpty()) m->setIcon(picture(icon));
    addMenu(m);
    return m;
}

QAction* PopMenu::add(const QString& icon, const QString& text, std::function<void()> run, const QKeySequence& keys, bool danger)
{
    QAction* a = addAction(text, this, [run = std::move(run)] { run(); });
    if (!icon.isEmpty()) a->setIcon(picture(icon, danger));
    if (!keys.isEmpty()) a->setShortcut(keys);   // shown; the page's own command has it
    return a;
}

void PopMenu::paintEvent(QPaintEvent* e)
{
    QMenu::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QList<QAction*> all = actions();
    for (QAction* a : all) {
        if (!a->property("padlock").toBool()) continue;
        const QRect r = actionGeometry(a);
        const bool chosen = a == activeAction() && a->isEnabled();       // (on the blue of the row pointed at)
        icons::paint(&p, QStringLiteral("lock"), QRectF(r.right() - 24, r.center().y() - 7, 15, 15), chosen ? palette().color(QPalette::HighlightedText) : ReadOnly::color());
    }
}

void PopMenu::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton || !rect().contains(e->position().toPoint())) QMenu::mousePressEvent(e);
}

void PopMenu::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) QMenu::mouseReleaseEvent(e);
}

// ---------------------------------------------------------------------------------------------------------------

ToolIcon::ToolIcon(const QString& name, const QString& tip, QWidget* parent) : QToolButton(parent), m_name(name)
{
    setObjectName(QStringLiteral("fileTool"));
    setToolTip(tip);
    if (!tip.isEmpty()) setAccessibleName(tip.section(QStringLiteral(" ("), 0, 0));
    setFocusPolicy(Qt::TabFocus);   // a click on it leaves the keys with the list
    connect(this, &QObject::objectNameChanged, this, [this] { redraw(); });   // (its style goes by it)
    redraw();
}

void ToolIcon::setIconName(const QString& name)
{
    if (name == m_name) return;
    m_name = name;
    redraw();
}

void ToolIcon::setSize(int px)
{
    m_px = px;
    redraw();
}

void ToolIcon::setTextBeside(bool on)
{
    if (on == (toolButtonStyle() == Qt::ToolButtonTextBesideIcon)) return;
    setToolButtonStyle(on ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    redraw();
}

void ToolIcon::setMenuArrow(bool on)
{
    m_arrow = on;
    setProperty("arrow", on);   // (its style leaves the room)
    update();
}

void ToolIcon::paintEvent(QPaintEvent* e)
{
    // A theme change tells the widgets one after another, and the window's own colors can be the last to come.
    if (m_drawnFor != window()->palette().cacheKey()) redraw();
    QToolButton::paintEvent(e);
    if (!m_arrow || toolButtonStyle() == Qt::ToolButtonIconOnly) return;
    QPainter p(this);
    icons::paint(&p, QStringLiteral("down"), QRectF(width() - 21, height() / 2.0 - 6.5, 13, 13), window()->palette().color(QPalette::PlaceholderText));
}

void ToolIcon::setDanger(bool on)
{
    m_danger = on;
    setProperty("danger", on);
    redraw();
}

void ToolIcon::changeEvent(QEvent* e)
{
    QToolButton::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) redraw();
}

void ToolIcon::checkStateSet()
{
    QToolButton::checkStateSet();
    redraw();
}

void ToolIcon::nextCheckState()
{
    QToolButton::nextCheckState();
    redraw();
}

void ToolIcon::redraw()
{
    const QPalette pal = window()->palette();
    m_drawnFor = pal.cacheKey();
    QColor c = pal.color(QPalette::Text);
    if (isCheckable() && isChecked()) c = icons::colorOf(core::files::Kind::Folder, pal);
    if (m_danger) c = pal.color(QPalette::Base).lightnessF() < 0.5 ? QColor(0xff, 0x8a, 0x8a) : QColor(0xc6, 0x28, 0x28);
    if (objectName() == QLatin1String("primary")) c = pal.color(QPalette::HighlightedText);
    QColor off = pal.color(QPalette::PlaceholderText);
    off.setAlphaF(0.55f);
    // A text beside it has a little room to the icon, which Qt doesn't leave: the picture is that much wider.
    const int wide = m_px + (toolButtonStyle() == Qt::ToolButtonTextBesideIcon ? 6 : 0);
    QIcon i;
    for (const qreal scale : {1.0, 1.25, 1.5, 2.0, 3.0})
        for (const bool on : {true, false}) {
            QPixmap pm(QSize(qRound(wide * scale), qRound(m_px * scale)));
            pm.setDevicePixelRatio(scale);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.drawPixmap(QPointF(0, 0), icons::pixmap(m_name, on ? c : off, m_px, scale));
            p.end();
            i.addPixmap(pm, on ? QIcon::Normal : QIcon::Disabled);
        }
    setIconSize(QSize(wide, m_px));
    setIcon(i);
}

// ---------------------------------------------------------------------------------------------------------------

ElideLabel::ElideLabel(Qt::TextElideMode mode, QWidget* parent) : QLabel(parent), m_mode(mode)
{
    setTextFormat(Qt::PlainText);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

QSize ElideLabel::sizeHint() const { return QSize(fontMetrics().horizontalAdvance(text()) + 4, fontMetrics().height() + 4); }
QSize ElideLabel::minimumSizeHint() const { return QSize(qMin(40, sizeHint().width()), sizeHint().height()); }

void ElideLabel::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    const QString shown = fontMetrics().elidedText(text(), m_mode, contentsRect().width());
    if (toolTip().isEmpty() != (shown == text())) setToolTip(shown == text() ? QString() : text());
    p.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, foregroundRole()));
    p.drawText(contentsRect(), int(alignment()), shown);
}

// ---------------------------------------------------------------------------------------------------------------

ServerButton::ServerButton(bool card, QWidget* parent) : QAbstractButton(parent), m_card(card)
{
    setObjectName(QStringLiteral("serverButton"));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(card ? QSizePolicy::Expanding : QSizePolicy::Preferred, QSizePolicy::Fixed);
    setToolTip(QStringLiteral("The server: connect, change or add one, and how it is doing"));
}

void ServerButton::setServer(const QString& name, const QString& sub, const QString& tone)
{
    if (name == m_name && sub == m_sub && tone == m_tone) return;
    m_name = name;
    m_sub = sub;
    m_tone = tone;
    setAccessibleName(name + QStringLiteral(", ") + (m_locked ? lockWords() : sub));
    updateGeometry();
    update();
}

void ServerButton::setLocked(bool on)
{
    if (on == m_locked) return;
    m_locked = on;
    setAccessibleName(m_name + QStringLiteral(", ") + (m_locked ? lockWords() : m_sub));
    updateGeometry();
    update();
}

// "Read Only", and on the card how it is connected after it.
QString ServerButton::lockWords() const { return QStringLiteral("Read Only") + (m_card && !m_sub.isEmpty() ? QStringLiteral(", ") + m_sub.left(1).toLower() + m_sub.mid(1) : QString()); }

QSize ServerButton::sizeHint() const
{
    const QFontMetrics fm(font());
    if (m_card) return QSize(180, 2 * fm.height() + 18);
    if (m_locked) return QSize(fm.horizontalAdvance(m_name) + 8 + fm.horizontalAdvance(lockWords()) + 38 + 17, fm.height() + 14);
    return QSize(fm.horizontalAdvance(m_name) + (m_sub.isEmpty() ? 0 : fm.horizontalAdvance(m_sub) + 10) + 66, fm.height() + 14);
}

QSize ServerButton::minimumSizeHint() const { return QSize(m_card ? 120 : 90, sizeHint().height()); }

void ServerButton::enterEvent(QEnterEvent* e)
{
    QAbstractButton::enterEvent(e);
    update();
}

void ServerButton::leaveEvent(QEvent* e)
{
    QAbstractButton::leaveEvent(e);
    update();
}

void ServerButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = window()->palette();
    const bool over = underMouse() || isDown();
    const QColor amber = ReadOnly::color();
    p.setPen(QPen(hasFocus() ? pal.color(QPalette::Highlight) : m_locked ? (over ? amber : ReadOnly::edge()) : over ? pal.color(QPalette::PlaceholderText) : pal.color(QPalette::Mid), 1));
    p.setBrush(m_locked ? ReadOnly::ground() : m_card ? fileviews::hoverColor(pal) : pal.color(QPalette::Button));
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const double radius = m_card ? 10 : r.height() / 2;
    p.drawRoundedRect(r, radius, radius);
    const bool dark = pal.color(QPalette::Base).lightnessF() < 0.5;
    const QColor dot = m_tone == QLatin1String("ok") ? (dark ? QColor(0x4a, 0xde, 0x80) : QColor(0x16, 0x8a, 0x44))
                       : m_tone == QLatin1String("err") ? (dark ? QColor(0xf8, 0x71, 0x71) : QColor(0xc6, 0x28, 0x28))
                                                        : pal.color(QPalette::PlaceholderText);
    if (m_locked) {
        icons::paint(&p, QStringLiteral("lock"), QRectF(m_card ? 9 : 15, r.center().y() - 8, 16, 16), amber);
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        p.drawEllipse(QPointF(m_card ? 16 : 17, r.center().y()), 4, 4);
    }
    const bool arrow = m_card || !m_locked;                   // (the amber pill is its name and what it is: the hand says it opens)
    if (arrow) icons::paint(&p, QStringLiteral("down"), QRectF(width() - (m_card ? 27 : 29), r.center().y() - 7, 14, 14), pal.color(QPalette::PlaceholderText));
    const int left = !m_locked ? 30 : m_card ? 32 : 38, right = width() - (arrow ? 34 : 15);
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    const QFontMetrics fm(font()), bm(bold);
    if (m_card) {
        p.setFont(bold);
        p.setPen(pal.color(QPalette::Text));
        p.drawText(QRect(left, height() / 2 - fm.height(), right - left, fm.height()), Qt::AlignVCenter | Qt::AlignLeft, bm.elidedText(m_name, Qt::ElideRight, right - left));
        p.setFont(font());
        p.setPen(m_locked ? amber : pal.color(QPalette::PlaceholderText));
        QString sub = m_locked ? lockWords() : m_sub;
        if (m_locked && fm.horizontalAdvance(sub) > right - left) sub = QStringLiteral("Read Only");   // the one thing to know, whole
        p.drawText(QRect(left, height() / 2, right - left, fm.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(sub, Qt::ElideRight, right - left));
        return;
    }
    p.setPen(pal.color(QPalette::Text));
    p.setFont(font());
    const int words = m_locked ? fm.horizontalAdvance(lockWords()) + 8 : 0;                 // (these stay: a long name is shortened)
    const QString name = fm.elidedText(m_name, Qt::ElideRight, qMax(24, right - left - words));
    p.drawText(QRect(left, 0, right - left, height()), Qt::AlignVCenter | Qt::AlignLeft, name);
    const int at = left + fm.horizontalAdvance(name) + 8;
    if (right - at < 30) return;
    p.setPen(m_locked ? amber : pal.color(QPalette::PlaceholderText));
    p.drawText(QRect(at, 0, right - at + 2, height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(m_locked ? lockWords() : m_sub, Qt::ElideRight, right - at + 2));
}

// ---------------------------------------------------------------------------------------------------------------

SearchBox::SearchBox(QWidget* parent) : QLineEdit(parent)
{
    setObjectName(QStringLiteral("fileSearch"));
    m_glass = addAction(QIcon(), QLineEdit::LeadingPosition);
    setClearButtonEnabled(true);
    m_keys = new QLabel(this);
    m_keys->setObjectName(QStringLiteral("keyHint"));
    m_keys->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_keys->hide();                                       // (a field without a key hint showed an empty box)
    connect(this, &QLineEdit::textChanged, this, [this](const QString& t) { m_keys->setVisible(t.isEmpty() && !m_keys->text().isEmpty() && width() > 230); });
    redraw();
}

void SearchBox::setKeyHint(const QString& keys)
{
    m_keys->setText(keys);
    m_keys->adjustSize();
    m_keys->setVisible(!keys.isEmpty() && text().isEmpty() && width() > 230);
}

void SearchBox::changeEvent(QEvent* e)
{
    QLineEdit::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) QTimer::singleShot(0, this, [this] { redraw(); });   // (the window's colors come last)
}

void SearchBox::redraw()
{
    if (m_glass) m_glass->setIcon(icons::icon(QStringLiteral("search"), window()->palette().color(QPalette::PlaceholderText), 16));
}

void SearchBox::resizeEvent(QResizeEvent* e)
{
    QLineEdit::resizeEvent(e);
    m_keys->adjustSize();
    m_keys->move(width() - m_keys->width() - 9, (height() - m_keys->height()) / 2);
    m_keys->setVisible(!m_keys->text().isEmpty() && text().isEmpty() && width() > 230);
}

// ---------------------------------------------------------------------------------------------------------------

namespace {
// Tabs of one width, as in a browser: opening a folder doesn't move the × and the + about. They get narrower before any
// is out of sight.
class FolderTabs : public QTabBar {
public:
    using QTabBar::QTabBar;
    int over = -1;                                // what is dragged would be let go on this one

protected:
    void paintEvent(QPaintEvent* e) override
    {
        QTabBar::paintEvent(e);
        if (over < 0 || over >= count()) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(window()->palette().color(QPalette::Highlight), 2));
        p.drawRoundedRect(QRectF(tabRect(over)).adjusted(2, 2, -3, -2), 7, 7);
    }
    QSize tabSizeHint(int) const override { return QSize(210, tabHeight()); }
    QSize minimumTabSizeHint(int) const override { return QSize(72, tabHeight()); }
    int tabHeight() const { return fontMetrics().height() + 22; }   // with a × in the tab and without one
    // The name right after the icon. The style centres it in what is left of the tab, so it is made as wide as that.
    void initStyleOption(QStyleOptionTab* o, int i) const override
    {
        QTabBar::initStyleOption(o, i);
        const int all = style()->subElementRect(QStyle::SE_TabBarTabText, o, this).width();
        o->text = FileTabs::shortened(tabText(i), fontMetrics(), all);
        const int room = all - fontMetrics().size(Qt::TextShowMnemonic, o->text).width();
        const int blank = fontMetrics().horizontalAdvance(QChar(0x00A0));
        if (blank > 0 && room > blank) o->text += QString(room / blank, QChar(0x00A0));
    }
};
}  // namespace

// "Media Server (4)" in a narrow tab: "Med… (4)". The number tells it from the others, so it is never what goes.
QString FileTabs::shortened(const QString& text, const QFontMetrics& fm, int width)
{
    static const QRegularExpression number(QStringLiteral(" \\(\\d+\\)$"));
    const QRegularExpressionMatch m = number.match(text);
    if (!m.hasMatch() || fm.size(Qt::TextShowMnemonic, text).width() <= width) return fm.elidedText(text, Qt::ElideRight, width, Qt::TextShowMnemonic);
    const QString end = m.captured(), name = fm.elidedText(text.left(m.capturedStart()), Qt::ElideRight, width - fm.horizontalAdvance(end), Qt::TextShowMnemonic);
    return name.size() > 1 ? name + end : end.trimmed();      // (no room for a letter of the name: the number alone)
}

FileTabs::FileTabs(QWidget* parent) : QWidget(parent)
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    m_bar = new FolderTabs;
    m_bar->setObjectName(QStringLiteral("fileTabs"));
    m_bar->setMovable(true);
    m_bar->setExpanding(false);
    m_bar->setDrawBase(false);
    m_bar->setElideMode(Qt::ElideRight);
    m_bar->setUsesScrollButtons(true);
    m_bar->setIconSize(QSize(16, 16));
    m_bar->setFocusPolicy(Qt::NoFocus);
    m_bar->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_bar->installEventFilter(this);
    h->addWidget(m_bar);
    m_plus = new ToolIcon(QStringLiteral("plus"), QStringLiteral("New Tab (Ctrl+T)"));
    h->addWidget(m_plus);
    h->addStretch(1);
    connect(m_bar, &QTabBar::currentChanged, this, [this](int i) {
        redrawIcons();
        emit currentChanged(i);
    });
    connect(m_bar, &QTabBar::tabMoved, this, [this](int from, int to) {
        m_icons.move(from, to);
        emit moved(from, to);
    });
    connect(m_plus, &QToolButton::clicked, this, &FileTabs::newWanted);
}

int FileTabs::add(const QString& text, const QString& tip)
{
    m_icons << QStringLiteral("folder");
    const int i = m_bar->addTab(text);
    m_bar->setTabToolTip(i, tip);
    auto* close = new ToolIcon(QStringLiteral("close"), m_closeTip);
    close->setObjectName(QStringLiteral("tabClose"));
    close->setSize(13);
    close->setFocusPolicy(Qt::NoFocus);
    connect(close, &QToolButton::clicked, this, [this, close] {
        for (int t = 0; t < m_bar->count(); ++t)
            if (m_bar->tabButton(t, QTabBar::RightSide) == close) {
                emit closeWanted(t);
                return;
            }
    });
    m_bar->setTabButton(i, QTabBar::RightSide, close);
    redrawIcons();
    fitCloseButtons();
    return i;
}

void FileTabs::setText(int i, const QString& text, const QString& tip, const QString& icon)
{
    if (i < 0 || i >= m_bar->count()) return;
    QString shown = text;
    m_bar->setTabText(i, shown.replace(QLatin1Char('&'), QStringLiteral("&&")));   // a name's & is no shortcut
    m_bar->setTabToolTip(i, tip);
    m_icons[i] = icon;
    redrawIcons();
}

void FileTabs::remove(int i)
{
    if (i < 0 || i >= m_bar->count()) return;
    m_icons.removeAt(i);
    m_bar->removeTab(i);
    redrawIcons();
    fitCloseButtons();
}

void FileTabs::setDrops(std::function<bool(int, const QMimeData*)> takes, std::function<void(int, const QMimeData*, Qt::DropAction)> onDrop,
                        std::function<Qt::DropAction(const QMimeData*, Qt::KeyboardModifiers)> action)
{
    m_takes = std::move(takes);
    m_onDrop = std::move(onDrop);
    m_action = std::move(action);
    m_bar->setAcceptDrops(true);
    m_wait.setSingleShot(true);
    m_wait.setInterval(700);
    connect(&m_wait, &QTimer::timeout, this, [this] { if (m_over >= 0) m_bar->setCurrentIndex(m_over); });
}

void FileTabs::setOver(int i)
{
    if (i == m_over) return;
    m_over = i;
    static_cast<FolderTabs*>(m_bar)->over = i;
    m_bar->update();
    if (i >= 0 && i != m_bar->currentIndex()) m_wait.start();
    else m_wait.stop();
}

bool FileTabs::dragEvent(QEvent* e)
{
    if (e->type() == QEvent::DragLeave) {
        setOver(-1);
        return true;
    }
    auto* d = static_cast<QDropEvent*>(e);        // (enter and move are drops, too)
    const int i = m_bar->tabAt(d->position().toPoint());
    const bool takes = i >= 0 && m_takes(i, d->mimeData());
    if (e->type() == QEvent::Drop) {
        setOver(-1);
        if (!takes) {
            e->ignore();
            return true;
        }
        const Qt::DropAction a = m_action(d->mimeData(), d->modifiers());
        d->setDropAction(a);
        d->accept();
        m_onDrop(i, d->mimeData(), a);
        return true;
    }
    setOver(takes ? i : -1);
    if (e->type() == QEvent::DragEnter) {         // the first tab under the pointer may refuse it, the next one not
        d->acceptProposedAction();
    } else if (takes) {
        d->setDropAction(m_action(d->mimeData(), d->modifiers()));
        d->accept();
    } else {
        d->ignore();
    }
    return true;
}

// The only tab can't be closed: it has no ×.
void FileTabs::fitCloseButtons()
{
    for (int i = 0; i < m_bar->count(); ++i)
        if (QWidget* b = m_bar->tabButton(i, QTabBar::RightSide)) b->setVisible(m_always || m_bar->count() > 1);
}

void FileTabs::setFaint(int i, bool on)
{
    if (i < 0 || i >= m_bar->count() || m_bar->tabData(i).toBool() == on) return;
    m_bar->setTabData(i, on);
    m_bar->setTabTextColor(i, on ? window()->palette().color(QPalette::PlaceholderText) : QColor());
    redrawIcons();
}

void FileTabs::redrawIcons()
{
    const QColor on = icons::colorOf(core::files::Kind::Folder, window()->palette()), off = window()->palette().color(QPalette::PlaceholderText);
    for (int i = 0; i < m_bar->count(); ++i) m_bar->setTabIcon(i, icons::icon(m_icons.value(i), i == m_bar->currentIndex() && !m_bar->tabData(i).toBool() ? on : off, 16));
}

void FileTabs::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) QTimer::singleShot(0, this, [this] { redrawIcons(); });
}

void FileTabs::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    // A tab that came, or got its name, while the page was hidden: the bar lays its tabs out only now, and the row
    // still has its old width.
    QTimer::singleShot(0, this, [this] {
        m_bar->updateGeometry();
        layout()->invalidate();
        layout()->activate();
    });
}

bool FileTabs::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_bar && m_onDrop && (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove || e->type() == QEvent::DragLeave || e->type() == QEvent::Drop)) return dragEvent(e);
    if (o == m_bar && e->type() == QEvent::MouseButtonRelease) {
        const auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() == Qt::MiddleButton) {
            const int i = m_bar->tabAt(me->position().toPoint());
            if (i >= 0 && (m_always || m_bar->count() > 1)) emit closeWanted(i);
            return true;
        }
    }
    if (o == m_bar && e->type() == QEvent::ContextMenu) {
        const auto* ce = static_cast<QContextMenuEvent*>(e);
        if (const int i = m_bar->tabAt(ce->pos()); i >= 0) emit menuWanted(i, ce->globalPos());
        return true;
    }
    return QWidget::eventFilter(o, e);
}

// ---------------------------------------------------------------------------------------------------------------

ChosenBar::ChosenBar(QWidget* over) : QFrame(over), m_over(over)
{
    setObjectName(QStringLiteral("chosenBar"));
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(20, 8, 10, 8);
    m_row->setSpacing(4);
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("value"));
    m_row->addWidget(m_text);
    m_row->addSpacing(8);
    over->installEventFilter(this);
    hide();
}

ToolIcon* ChosenBar::add(const QString& icon, const QString& text, std::function<void()> run)
{
    auto* b = new ToolIcon(icon);
    b->setText(text);
    b->setTextBeside(true);
    b->setProperty("label", text);
    connect(b, &QToolButton::clicked, this, [run] { run(); });
    m_row->addWidget(b);
    m_buttons << b;
    return b;
}

void ChosenBar::finish(std::function<void()> none)
{
    m_row->addSpacing(4);
    auto* b = new ToolIcon(QStringLiteral("close"), QStringLiteral("Choose Nothing (Esc)"));
    connect(b, &QToolButton::clicked, this, [none] { none(); });
    m_row->addWidget(b);
}

void ChosenBar::place()
{
    for (ToolIcon* b : std::as_const(m_buttons)) b->setTextBeside(true);
    m_row->activate();
    if (sizeHint().width() > m_over->width() - 24)
        for (ToolIcon* b : std::as_const(m_buttons)) {
            b->setTextBeside(false);
            b->setToolTip(b->property("label").toString());
        }
    m_row->activate();
    const QSize s = sizeHint();
    setGeometry(qMax(4, (m_over->width() - s.width()) / 2), m_over->height() - s.height() - 16 - m_lift, qMin(s.width(), m_over->width() - 8), s.height());
    raise();
}

void ChosenBar::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = window()->palette();
    // A shade more than a card, so that it stands out from what it floats over.
    const QColor card = pal.color(QPalette::Button), text = pal.color(QPalette::Text);
    const auto mix = [](int a, int b) { return (a * 93 + b * 7) / 100; };
    p.setPen(QPen(pal.color(QPalette::Mid), 1));
    p.setBrush(QColor(mix(card.red(), text.red()), mix(card.green(), text.green()), mix(card.blue(), text.blue())));
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
}

bool ChosenBar::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_over && e->type() == QEvent::Resize && isVisibleTo(m_over)) place();
    return QFrame::eventFilter(o, e);
}
