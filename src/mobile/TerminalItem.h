// The console on the phone's screen: draws the session's terminal and takes what the phone's keyboard types. Phone
// keyboards compose words before they give them (and correct them afterwards): each change is sent on at once as the
// letters and backspaces that make it, so the shell always has what the screen shows.
#pragma once

#include "PhoneConsole.h"

#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>

class TerminalItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(PhoneConsole* console READ console WRITE setConsole NOTIFY consoleChanged)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(QColor textColor MEMBER m_text NOTIFY colorsChanged)
    Q_PROPERTY(QColor backColor MEMBER m_back NOTIFY colorsChanged)
    Q_PROPERTY(QColor selectionColor MEMBER m_selection NOTIFY colorsChanged)
    Q_PROPERTY(qreal lineHeight READ lineHeight NOTIFY scrollChanged)
    Q_PROPERTY(int scrollable READ scrollable NOTIFY scrollChanged)     // lines that went off the top
    Q_PROPERTY(int scrolled READ scrolled NOTIFY scrollChanged)         // how many of them it's scrolled back
    Q_PROPERTY(qreal cellWidth READ cellWidth NOTIFY scrollChanged)
    Q_PROPERTY(int wider READ wider NOTIFY scrollChanged)               // columns a line in view has beyond the screen: it came while the phone was held sideways
    Q_PROPERTY(int side READ side NOTIFY scrollChanged)                 // how many of them it's pushed to the side
    Q_PROPERTY(bool wholeScreen READ wholeScreen NOTIFY scrollChanged)  // nano, htop: nothing to scroll back
public:
    explicit TerminalItem(QQuickItem* parent = nullptr);

    PhoneConsole* console() const { return m_console; }
    void setConsole(PhoneConsole* c);
    int fontSize() const { return m_fontSize; }
    void setFontSize(int s);
    qreal lineHeight() const;
    int scrollable() const;
    int scrolled() const;
    bool wholeScreen() const;
    qreal cellWidth() const;
    int wider() const;
    int side() const;

    Q_INVOKABLE void scrollTo(int linesBack);
    Q_INVOKABLE void sideTo(int column);
    Q_INVOKABLE void selectWordAt(qreal x, qreal y);
    Q_INVOKABLE void extendSelectionTo(qreal x, qreal y);
    Q_INVOKABLE void selectNothing();
    Q_INVOKABLE void settle();                                          // the keyboard's half-typed word is taken as it is

    QVariant inputMethodQuery(Qt::InputMethodQuery q) const override;

signals:
    void consoleChanged();
    void fontSizeChanged();
    void colorsChanged();
    void scrollChanged();

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void updatePolish() override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override;
    void inputMethodEvent(QInputMethodEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;

private:
    void fit();
    void applyFont();
    void applyColors();
    void redraw();

    QPointer<PhoneConsole> m_console;
    int m_fontSize = 14;
    QColor m_text = Qt::white, m_back = Qt::black, m_selection = QColor(80, 120, 200);
    QImage m_picture;                 // drawn on the app's thread (never on Qt Quick's drawing thread), shown as a texture
    bool m_fresh = false;
    QString m_composing;              // the word the keyboard is still working on: already sent
    QPoint m_from{-1, -1};
    QTimer m_narrower;                // see geometryChange
    int m_wasScrollable = -1, m_wasScrolled = -1, m_wasWider = -1, m_wasSide = -1;
    bool m_wasWhole = false;
};
