// A choice of folders or servers: a name too long for the box is shortened in the middle ("D:\Media\…\Downloads"), where
// a path says the least, instead of being cut off at the box's edge. The tooltip has the whole of it. It never makes its
// card wider than the card needs to be.
#pragma once

#include <QComboBox>
#include <QHelpEvent>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QToolTip>

class PathCombo : public QComboBox {
public:
    // where: a name that isn't a path loses its end instead ("English, Dolby Dig…")
    explicit PathCombo(int letters, QWidget* parent = nullptr, Qt::TextElideMode where = Qt::ElideMiddle) : QComboBox(parent), m_where(where)
    {
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setMinimumContentsLength(letters);
    }
    // What the box shows now: the chosen entry, shortened where it doesn't fit.
    QString shown() const
    {
        QStyleOptionComboBox o;
        initStyleOption(&o);
        const int icon = o.currentIcon.isNull() ? 0 : o.iconSize.width() + 4;   // (a padlock, at a server that is read only)
        const int room = style()->subControlRect(QStyle::CC_ComboBox, &o, QStyle::SC_ComboBoxEditField, this).width() - 4 - icon;
        return fontMetrics().elidedText(currentText(), m_where, room);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QStylePainter p(this);
        QStyleOptionComboBox o;
        initStyleOption(&o);
        p.drawComplexControl(QStyle::CC_ComboBox, o);
        o.currentText = shown();
        p.drawControl(QStyle::CE_ComboBoxLabel, o);
    }
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::ToolTip && shown() != currentText()) {
            QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(),
                               toolTip().isEmpty() ? currentText() : currentText() + QLatin1Char('\n') + toolTip(), this);
            return true;
        }
        return QComboBox::event(e);
    }

private:
    Qt::TextElideMode m_where;
};
