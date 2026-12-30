// Texts that change often without moving anything around them: lines that keep their room while there is nothing in them,
// and buttons as wide as the longest of their words.
#pragma once

#include <QAbstractButton>
#include <QLabel>
#include <QPainter>
#include <QStringList>

// So many lines of text, always. A line too long for the room is shortened, never carried on in a next one; "31%<tab>Title"
// puts the number in a column of its own. text() is all of it, the tooltip too where something was shortened.
class SteadyLines : public QLabel {
public:
    explicit SteadyLines(int lines = 1, QWidget* parent = nullptr) : QLabel(parent), m_lines(qMax(1, lines))
    {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
    void setRoom(int lines)
    {
        if (m_lines == qMax(1, lines)) return;
        m_lines = qMax(1, lines);
        updateGeometry();
    }
    int room() const { return m_lines; }

    // One line of facts: "12 videos · 3 chosen · checked yesterday". Where they don't all fit, those in goFirst are left out,
    // the first of them first.
    void setParts(const QStringList& parts, const QList<int>& goFirst)
    {
        m_parts = parts;
        m_goFirst = goFirst;
        setText(parts.join(kDot()));
    }
    // What is shown of a line in this much room.
    QString fitted(const QString& line, int width) const
    {
        const QFontMetrics fm = fontMetrics();
        if (fm.horizontalAdvance(line) <= width) return line;
        if (m_lines == 1 && !m_parts.isEmpty() && line == m_parts.join(kDot())) {
            QStringList left = m_parts;
            for (const int i : m_goFirst) {
                if (i < 0 || i >= left.size()) continue;
                left[i].clear();
                QStringList now = left;
                now.removeAll(QString());
                const QString s = now.join(kDot());
                if (!s.isEmpty() && fm.horizontalAdvance(s) <= width) return s;
            }
        }
        return fm.elidedText(line, Qt::ElideRight, width);
    }

    QSize sizeHint() const override
    {
        int w = 0;
        for (const QString& l : text().split(QLatin1Char('\n'))) w = qMax(w, fontMetrics().horizontalAdvance(l));
        return QSize(w + 2, m_lines * fontMetrics().lineSpacing());
    }
    QSize minimumSizeHint() const override { return QSize(qMin(60, sizeHint().width()), m_lines * fontMetrics().lineSpacing()); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, foregroundRole()));
        const QFontMetrics fm = fontMetrics();
        const QRect r = contentsRect();
        const int h = fm.lineSpacing(), number = fm.horizontalAdvance(QStringLiteral("100%"));
        const QStringList lines = text().split(QLatin1Char('\n'));
        int y = m_lines == 1 ? r.top() + (r.height() - h) / 2 : r.top();
        bool cut = false;
        for (const QString& l : lines) {
            const qsizetype tab = l.indexOf(QLatin1Char('\t'));
            QRect in(r.left(), y, r.width(), h);
            if (tab >= 0) {
                p.drawText(QRect(in.left(), y, number, h), Qt::AlignLeft | Qt::AlignVCenter, l.left(tab));   // (in line with the bar below)
                in.setLeft(in.left() + number + 10);
            }
            const QString all = l.mid(tab + 1), shown = fitted(all, in.width());
            cut = cut || shown != all;
            p.drawText(in, int(alignment() & Qt::AlignHorizontal_Mask) | Qt::AlignVCenter, shown);
            y += h;
        }
        QString tip = cut ? text() : QString();
        tip.replace(QLatin1Char('\t'), QLatin1Char(' '));
        if (toolTip() != tip) setToolTip(tip);
    }

private:
    static QString kDot() { return QStringLiteral(" · "); }
    int m_lines;
    QStringList m_parts;
    QList<int> m_goFirst;
};

// A button whose words change ("Pause Download", "Resume Download"): as wide as the longest of them needs from the start.
inline void keepRoomFor(QAbstractButton* b, const QStringList& texts)
{
    const QString now = b->text();
    b->ensurePolished();
    b->setMinimumWidth(0);
    int w = 0;
    for (const QString& t : texts) {
        b->setText(t);
        w = qMax(w, b->sizeHint().width());
    }
    b->setText(now);
    b->setMinimumWidth(w);
}
