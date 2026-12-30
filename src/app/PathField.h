// A text field for a folder or file: a path that is longer than the field is shortened in its middle while nobody types in
// it ("D:\Media\…\Ready for Jellyfin"), so the drive and the last folder are both seen. A plain field shows its end only,
// and cuts the letter at its left edge in two.
// The usual folder, used while nothing is typed, looks like the value it is, not like a hint. A click puts it into the field, to
// be copied or changed; left as it is, the field is empty again.
#pragma once

#include <QFocusEvent>
#include <QLineEdit>
#include <QPainter>
#include <QSignalBlocker>
#include <QStyleOptionFrame>

class PathField : public QLineEdit {
public:
    using QLineEdit::QLineEdit;
    void setUsual(const QString& path)             // empty: there is none, and the placeholder is a hint
    {
        if (path == m_usual) return;
        if (hasFocus() && !text().isEmpty() && text() == m_usual) {
            const QSignalBlocker quiet(this);
            setText(path);
        }
        m_usual = path;
        setPlaceholderText(path);
        update();
    }
    QString typed() const                          // what was chosen here; empty: the usual one
    {
        const QString t = text().trimmed();
        return t == m_usual ? QString() : t;
    }

protected:
    void paintEvent(QPaintEvent* e) override
    {
        QStyleOptionFrame o;
        initStyleOption(&o);
        const QRect in = style()->subElementRect(QStyle::SE_LineEditContents, &o, this).marginsRemoved(textMargins()).adjusted(2, 0, -2, 0);
        const bool typed = !text().isEmpty();
        const QString& shown = typed ? text() : placeholderText();   // (the usual folder, where none is chosen)
        const bool value = typed || (!m_usual.isEmpty() && shown == m_usual);
        if ((hasFocus() && typed) || (value == typed && fontMetrics().horizontalAdvance(shown) <= in.width())) {
            QLineEdit::paintEvent(e);
            return;
        }
        QPainter p(this);
        style()->drawPrimitive(QStyle::PE_PanelLineEdit, &o, &p, this);
        p.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, value ? QPalette::Text : QPalette::PlaceholderText));
        p.drawText(in, int(alignment() & Qt::AlignHorizontal_Mask) | Qt::AlignVCenter, fontMetrics().elidedText(shown, Qt::ElideMiddle, in.width()));
    }
    void focusInEvent(QFocusEvent* e) override
    {
        if (text().isEmpty() && !m_usual.isEmpty() && !isReadOnly()) {
            const QSignalBlocker quiet(this);
            setText(m_usual);
            m_put = e->reason() == Qt::MouseFocusReason;
        }
        QLineEdit::focusInEvent(e);
        update();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        QLineEdit::mouseReleaseEvent(e);
        if (std::exchange(m_put, false) && !hasSelectedText()) selectAll();   // (another one is typed over it at once)
    }
    void focusOutEvent(QFocusEvent* e) override
    {
        const bool away = e->reason() != Qt::PopupFocusReason && e->reason() != Qt::ActiveWindowFocusReason;
        if (away && !m_usual.isEmpty() && text().trimmed() == m_usual) {
            const QSignalBlocker quiet(this);
            clear();
        }
        QLineEdit::focusOutEvent(e);
        update();
    }

private:
    QString m_usual;
    bool m_put = false;                            // the usual one came into the field with this click
};
