// A page's Activity: what was done and when, one entry after the other, the newest at the end. Its times stand in a column of
// their own in a quiet color, the further lines of a long entry under its words, and what went wrong is red. While the newest
// entry is in view it stays in view, whatever is added and however the card is sized.
#pragma once

#include <QList>
#include <QTextEdit>

class ActivityLog : public QTextEdit {
    Q_OBJECT
public:
    explicit ActivityLog(QWidget* parent = nullptr);
    void add(const QString& text, const QString& tone = {});   // now; tone "err": red, "warn": yellow
    void setLines(const QStringList& lines);                    // all of it anew: "3:05 AM  Connected."
    int count() const { return int(m_all.size()); }
    static QString nothingYet();                                // what stands there while it is empty

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;                       // another theme: its colors

private:
    void wholeLines();
    struct Entry {
        QString time, text, tone;
    };
    void write(const Entry& e);
    void writeAll();

    QList<Entry> m_all;
    bool m_follow = true, m_writing = false;
};
