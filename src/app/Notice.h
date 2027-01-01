// What a page shows in its middle while it has nothing to show: a title, a sentence or two, and the buttons that lead on.
// The same on every page: no server yet, not connected, couldn't connect.
#pragma once

#include "core/Ssh.h"

#include <QList>
#include <QString>
#include <QWidget>

#include <functional>

class QHBoxLayout;
class QLabel;
class QPushButton;

class Notice : public QWidget {
    Q_OBJECT
public:
    // Without any button, a text that names where it is put right (Fixes.h) gets one that leads there.
    struct Button {
        QString text;
        std::function<void()> run;
        QString tip;
        bool on = true;
    };
    explicit Notice(QWidget* parent = nullptr);
    // The first button is the main one. bad: something went wrong (the text in the error color).
    void say(const QString& title, const QString& text, const QList<Button>& buttons = {}, bool bad = false);
    QString title() const;
    QString text() const;
    QList<QPushButton*> buttons() const { return m_buttons; }

    // A page that works with a server, while it isn't connected to one.
    struct Server {
        const core::SshProfile* server = nullptr;   // nullptr: none has been added
        bool connecting = false;
        bool firstTime = false;                     // its key has to be confirmed once
        bool asksSecret = false;                    // it only waits for its password (or its key's passphrase)
        QString error;                              // why it couldn't be connected
        QString what;                               // what the page is for: a sentence or two
        std::function<void()> connectNow, add, edit, guide;
    };
    void sayServer(const Server& s);

private:
    void sayIt(const Server& s);
    bool sayTailscale(const Server& s, const Button& edit);   // it can't be reached because Tailscale isn't on here: true if it said so
    core::SshProfile m_profile;                 // what sayServer() said last, for when Tailscale's state is known or changes
    Server m_said;
    bool m_aboutServer = false, m_startedHere = false;        // startedHere: this page's button started Tailscale, so it connects
    QLabel *m_title, *m_text;
    QHBoxLayout* m_row;
    QList<QPushButton*> m_buttons;
    QList<Button> m_does;
};
