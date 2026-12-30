// The parts round the folder on the Files page: line-icon buttons, the server's button with its menu, the tabs, the
// search box, the drive's free space, and the bar that comes up when items are chosen. They only show and tell; what
// a click does is the page's.
#pragma once

#include <QAbstractButton>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <functional>

class QHBoxLayout;
class QMimeData;

// A menu that comes up at a click. A right-click in it does nothing (else it would run the command under the pointer).
class PopMenu : public QMenu {
public:
    explicit PopMenu(QWidget* parent) : QMenu(parent) { setToolTipsVisible(true); }
    PopMenu* sub(const QString& title, const QString& icon = {});   // a menu in this one
    // A command with its icon and its keys. danger: what it does can't be undone.
    QAction* add(const QString& icon, const QString& text, std::function<void()> run, const QKeySequence& keys = {}, bool danger = false);
    static QIcon picture(const QString& icon, bool danger = false);   // a command's icon in a menu, in the theme's colors
    static QString plain(QString text) { return text.replace(QLatin1Char('&'), QStringLiteral("&&")); }   // a name's & is no shortcut

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent* e) override;                 // the padlock of a server that is read only (ReadOnly::mark)
};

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
    void setLocked(bool on);                                  // Read Only: amber, with a padlock for the dot
    bool isLocked() const { return m_locked; }
    QString name() const { return m_name; }
    QString sub() const { return m_sub; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QString lockWords() const;
    bool m_card, m_locked = false;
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
    void setCloseTip(const QString& tip) { m_closeTip = tip; }
    void setAlwaysClosable(bool on) { m_always = on; fitCloseButtons(); }   // the last tab has a × too
    void setFaint(int i, bool on);                // one that is over: its icon and name in grey
    void setCurrent(int i) { m_bar->setCurrentIndex(i); }
    QTabBar* bar() const { return m_bar; }
    static QString shortened(const QString& text, const QFontMetrics& fm, int width);   // what fits of a tab's name; a number at its end stays
    ToolIcon* plus() const { return m_plus; }
    // Things can be let go on a tab, and one held over a tab for a moment brings it to the front.
    void setDrops(std::function<bool(int i, const QMimeData* d)> takes, std::function<void(int i, const QMimeData* d, Qt::DropAction a)> onDrop,
                  std::function<Qt::DropAction(const QMimeData* d, Qt::KeyboardModifiers keys)> action);

signals:
    void currentChanged(int i);
    void moved(int from, int to);
    void closeWanted(int i);
    void newWanted();
    void menuWanted(int i, const QPoint& at);     // a right-click on a tab

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    void fitCloseButtons();
    void redrawIcons();
    bool dragEvent(QEvent* e);
    void setOver(int i);                          // the tab something is held over; -1: none
    QTabBar* m_bar;
    std::function<bool(int, const QMimeData*)> m_takes;
    std::function<void(int, const QMimeData*, Qt::DropAction)> m_onDrop;
    std::function<Qt::DropAction(const QMimeData*, Qt::KeyboardModifiers)> m_action;
    QTimer m_wait;
    int m_over = -1;
    ToolIcon* m_plus;
    QStringList m_icons;
    QString m_closeTip = QStringLiteral("Close This Tab (Ctrl+W)");
    bool m_always = false;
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
