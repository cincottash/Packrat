#include "TerminalWidget.h"

#include "MenuHelp.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFontInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QWheelEvent>

#include <utility>

namespace {
constexpr int kSideRoom = 8;   // under the last row, for the scroll bar

QFont terminalFont(int points)
{
    QFont font(QStringLiteral("Cascadia Mono"));
    if (!QFontInfo(font).fixedPitch()) font = QFont(QStringLiteral("Consolas"));
    font.setStyleHint(QFont::Monospace);
    font.setPointSizeF(points);
    return font;
}
}

TerminalWidget::TerminalWidget(QWidget* parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_InputMethodEnabled, false);
    setCursor(Qt::IBeamCursor);
    m_term.setFont(terminalFont(10));
    // Sideways, for lines that came while the window was wider. It has its room under the last row, so nothing jumps
    // (and the server isn't told another size) when it comes.
    m_side = new QScrollBar(Qt::Horizontal, this);
    m_side->setObjectName(QStringLiteral("terminalSide"));
    m_side->setCursor(Qt::ArrowCursor);
    m_side->setFocusPolicy(Qt::NoFocus);
    m_side->hide();
    connect(m_side, &QScrollBar::valueChanged, this, [this](int v) { m_term.setSide(v); });
    m_term.changed = [this] {
        update();
        fitSide();
    };
    m_term.send = [this](const QByteArray& d) { emit send(d); };
    m_term.titleChanged = [this](const QString& t) { emit titleChanged(t); };
    m_term.bell = [] { QApplication::beep(); };
}

void TerminalWidget::setTextSize(int points)
{
    m_term.setFont(terminalFont(points));
    fit();
}

void TerminalWidget::fit()
{
    if (m_term.fitInto(QSizeF(width(), height() - kSideRoom))) emit sizeChanged(m_term.columns(), m_term.rows());
    fitSide();
}

void TerminalWidget::fitSide()
{
    const int more = m_term.widest() - m_term.columns();
    if (m_term.side() > more) return m_term.setSide(more);    // (which comes back here)
    const QSignalBlocker quiet(m_side);
    m_side->setRange(0, more);
    m_side->setPageStep(m_term.columns());
    m_side->setSingleStep(4);
    m_side->setValue(m_term.side());
    m_side->setGeometry(2, height() - m_side->sizeHint().height(), width() - 4, m_side->sizeHint().height());
    m_side->setVisible(more > 0);
}

void TerminalWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    m_term.paint(p, rect(), hasFocus());
}

void TerminalWidget::resizeEvent(QResizeEvent*) { fit(); }

bool TerminalWidget::event(QEvent* e)
{
    // Tab and Shift+Tab belong to the terminal (completion in the shell), not to moving between controls.
    if (e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if ((k->key() == Qt::Key_Tab || k->key() == Qt::Key_Backtab) && (k->modifiers() & Qt::ControlModifier)) {   // the next session's tab
            e->ignore();
            return false;
        }
        if (k->key() == Qt::Key_Tab || k->key() == Qt::Key_Backtab) {
            keyPressEvent(k);
            return true;
        }
    }
    if (e->type() == QEvent::ShortcutOverride) {   // keys the terminal needs win over the app's shortcuts
        auto* k = static_cast<QKeyEvent*>(e);
        const bool ctrlShift = (k->modifiers() & Qt::ControlModifier) && (k->modifiers() & Qt::ShiftModifier);
        if ((k->modifiers() & Qt::ControlModifier) && !ctrlShift && k->key() >= Qt::Key_A && k->key() <= Qt::Key_Z) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void TerminalWidget::keyPressEvent(QKeyEvent* e)
{
    const Qt::KeyboardModifiers m = e->modifiers();
    if ((m & Qt::ControlModifier) && (m & Qt::ShiftModifier)) {
        if (e->key() == Qt::Key_C) {
            if (!selectedText().isEmpty()) QApplication::clipboard()->setText(selectedText());
            return;
        }
        if (e->key() == Qt::Key_V) {
            paste(QApplication::clipboard()->text());
            return;
        }
    }
    m_term.key(e->key(), m, e->text());
}

void TerminalWidget::wheelEvent(QWheelEvent* e)
{
    if (e->modifiers() & Qt::ControlModifier) {
        m_zoom += e->angleDelta().y();
        const int steps = m_zoom / 120;
        m_zoom -= steps * 120;
        if (steps) emit textSizeWanted(steps);
        return;
    }
    // Sideways: a wheel that can do that, or Shift with any.
    const int side = e->angleDelta().x() ? e->angleDelta().x() : e->modifiers() & Qt::ShiftModifier ? e->angleDelta().y() : 0;
    if (side) return m_term.setSide(m_term.side() - (side > 0 ? qMax(1, side / 15) : qMin(-1, side / 15)));
    m_wheel += e->angleDelta().y();
    const int lines = m_wheel / 40;
    m_wheel -= lines * 40;
    // nano, htop, less have the whole screen: the wheel moves in them, as the arrow keys do.
    if (!m_term.usesWholeScreen()) return m_term.scrollBy(lines);
    for (int i = 0; i < qAbs(lines); ++i) m_term.key(lines > 0 ? Qt::Key_Up : Qt::Key_Down, Qt::NoModifier, QString());
}

void TerminalWidget::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) m_term.selectWord(m_term.cellAtPoint(e->position()));
}

void TerminalWidget::mousePressEvent(QMouseEvent* e)
{
    setFocus();
    if (e->button() != Qt::LeftButton) return;
    m_selecting = true;
    m_selA = m_selB = m_term.cellAtPoint(e->position());
    m_term.select(m_selA, m_selB);
}

void TerminalWidget::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_selecting) return;
    m_selB = m_term.cellAtPoint(e->position());
    m_term.select(m_selA, m_selB);
}

void TerminalWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return;
    if (!std::exchange(m_selecting, false)) return;   // (the second click of two has chosen a word)
    if (m_selA == m_selB) m_term.selectNothing();   // a plain click selects nothing
}

void TerminalWidget::contextMenuEvent(QContextMenuEvent* e)
{
    QMenu m(this);
    QAction* copy = m.addAction(QStringLiteral("Copy"), this, [this] { QApplication::clipboard()->setText(selectedText()); });
    copy->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    copy->setEnabled(!selectedText().isEmpty());
    QAction* pasteAct = m.addAction(QStringLiteral("Paste"), this, [this] { paste(QApplication::clipboard()->text()); });
    pasteAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+V")));
    pasteAct->setEnabled(!QApplication::clipboard()->text().isEmpty());
    menus::giveIcons(&m);
    m.exec(e->globalPos());
}
