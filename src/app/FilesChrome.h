// The parts round the folder on the Files page: line-icon buttons, the server's button with its menu, the tabs, the
// search box, the drive's free space, and the bar that comes up when items are chosen. They only show and tell; what
// a click does is the page's.
#pragma once

#include <QAbstractButton>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QTabBar>
#include <QToolButton>
#include <functional>

class QHBoxLayout;
class QMenu;

// A flat button with a line icon (and a text beside it); checked: tinted, its icon in the accent color.
class ToolIcon : public QToolButton {
public:
    explicit ToolIcon(const QString& icon, const QString& tip = {}, QWidget* parent = nullptr);
    void setIconName(const QString& icon);
    QString iconName() const { return m_name; }
    void setSize(int px);                         // of the icon
    void setTextBeside(bool on);                  // its text at the icon's right (else the icon only)
    void setMenuArrow(bool on);                   // a small arrow at its right end: it opens a menu
    void setDanger(bool on);                      // the icon and text in the theme's red (Trash in the bar of chosen items)

protected:
    void changeEvent(QEvent* e) override;
    void checkStateSet() override;
    void nextCheckState() override;
    void paintEvent(QPaintEvent* e) override;

private:
    void redraw();
    QString m_name;
    int m_px = 18;
    bool m_danger = false, m_arrow = false;
    qint64 m_drawnFor = -1;                       // the window's colors the icon was drawn in
};

// A text shortened to the room there is, whole in its tooltip.
class ElideLabel : public QLabel {
public:
    explicit ElideLabel(Qt::TextElideMode mode = Qt::ElideRight, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    Qt::TextElideMode m_mode;
};

// The server: a dot in the color of its state, its name, how it is reached. A click opens its menu.
class ServerButton : public QAbstractButton {
public:
    // card: two lines, as wide as its column (the quiet look); else a pill in one line.
    explicit ServerButton(bool card, QWidget* parent = nullptr);
    void setServer(const QString& name, const QString& sub, const QString& tone);   // tone: ok, idle, err
    QString name() const { return m_name; }
    QString sub() const { return m_sub; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    bool m_card;
    QString m_name, m_sub, m_tone;
};

// The search box: a magnifier at its left, its key at the right while it's empty.
class SearchBox : public QLineEdit {
public:
    explicit SearchBox(QWidget* parent = nullptr);
    void setKeyHint(const QString& keys);

protected:
    void changeEvent(QEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void redraw();
    QAction* m_glass = nullptr;
    QLabel* m_keys = nullptr;
};

// "Media Drive   1.5 TB free", a bar, "2.1 of 3.6 TB used".
class DriveBar : public QWidget {
public:
    explicit DriveBar(QWidget* parent = nullptr);
    void setDrive(const QString& name, qint64 freeBytes, qint64 totalBytes);   // freeBytes < 0: not known, hidden
    QString text() const;                                                      // tests

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString m_name;
    qint64 m_free = -1, m_total = -1;
};

// The open folders as tabs, with a + after the last one. Tabs are moved by dragging; a middle click closes one.
class FileTabs : public QWidget {
    Q_OBJECT
public:
    explicit FileTabs(QWidget* parent = nullptr);
    int add(const QString& text, const QString& tip);
    void setText(int i, const QString& text, const QString& tip, const QString& icon = QStringLiteral("folder"));
    void remove(int i);
    int count() const { return m_bar->count(); }
    int current() const { return m_bar->currentIndex(); }
    void setCurrent(int i) { m_bar->setCurrentIndex(i); }
    QTabBar* bar() const { return m_bar; }
    ToolIcon* plus() const { return m_plus; }

signals:
    void currentChanged(int i);
    void moved(int from, int to);
    void closeWanted(int i);
    void newWanted();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    void fitCloseButtons();
    void redrawIcons();
    QTabBar* m_bar;
    ToolIcon* m_plus;
    QStringList m_icons;
};

// "2 chosen, 13.1 GB   Download  Copy  Move  Rename  Trash  x", floating over the folder (the quiet look, which has no
// row of commands).
class ChosenBar : public QFrame {
public:
    explicit ChosenBar(QWidget* over);
    ToolIcon* add(const QString& icon, const QString& text, std::function<void()> run);
    void setText(const QString& text) { m_text->setText(text); }
    QString text() const { return m_text->text(); }
    QList<ToolIcon*> buttons() const { return m_buttons; }   // without the ×
    void finish(std::function<void()> none);      // the × at the end: nothing chosen any more
    void setLift(int px) { m_lift = px; }         // that much above the bottom (over Gallery's strip)
    void place();                                 // at the bottom, in the middle; narrow windows have the icons only

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    QWidget* m_over;
    int m_lift = 0;
    QHBoxLayout* m_row;
    QLabel* m_text;
    QList<ToolIcon*> m_buttons;
};
