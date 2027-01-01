// What came of a click, said where the eyes are: a small bubble above the page's bottom bar, for a moment. The Activity
// list keeps it too, but that is at the other side of the window, folded, or out of view in a small one.
// - What was done: a line that goes away by itself, if the page likes with a link ("Undo", "Show in Folder").
// - What went wrong: in red, with a cross; it stays longer, and until the page is looked at. If it can be put right somewhere
//   (Fixes.h), all of it is a link there.
// While the pointer is on it, it stays.
#pragma once

#include <QFrame>
#include <QTimer>

#include <functional>

class QLabel;
class QToolButton;

class Bubble : public QFrame {
    Q_OBJECT
public:
    struct Says {
        QString text;
        QString tone = {};                     // "ok" (a tick), "warn", "err"; none: only the words
        QString action = {};                   // a link behind the words, and what it does
        std::function<void()> run = {};
        bool whole = false;                    // a click anywhere on it does that, not only on the link
    };
    static void say(QWidget* page, const Says& what);
    static void clear(QWidget* page);          // what was said isn't true any more
    static Bubble* of(const QWidget* page);    // nullptr: this page never said anything

    QString text() const;
    QString tone() const { return m_says.tone; }
    QToolButton* link() const { return m_link; }
    bool isWhole() const { return m_says.whole && m_says.run; }

protected:
    bool eventFilter(QObject* o, QEvent* e) override;   // the page and what stands at its bottom
    void showEvent(QShowEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    explicit Bubble(QWidget* page);
    void start(const Says& what);
    void follow();                             // the link: what was said goes, and it is done
    void place();
    int stays() const;                         // ms

    QWidget* m_page;
    Says m_says;
    QLabel *m_sign, *m_text;
    QToolButton *m_link, *m_close;
    QTimer m_timer;
    bool m_pressed = false;
};
