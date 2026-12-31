#include "ActivityLog.h"

#include "Themes.h"

#include <QEvent>
#include <QLocale>
#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextLayout>
#include <QtMath>
#include <QTextDocument>
#include <QTime>
#include <QTimer>

namespace {
constexpr int kKept = 3000;       // entries
const QString kGap = QStringLiteral("  ");
}

ActivityLog::ActivityLog(QWidget* parent) : QTextEdit(parent)
{
    setAccessibleDescription(nothingYet());
    setObjectName(QStringLiteral("activity"));
    setReadOnly(true);
    setUndoRedoEnabled(false);
    setAcceptRichText(false);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document()->setDocumentMargin(2);
    document()->setMaximumBlockCount(kKept);
    QScrollBar* bar = verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, [this, bar](int v) { if (!m_writing) m_follow = v >= bar->maximum() - 2; });
    connect(bar, &QScrollBar::rangeChanged, this, [this, bar](int, int most) {
        if (m_follow) bar->setValue(most);
        m_follow = bar->value() >= most - 2;
    });
}

QString ActivityLog::nothingYet() { return QStringLiteral("Nothing has happened yet. What this page does is written down here."); }

// (QTextEdit's own placeholder is one line, and cut in a narrow card)
void ActivityLog::paintEvent(QPaintEvent* e)
{
    QTextEdit::paintEvent(e);
    if (!document()->isEmpty()) return;
    QPainter p(viewport());
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(viewport()->rect().adjusted(2, 2, -2, -2), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, nothingYet());
}

// The view holds whole lines: scrolled to its end, the first one isn't cut in half.
void ActivityLog::wholeLines()
{
    const QTextLayout* l = document()->firstBlock().layout();
    const int line = l && l->lineCount() > 0 ? qCeil(l->lineAt(0).height()) : fontMetrics().lineSpacing();
    const int rest = qMax(0, contentsRect().height() - qRound(document()->documentMargin())) % qMax(1, line);   // (the margin after the last one)
    if (rest != viewportMargins().bottom()) setViewportMargins(0, 0, 0, rest);
}

void ActivityLog::resizeEvent(QResizeEvent* e)
{
    QTextEdit::resizeEvent(e);
    wholeLines();
    QTimer::singleShot(0, this, [this] {                       // the text is laid out for the new width by then
        wholeLines();
        QScrollBar* bar = verticalScrollBar();
        if (m_follow) bar->setValue(bar->maximum());
    });
}

void ActivityLog::add(const QString& text, const QString& tone)
{
    m_all << Entry{QLocale::system().toString(QTime::currentTime(), QLocale::ShortFormat), text, tone};
    if (m_all.size() > kKept) m_all.remove(0, m_all.size() - kKept);
    write(m_all.constLast());
}

void ActivityLog::setLines(const QStringList& lines)
{
    m_all.clear();
    for (const QString& l : lines) {
        const qsizetype gap = l.indexOf(kGap);
        m_all << (gap > 0 && gap < 12 ? Entry{l.left(gap), l.mid(gap + kGap.size()), {}} : Entry{{}, l, {}});
    }
    writeAll();
}

void ActivityLog::write(const Entry& e)
{
    const themes::Theme* t = themes::now();
    const auto color = [t, this](const char* key) { return t ? QColor(t->c(QString::fromLatin1(key))) : palette().color(QPalette::Text); };
    m_writing = true;
    QTextCursor c(document());
    c.movePosition(QTextCursor::End);
    const int beside = e.time.isEmpty() ? 0 : fontMetrics().horizontalAdvance(e.time + kGap);
    QTextBlockFormat b;
    b.setLeftMargin(beside);
    b.setTextIndent(-beside);
    QTextCharFormat time, words;
    time.setForeground(color("muted"));
    words.setForeground(color(e.tone == QLatin1String("err") ? "err" : e.tone == QLatin1String("warn") ? "warn" : "text"));
    if (document()->isEmpty()) c.setBlockFormat(b);
    else c.insertBlock(b);
    if (!e.time.isEmpty()) c.insertText(e.time + kGap, time);
    c.insertText(e.text, words);
    m_writing = false;
    if (document()->blockCount() == 1) wholeLines();           // (how high a line is is known now)
    if (m_follow) verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void ActivityLog::writeAll()
{
    const bool follow = m_follow;
    const int at = verticalScrollBar()->value();
    clear();
    m_follow = follow;
    for (const Entry& e : std::as_const(m_all)) write(e);
    if (!follow) verticalScrollBar()->setValue(at);
}

void ActivityLog::changeEvent(QEvent* e)
{
    QTextEdit::changeEvent(e);
    if ((e->type() == QEvent::StyleChange || e->type() == QEvent::FontChange) && !m_all.isEmpty()) writeAll();
}
