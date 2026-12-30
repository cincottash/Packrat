// A text field for a folder or file: a path that is longer than the field is shortened in its middle while nobody types in
// it ("D:\Media\…\Ready for Jellyfin"), so the drive and the last folder are both seen. A plain field shows its end only,
// and cuts the letter at its left edge in two.
#pragma once

#include <QLineEdit>
#include <QPainter>
#include <QStyleOptionFrame>

class PathField : public QLineEdit {
public:
    using QLineEdit::QLineEdit;

protected:
    void paintEvent(QPaintEvent* e) override
    {
        QStyleOptionFrame o;
        initStyleOption(&o);
        const QRect in = style()->subElementRect(QStyle::SE_LineEditContents, &o, this).marginsRemoved(textMargins()).adjusted(2, 0, -2, 0);
        const bool typed = !text().isEmpty();
        const QString& shown = typed ? text() : placeholderText();   // (the usual folder, where none is chosen)
        if ((hasFocus() && typed) || fontMetrics().horizontalAdvance(shown) <= in.width()) {
            QLineEdit::paintEvent(e);
            return;
        }
        QPainter p(this);
        style()->drawPrimitive(QStyle::PE_PanelLineEdit, &o, &p, this);
        p.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, typed ? QPalette::Text : QPalette::PlaceholderText));
        p.drawText(in, int(alignment() & Qt::AlignHorizontal_Mask) | Qt::AlignVCenter, fontMetrics().elidedText(shown, Qt::ElideMiddle, in.width()));
    }
    void focusInEvent(QFocusEvent* e) override
    {
        QLineEdit::focusInEvent(e);
        update();
    }
    void focusOutEvent(QFocusEvent* e) override
    {
        QLineEdit::focusOutEvent(e);
        update();
    }
};
