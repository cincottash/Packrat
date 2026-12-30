// The Console screen's terminal session. It goes on while other screens are open, until it's ended or the app closes.
#pragma once

#include "PhoneServer.h"

#include "app/ShellSession.h"
#include "app/TerminalScreen.h"

#include <QTimer>
#include <QPointer>
#include <QVariantList>

class PhoneConsole : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.console")
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)            // closed, connecting, open, ended
    Q_PROPERTY(bool ctrl READ ctrl WRITE setCtrl NOTIFY ctrlChanged)    // the next key typed is with Ctrl
    Q_PROPERTY(QVariantList commands READ commands NOTIFY commandsChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
public:
    PhoneConsole(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);
    ~PhoneConsole() override;

    QString state() const { return m_state; }
    bool ctrl() const { return m_ctrl; }
    void setCtrl(bool on);
    QVariantList commands() const;
    bool hasSelection() const { return m_term.hasSelection(); }
    TerminalScreen& terminal() { return m_term; }
    void resized();                                                     // the terminal has other rows and columns now
    void typed(const QString& text);                                    // from the phone's keyboard
    void pressed(int key, Qt::KeyboardModifiers m, const QString& text);

    Q_INVOKABLE void start();                                           // unless a session is there already
    Q_INVOKABLE void startAt(const QString& folder);
    Q_INVOKABLE void end();
    Q_INVOKABLE void key(const QString& name);                          // esc, tab, ctrl, up, down, left, right, a character
    Q_INVOKABLE void paste();
    Q_INVOKABLE void copySelection();
    Q_INVOKABLE void copyAll();
    Q_INVOKABLE void useCommand(int index);                             // typed in, for the user to press Enter
    Q_INVOKABLE void typeLater(const QString& command);                 // typed in once a session is there; the console is about to be opened
    void forgetLater() { m_later.clear(); }                             // the console was left before that
    Q_INVOKABLE void addCommand();
    Q_INVOKABLE void removeCommand(int index);
    void startInside(const QString& command);                           // a container's shell: in the session there, or one of its own
    void setResting(bool on);

signals:
    void stateChanged();
    void ctrlChanged();
    void commandsChanged();
    void selectionChanged();
    void screenChanged();
    void said(const QString& text);

private:
    void runLine(const QString& line);
    void begin(const QString& folder, const QString& command);
    void setState(const QString& s);
    void hangUp();                                                      // Disconnect: the text stays, the session doesn't
    void beginAgain();                                                  // the connection broke: a new session
    void serverChanged();

    PhoneStore& m_store;
    PhoneServer& m_server;
    std::function<void(const Question&, Answer)> m_ask;
    TerminalScreen m_term;
    QPointer<ShellSession> m_session;
    QString m_state = QStringLiteral("closed");
    bool m_ctrl = false, m_resting = false, m_hadSelection = false;
    bool m_cut = false;                                                 // broken off, and the new session hasn't begun yet
    bool m_wanted = false;                                              // begins as soon as the server is connected (in m_folder)
    int m_tried = 0;                                                    // new sessions that didn't come about, one after the other
    QTimer m_again;                                                     // the next one
    qint64 m_openSince = 0, m_backAt = 0;
    QString m_command, m_folder;                                        // what the session began with
    QString m_later;                                                    // waits for the prompt
    QTimer m_quiet;                                                     // the server's greeting has ended
};
