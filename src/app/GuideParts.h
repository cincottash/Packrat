// What the Guide page is made of: the cards, topics and lines that open an article, the numbers of the steps, the boxes
// for a command and for a note. They're drawn in the window's colors; what a click does is the page's.
#pragma once

#include "core/Guide.h"

#include <QAbstractButton>
#include <QFrame>

class QLabel;

namespace guideparts {
// The window's colors that a style sheet has no name for.
QColor mix(const QColor& a, const QColor& b, double part);      // `part` of a over b
QColor link(const QPalette& pal);                               // the accent, light enough to read on a dark background
QColor good(const QPalette& pal);                               // the green of a tick
bool dark(const QPalette& pal);
QString html(const QString& text, const QPalette& pal);         // an article's text for a label
}

// Opens something. Card: a drawing with a title, a line and how long it takes. Topic: an icon with a title and a line.
// Row: a line with an arrow. Result: what a search found, with the words' surroundings. Heading: in On This Page.
class GuideButton : public QAbstractButton {
    Q_OBJECT
public:
    enum Look { Card, Topic, Row, Result, Heading };
    explicit GuideButton(Look look, QWidget* parent = nullptr);
    void set(const QString& title, const QString& info = {}, const QString& foot = {}, const QString& picture = {});   // picture: a drawing's or an icon's name
    QString title() const { return m_title; }
    QString foot() const { return m_foot; }
    void setHere(bool on);                                       // Heading: the part being read; Result: the one that Enter opens
    bool isHere() const { return m_here; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return QSize(60, heightForWidth(60)); }

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    QFont bigFont() const;
    QFont smallFont() const;
    static int textHeight(const QFont& f, const QString& text, int w);
    Look m_look;
    QString m_title, m_info, m_foot, m_picture;
    bool m_here = false;
};

// A step's number, or its tick. A click ticks it off (setMine), unless the app saw by itself that it's done.
class StepMark : public QAbstractButton {
    Q_OBJECT
public:
    enum State { Later, Now, Done };
    StepMark(int number, State state, bool byItself, QWidget* parent = nullptr);
    State state() const { return m_state; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    int m_number;
    State m_state;
};

// A command with its buttons: Copy, and for one that belongs on the server, Type in the Console.
class CommandBox : public QFrame {
    Q_OBJECT
public:
    CommandBox(const QString& command, bool forServer, QWidget* parent = nullptr);

signals:
    void consoleWanted(const QString& command);
};

// Note, Tip and Important.
class NoteBox : public QFrame {
    Q_OBJECT
public:
    NoteBox(core::guide::Block::Kind kind, const QString& text, const QPalette& pal, QWidget* parent = nullptr);

signals:
    void linkActivated(const QString& link);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QColor m_back;
};
