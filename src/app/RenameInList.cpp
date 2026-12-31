#include "RenameInList.h"

#include "Asks.h"
#include "Fields.h"

#include <QEvent>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPointer>
#include <QVariant>
#include <QWheelEvent>
#include <QWidget>

#include <utility>

namespace {

// No key goes on to the list below it, whatever the field makes of it: Delete there would move the file to the Trash.
class NameField : public QLineEdit {
public:
    using QLineEdit::QLineEdit;

protected:
    void keyPressEvent(QKeyEvent* e) override
    {
        QLineEdit::keyPressEvent(e);
        e->accept();
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        QLineEdit::mousePressEvent(e);
        e->accept();
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        QLineEdit::mouseDoubleClickEvent(e);
        e->accept();
    }
    void wheelEvent(QWheelEvent* e) override { e->ignore(); }   // (the list scrolls, and the field with it)
};

}  // namespace

RenameInList::RenameInList(QObject* parent) : QObject(parent) {}

RenameInList::~RenameInList()
{
    m_closing = true;
    delete m_field;
    delete m_line;
}

QString RenameInList::typed() const { return m_field ? m_field->text().trimmed() : QString(); }

QString RenameInList::said() const { return m_line && !m_line->isHidden() ? m_line->text() : QString(); }

QString RenameInList::wrong() const
{
    const QString name = typed();
    if (name.isEmpty()) return QStringLiteral("Type a name first.");
    if (name == m_name) return {};
    if (const QString bad = asks::nameProblem(name); !bad.isEmpty()) return bad;
    return problem ? problem(m_path, name) : QString();
}

void RenameInList::start(const QString& path, const QString& name, bool ending, const QString& text)
{
    if (m_field) close();
    const Place at = placeOf ? placeOf(path) : Place();
    if (!at.viewport) return;
    m_path = path;
    m_name = name;
    m_line = new QLabel(at.viewport);
    m_line->setObjectName(QStringLiteral("renameProblem"));
    m_line->setTextFormat(Qt::PlainText);
    m_line->setWordWrap(true);
    m_line->hide();
    m_field = new NameField(at.viewport);
    m_field->setObjectName(QStringLiteral("renameField"));
    m_field->setAccessibleName(QStringLiteral("New Name"));
    m_field->setText(text.isEmpty() ? name : text);
    m_field->setContextMenuPolicy(Qt::DefaultContextMenu);
    m_field->installEventFilter(this);
    connect(m_field, &QLineEdit::textChanged, this, [this] {
        check(false);
        follow();
    });
    follow();
    if (!m_field) return;
    m_field->show();
    m_field->raise();
    m_field->setFocus(Qt::OtherFocusReason);
    // From the end to the start: a long name is seen from its first letter.
    const QString shown = m_field->text();
    const int stem = ending ? asks::stemLength(shown) : int(shown.size());
    m_field->setCursorPosition(0);
    m_field->setSelection(stem, -stem);
    if (onChanged) onChanged();
}

void RenameInList::follow()
{
    if (!m_field || m_closing) return;
    const Place at = placeOf ? placeOf(m_path) : Place();
    if (!at.viewport || at.viewport != m_field->parentWidget()) {
        giveUp();                                              // another folder, another view, or the file is gone
        return;
    }
    const QFontMetrics fm(m_field->font());
    const int high = qMin(fm.height() + 12, qMax(fm.height() + 4, at.under ? 1000 : at.name.height() - 4));
    const int need = fm.horizontalAdvance(m_field->text()) + 24;
    QRect r(at.name.left(), at.name.center().y() - high / 2 + (high % 2 ? 0 : 1), at.name.width(), high);
    if (at.under) {                                            // under a tile's picture: in the middle of it, wider than it
        const int wide = qBound(at.name.width() + 12, need, qMax(at.name.width() + 12, 300));
        r.setLeft(at.name.center().x() - wide / 2);
        r.setWidth(wide);
    } else {
        r.setWidth(qMax(at.name.width(), need));               // a long name reaches over the next columns
    }
    const int room = at.viewport->width() - 8;
    if (r.width() > room - 4) r.setWidth(room - 4);
    if (r.right() > room) r.moveRight(room);
    if (r.left() < 4) r.moveLeft(4);
    if (m_field->geometry() != r) m_field->setGeometry(r);
    if (!m_line || m_line->text().isEmpty()) return;
    // What is wrong stands under the field; above it at the list's end.
    const int most = qMax(120, qMin(420, at.viewport->width() - 16));
    m_line->setMaximumWidth(most);
    const int wide = qMin(most, m_line->fontMetrics().horizontalAdvance(m_line->text()) + 32);   // (its edges, and what a label keeps beside its words)
    const int tall = m_line->heightForWidth(wide);
    QRect l(r.left(), r.bottom() + 4, wide, tall > 0 ? tall : m_line->sizeHint().height());
    // In a list it lies on the middle of the next row, so that nothing of that row's name looks out from under it.
    const int away = at.under ? 0 : qMax(0, at.name.center().y() + at.name.height() - l.center().y());
    if (l.bottom() + away > at.viewport->height() - 2 && r.top() - 4 - away - l.height() >= 0) l.moveBottom(r.top() - 4 - away);
    else l.translate(0, away);
    if (l.right() > at.viewport->width() - 4) l.moveRight(at.viewport->width() - 4);
    m_line->setGeometry(l);
    m_line->raise();
}

// While it is typed only what is certain is said: an empty field isn't wrong yet. Asked (Enter, Tab): that too.
void RenameInList::check(bool asked)
{
    if (!m_field || !m_line) return;
    const QString bad = typed().isEmpty() && !asked ? QString() : wrong();
    const QString tone = bad.isEmpty() ? QString() : QStringLiteral("err");
    if (m_field->property("tone").toString() != tone) {
        m_field->setProperty("tone", tone);
        fields::repolish(m_field);
    }
    m_line->setText(bad);
    m_line->setVisible(!bad.isEmpty());
    m_field->setToolTip(QString());
}

bool RenameInList::keep(bool leaving)
{
    if (!m_field) return true;
    const QString name = typed();
    if (!wrong().isEmpty()) {
        if (leaving) {
            close();                                           // (what can't be a name is given up when one goes on elsewhere)
            return true;
        }
        check(true);
        follow();
        return false;
    }
    const QString path = m_path, was = m_name;
    close();
    if (name != was && onSave) onSave(path, name);
    return true;
}

bool RenameInList::finish()
{
    if (!m_field) return true;
    const bool fine = wrong().isEmpty();
    keep(true);
    return fine;
}

void RenameInList::giveUp()
{
    if (m_field) close();
}

void RenameInList::close()
{
    if (!m_field || m_closing) return;
    m_closing = true;
    QWidget* list = m_field->parentWidget() ? m_field->parentWidget()->parentWidget() : nullptr;
    const bool keys = m_field->hasFocus();
    m_field->removeEventFilter(this);
    m_field->hide();
    m_field->deleteLater();
    m_field = nullptr;
    if (m_line) {
        m_line->hide();
        m_line->deleteLater();
        m_line = nullptr;
    }
    if (keys && list) list->setFocus(Qt::OtherFocusReason);
    m_closing = false;
    m_path.clear();
    if (onChanged) onChanged();
}

void RenameInList::goOn(bool back)
{
    const QString next = neighbour ? neighbour(m_path, back) : QString();
    if (!keep(false)) return;
    if (!next.isEmpty() && onGoOn) onGoOn(next);
}

bool RenameInList::eventFilter(QObject* o, QEvent* e)
{
    if (o != m_field || m_closing) return QObject::eventFilter(o, e);
    if (e->type() == QEvent::ShortcutOverride) {               // the page's keys (Delete, Ctrl+C...) are the text's here
        e->accept();
        return true;
    }
    if (e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        switch (k->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter: keep(false); return true;
        case Qt::Key_Escape: giveUp(); return true;
        case Qt::Key_Tab: goOn(k->modifiers() & Qt::ShiftModifier); return true;
        case Qt::Key_Backtab: goOn(true); return true;
        case Qt::Key_F2: {                                     // again: all of it, with its ending, and back
            const int stem = asks::stemLength(m_field->text());
            const bool whole = m_field->selectedText().size() == m_field->text().size();
            m_field->setCursorPosition(0);
            m_field->setSelection(0, whole ? stem : int(m_field->text().size()));
            return true;
        }
        default: return false;
        }
    }
    if (e->type() == QEvent::FocusOut) {
        const Qt::FocusReason why = static_cast<QFocusEvent*>(e)->reason();
        // Another window in front, or the field's own menu: one comes back to it.
        if (why == Qt::ActiveWindowFocusReason || why == Qt::PopupFocusReason || why == Qt::MenuBarFocusReason) return false;
        QMetaObject::invokeMethod(this, [this, f = QPointer<QLineEdit>(m_field)] {
            if (f && f == m_field && !f->hasFocus()) keep(true);
        }, Qt::QueuedConnection);
    }
    return QObject::eventFilter(o, e);
}
