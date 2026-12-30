#include "TerminalItem.h"

#include <QFont>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGTexture>
#include <cmath>

TerminalItem::TerminalItem(QQuickItem* parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    setFlag(ItemAcceptsInputMethod);
    setActiveFocusOnTab(true);
    connect(this, &TerminalItem::colorsChanged, this, &TerminalItem::applyColors);
    m_narrower.setSingleShot(true);
    m_narrower.setInterval(250);
    connect(&m_narrower, &QTimer::timeout, this, [this] { fit(); redraw(); });
}

void TerminalItem::setConsole(PhoneConsole* c)
{
    if (c == m_console) return;
    if (m_console) m_console->disconnect(this);
    m_console = c;
    if (c) connect(c, &PhoneConsole::screenChanged, this, &TerminalItem::redraw);
    applyFont();
    applyColors();
    emit consoleChanged();
}

void TerminalItem::setFontSize(int s)
{
    s = qBound(8, s, 32);
    if (s == m_fontSize) return;
    m_fontSize = s;
    applyFont();
    emit fontSizeChanged();
}

void TerminalItem::applyFont()
{
    if (!m_console) return;
    QFont f(QStringLiteral("JetBrains Mono"));
    f.setPixelSize(m_fontSize);
    f.setStyleHint(QFont::Monospace);
    // One letter per cell: no pairs drawn as one sign, and the letters' widths not rounded to whole pixels.
    f.setStyleStrategy(QFont::PreferAntialias);
    f.setFeature("liga", 0);
    f.setFeature("calt", 0);
    f.setHintingPreference(QFont::PreferNoHinting);
    m_console->terminal().setFont(f, true);
    fit();
    redraw();
}

void TerminalItem::applyColors()
{
    if (m_console) m_console->terminal().setColors(m_text, m_back, m_selection);
}

void TerminalItem::fit()
{
    if (!m_console || width() < 40 || height() < 40) return;
    if (m_console->terminal().fitInto(size())) m_console->resized();
}

void TerminalItem::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    if (now.size() == before.size()) return;
    // A narrower terminal cuts its lines (the rest is kept beside the screen), and a phone that's turned gives sizes in
    // between: only one that stays.
    // Before a session starts there's nothing to cut, and it starts with the size there is.
    if (m_console && m_console->state() != QLatin1String("closed") &&
        m_console->terminal().columnsIn(now.size()) < m_console->terminal().columns()) {
        m_narrower.start();
    } else {
        m_narrower.stop();
        fit();
    }
    redraw();
}

qreal TerminalItem::lineHeight() const { return m_console ? m_console->terminal().cellHeight() : 16; }
int TerminalItem::scrollable() const { return m_console ? m_console->terminal().canScrollBack() : 0; }
int TerminalItem::scrolled() const { return m_console ? m_console->terminal().scrolledBack() : 0; }
bool TerminalItem::wholeScreen() const { return m_console && m_console->terminal().usesWholeScreen(); }

qreal TerminalItem::cellWidth() const { return m_console ? m_console->terminal().cellWidth() : 8; }
int TerminalItem::wider() const { return m_console ? m_console->terminal().widest() - m_console->terminal().columns() : 0; }
int TerminalItem::side() const { return m_console ? m_console->terminal().side() : 0; }

void TerminalItem::scrollTo(int linesBack)
{
    if (m_console) m_console->terminal().scrollBy(linesBack - scrolled());
}

void TerminalItem::sideTo(int column)
{
    if (m_console) m_console->terminal().setSide(column);
}

void TerminalItem::selectWordAt(qreal x, qreal y)
{
    if (!m_console) return;
    TerminalScreen& t = m_console->terminal();
    m_from = t.cellAtPoint(QPointF(x, y));
    t.selectWord(m_from);
    if (!t.hasSelection()) t.select(m_from, m_from);
}

void TerminalItem::extendSelectionTo(qreal x, qreal y)
{
    if (!m_console || m_from.x() < 0) return;
    m_console->terminal().select(m_from, m_console->terminal().cellAtPoint(QPointF(x, y)));
}

void TerminalItem::selectNothing()
{
    m_from = QPoint(-1, -1);
    if (m_console) m_console->terminal().selectNothing();
}

void TerminalItem::redraw()
{
    const int more = wider();
    if (side() > more) return sideTo(more);   // the long line has gone out of view (this is called again then)
    polish();
    if (scrollable() != m_wasScrollable || scrolled() != m_wasScrolled || wholeScreen() != m_wasWhole || more != m_wasWider || side() != m_wasSide) {
        m_wasWider = more;
        m_wasSide = side();
        m_wasScrollable = scrollable();
        m_wasScrolled = scrolled();
        m_wasWhole = wholeScreen();
        emit scrollChanged();
    }
}

void TerminalItem::updatePolish()
{
    if (!m_console || width() < 1 || height() < 1) return;
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const QSize size(int(std::ceil(width() * dpr)), int(std::ceil(height() * dpr)));
    if (m_picture.size() != size) m_picture = QImage(size, QImage::Format_RGB32);
    m_picture.setDevicePixelRatio(dpr);
    QPainter p(&m_picture);
    p.setRenderHint(QPainter::TextAntialiasing);
    m_console->terminal().paint(p, boundingRect(), hasActiveFocus());
    p.end();
    m_fresh = true;
    update();
}

QSGNode* TerminalItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData*)
{
    auto* node = static_cast<QSGImageNode*>(old);
    if (m_picture.isNull() || !window()) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = window()->createImageNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Nearest);
        m_fresh = true;
    }
    if (m_fresh) {
        node->setTexture(window()->createTextureFromImage(m_picture, QQuickWindow::TextureIsOpaque));
        m_fresh = false;
    }
    // The picture is a whole number of the screen's pixels: shown at exactly that size, so no letter is blurred.
    node->setRect(QRectF(QPointF(0, 0), m_picture.deviceIndependentSize()));
    return node;
}

// ---------------------------------------------------------------------------------------------------------------
// Typing

QVariant TerminalItem::inputMethodQuery(Qt::InputMethodQuery q) const
{
    switch (q) {
    case Qt::ImEnabled: return true;
    case Qt::ImHints:
        return int(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase | Qt::ImhSensitiveData | Qt::ImhNoTextHandles | Qt::ImhMultiLine);
    case Qt::ImSurroundingText:
    case Qt::ImCurrentSelection:
    case Qt::ImTextBeforeCursor:
    case Qt::ImTextAfterCursor: return QString();
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition:
    case Qt::ImAbsolutePosition: return 0;
    case Qt::ImCursorRectangle: return QRectF(0, height() - lineHeight(), 1, lineHeight());
    // Together with ImhMultiLine a plain Enter. "Return" becomes Android's "Done", which closes the keyboard each time.
    case Qt::ImEnterKeyType: return int(Qt::EnterKeyDefault);
    default: return QQuickItem::inputMethodQuery(q);
    }
}

void TerminalItem::inputMethodEvent(QInputMethodEvent* e)
{
    e->accept();
    if (!m_console) return;
    // Text the keyboard takes back before the cursor (its Backspace, when it isn't composing).
    if (e->replacementLength() > 0 && e->commitString().isEmpty() && e->preeditString().isEmpty() && m_composing.isEmpty()) {
        const int before = qMin(-qMin(0, e->replacementStart()), e->replacementLength());
        for (int i = 0; i < before; ++i) m_console->pressed(Qt::Key_Backspace, {}, {});
        return;
    }
    // What the word was, and what it is now: only the difference goes to the server.
    const QString now = e->commitString() + e->preeditString();
    int same = 0;
    while (same < now.size() && same < m_composing.size() && now.at(same) == m_composing.at(same)) ++same;
    for (int i = int(m_composing.size()); i > same; --i) m_console->pressed(Qt::Key_Backspace, {}, {});
    m_console->typed(now.mid(same));
    m_composing = e->preeditString();
}

void TerminalItem::keyPressEvent(QKeyEvent* e)
{
    // Android's Back goes through the app, and the volume keys stay the phone's.
    if (!m_console || e->key() == Qt::Key_Back || e->key() == Qt::Key_VolumeUp || e->key() == Qt::Key_VolumeDown || e->key() == Qt::Key_Menu) {
        e->ignore();
        return;
    }
    settle();
    m_console->pressed(e->key(), e->modifiers(), e->text());
    e->accept();
}

void TerminalItem::settle()
{
    if (m_composing.isEmpty()) return;
    // The keyboard gives the word as it stands (nothing new to send), and starts a new one.
    QGuiApplication::inputMethod()->commit();
    m_composing.clear();
}

void TerminalItem::focusInEvent(QFocusEvent* e)
{
    QQuickItem::focusInEvent(e);
    redraw();
}

void TerminalItem::focusOutEvent(QFocusEvent* e)
{
    QQuickItem::focusOutEvent(e);
    m_composing.clear();
    redraw();
}
