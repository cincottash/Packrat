// What the cards of a dashboard show (Overview, VPN, Jellyfin): rows of facts with a dot or a bar, and a large number with
// the line of its last minutes. Painted in the palette's colors, so a theme (and its preview in the menu) is followed.
#pragma once

#include <QColor>
#include <QList>
#include <QString>
#include <QWidget>

#include <functional>

class QScrollArea;

namespace dash {

// "ok", "warn", "err", "accent", "muted", "purple"; anything else: the text's color.
QColor tone(const QPalette& pal, const QString& name);
QColor dot(const QPalette& pal, const QString& name);     // the same for something small (themes::mark)
// The text's color, thinned: for a bar's empty part, a line between rows, a row under the pointer.
QColor thin(const QPalette& pal, double share);
// A list in a card that is too low for it scrolls; no frame, never sideways.
QScrollArea* scrolled(QWidget* w);

class Rows : public QWidget {
    Q_OBJECT
public:
    int rowHeight() const;                   // of a line, in a card as high as this one
    enum Look {
        Facts,       // Kernel     7.0.0-31
        Bars,        // Media_10  Hard Disk, 10 TB      2.6 TB free of 9.1 TB, and a bar under it
        Table        // ● name   text    [bar]   right (a dot or an icon)
    };
    struct Row {
        QString name = {}, text = {}, right = {};
        QString tone = {};       // of the text (Facts), the bar (Bars) or the dot (Table)
        double share = -1;       // the bar: 0 to 1; below 0: none
        bool dot = false;
        QString key = {};        // opened(key) when it's clicked; empty: nothing happens
        QString tip = {};        // else: what was cut off
        QString icon = {};       // Table: in place of the dot
        bool operator==(const Row&) const = default;
    };
    explicit Rows(Look look, QWidget* parent = nullptr);
    void setRows(const QList<Row>& rows);
    const QList<Row>& rows() const { return m_rows; }
    // In place of the rows while there are none; link: under it, what helps ("Open the Jellyfin Page"), opened(key).
    void setEmptyText(const QString& text, const QString& link = {}, const QString& key = {});
    void setPlain(bool on) { m_plain = on; }  // Table: the names aren't bold (a log's lines)
    void setWhole(bool on) { m_whole = on; }  // only as many rows as fit, each as high as it should be (all of them are elsewhere)
    QString shownText() const;                // tests: every row's text
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void opened(const QString& key);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool event(QEvent* e) override;

private:
    int least() const;                       // rowHeight() in a low card
    int shown() const;                       // how many of them are drawn
    int rowAt(int y) const;
    QFont strong() const;

    Look m_look;
    bool m_plain = false, m_whole = false;
    QList<Row> m_rows;
    QString m_empty, m_link, m_linkKey;
    QRect linkRect() const;                  // where the link is drawn; empty: none
    int m_hover = -1, m_pressed = -1;
    mutable QList<bool> m_cut;               // rows with something shortened, as painted last
};

class Number : public QWidget {
    Q_OBJECT
public:
    explicit Number(QWidget* parent = nullptr);
    void setNumber(const QString& big, const QString& small = {}, const QString& tone = {});
    struct Line {
        QString name;            // said at the pointer when there are two
        QList<double> values;    // the newest last
        QString tone;
        bool operator==(const Line&) const = default;
    };
    // most: the top of the chart; 0: the largest value. every: seconds between two values. say: a value as text.
    void setPast(const QList<Line>& lines, double most, double every, std::function<QString(double)> say);
    QString big() const { return m_big; }
    QString small() const { return m_small; }
    QSize sizeHint() const override { return {120, 60}; }
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QFont bigFont() const;
    QRectF chart() const;                    // empty: the card is too low for it

    QString m_big, m_small, m_tone;
    QList<Line> m_lines;
    double m_most = 0, m_every = 4;
    std::function<QString(double)> m_say;
    int m_at = -1;                           // the value under the pointer, from the end
};

}  // namespace dash
