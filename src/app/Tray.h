// The icon beside the clock (Windows' notification area, the panel of a Linux desktop) and what is told there while the window
// isn't in front. Behind an interface: everything but the app itself, started in the usual way, has the stand-in, which
// shows nothing on the screen and only remembers (tests, the sample channels, pictures).
#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

class QMenu;

class Tray : public QObject {
    Q_OBJECT
public:
    struct Note {
        QString title, text;
        QString tone;                          // "ok", "err", or none
        std::function<void()> open;            // a click on it
    };
    // The one of the app: the stand-in, unless main() put the real one there.
    static Tray* it();
    static void use(std::unique_ptr<Tray> t);
    static std::unique_ptr<Tray> real();       // only main() asks for it

    virtual bool available() const = 0;        // some Linux desktops have no place for it
    virtual void setShown(bool shown) = 0;
    virtual bool isShown() const = 0;
    // dot: "" none, "busy" something runs, "err" something failed. tip: what runs, in a line or two.
    virtual void setState(const QString& dot, const QString& tip) = 0;
    virtual void setMenu(QMenu* menu) = 0;     // stays the caller's
    void say(const Note& n);

signals:
    void opened();                             // a click on the icon

protected:
    virtual void show(const Note& n) = 0;
    void noteClicked();                        // the last one said
    Note m_last;
};

// Remembers instead of showing.
class TrayStandIn : public Tray {
    Q_OBJECT
public:
    bool available() const override { return there; }
    void setShown(bool s) override { shown = s; }
    bool isShown() const override { return shown; }
    void setState(const QString& d, const QString& t) override { dot = d; tip = t; }
    void setMenu(QMenu* m) override { menu = m; }
    void clickNote() { noteClicked(); }        // as the user does
    void clickIcon() { emit opened(); }

    bool there = true, shown = false;
    QString dot, tip;
    QMenu* menu = nullptr;
    QList<Note> said;

protected:
    void show(const Note& n) override { said << n; }
};
