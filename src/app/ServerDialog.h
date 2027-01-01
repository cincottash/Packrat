// Adding or changing a server (name, address, user, how to sign in, where the media is), and connecting to one with
// the questions a first connection asks: trust the server's key? the password?
#pragma once

#include "Asks.h"
#include "SshConnection.h"
#include "core/Ssh.h"

#include "Fixes.h"

#include <QDialog>
#include <QHash>
#include <functional>

class ElideLabel;
class MediaFoldersBox;
class QFrame;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace vpnparts {
class Switch;
}

class ServerDialog : public QDialog, public fixes::Holder {
    Q_OBJECT
public:
    // existingNames: the other servers' names (a name is used once).
    ServerDialog(const core::SshProfile& p, const QStringList& existingNames, QWidget* parent = nullptr);
    core::SshProfile profile() const;
    QString secret() const;             // typed in now (empty: keep the saved one)
    bool secretTyped() const;
    void accept() override;
    void showField(fixes::At field);    // the keyboard goes there, now or when the window opens
    bool leadTo(const fixes::Place& p) override;
    MediaFoldersBox* media() const { return m_media; }

protected:
    void showEvent(QShowEvent* e) override;

private:
    QWidget* withError(QWidget* row, QLineEdit* field);     // the row with a line under it for what is wrong there
    void refuse(QLineEdit* field, const QString& why);      // says it there, and the keys go to the field
    void allRight();                                        // no line any more
    void updateAuth();
    void updateKeyNote();
    void setUpKey();   // Set Up Key Sign-In (setUpKeySignIn below)
    QLineEdit* m_name;
    QLineEdit* m_host;
    QLineEdit* m_tailscale;
    QComboBox* m_through;
    QLineEdit* m_port;
    QLineEdit* m_user;
    QComboBox* m_auth;
    QLineEdit* m_key;
    QPushButton* m_browse;
    QLineEdit* m_secret;
    QLabel* m_secretLabel;
    MediaFoldersBox* m_media;
    QLabel* m_error;
    QPushButton* m_setUpKey;
    ElideLabel* m_keyNote;
    QHash<QLineEdit*, QLabel*> m_errors;
    bool m_setupRunning = false;   // Set Up Key Sign-In is running
    QStringList m_names;
    bool m_typed = false;
    bool m_wslKey = false;
    void showLock();                    // the strip Read Only, and what it greys out
    void lockMoved(bool on);            // its switch, by the user
    QString m_lockName;                 // the server's saved name, if it is read only now
    QFrame* m_lock = nullptr;
    QLabel* m_padlock = nullptr;
    vpnparts::Switch* m_readOnly = nullptr;
};

// The first-connection question: trust this server's key from now on?
bool askTrust(QWidget* parent, const core::SshProfile& p, const QString& fingerprint);

// The password (or the key's passphrase) of a server that has none saved, or that didn't accept `tried` (typed now, or
// kept from before). keep: the box was ticked the last time.
std::optional<asks::Typed> askSecret(QWidget* parent, const core::SshProfile& p, const QString& tried, bool typed, bool keep);
// Is what went wrong something a password or a passphrase can help with?
bool secretHelps(const core::SshProfile& p, const QString& error, const QString& tried);

// Set Up Key Sign-In: signs in once with the password, makes the key if there's none (an existing key is used, never
// replaced), adds it to the server's ~/.ssh/authorized_keys, signs in with the key alone to check, and copies it into
// WSL for rsync. Asks to trust a server seen for the first time, and about one with another key than before. done() on the window's thread.
struct KeySetup {
    bool ok = false;
    QString error;
    QString keyPath;
    bool made = false;                  // the key was made now
    bool wsl = false;                   // WSL has a copy
    QString wslNote;                    // why the copy for WSL failed
};
QString keySetupPath(const QString& typedKeyFile);   // the key file typed, else the usual one there, else ~/.ssh/id_ed25519
QString askKeySetupPassword(QWidget* parent, const core::SshProfile& p, const QString& keyPath, const QString& why);   // empty: cancelled
QString keySetupNote(const KeySetup& r);
void setUpKeySignIn(QWidget* parent, const core::SshProfile& p, const QString& password, const QString& keyPath,
                    const QString& passphrase, std::function<void(KeySetup)> done, bool accept = false);

// What a server is signed in to with: the password or key passphrase typed since the app was started, if it worked, else
// the one kept in the password store. A typed one is only in memory, and only for this very address, port, user and way.
QString serverSecret(const core::SshProfile& p);
void serverSecretWorked(const core::SshProfile& p, const QString& secret, bool keep);
void forgetTypedSecret(const core::SshProfile& p);

// Tells every page that a server can be signed in to now, so those that wait for its password (or its key) connect by themselves.
class SignIns : public QObject {
    Q_OBJECT
public:
    static SignIns& all();
signals:
    void worked(const QString& server);
};

// Connects conn to p: asks to trust a server seen for the first time, shows both keys of one that has another than before
// (NewKey.h), asks for a password or passphrase when none is
// saved (and offers to keep it), offers Set Up Key Sign-In when key sign-in can't work yet (no key on this PC, or the
// server doesn't know it), and tries again. updated(p) when the setup changed the server's settings (save them).
// done(ok, error) on the window's thread.
// Cancel in one of the questions: done() gets one of these as its error.
QString notSignedIn();                  // "Not signed in."
QString notTrusted();
bool wasCancelled(const QString& error);
// Does the server only want the password (or the key its passphrase)? Then a page says so (Notice::Server::asksSecret).
bool wantsSecret(const core::SshProfile& p, const QString& error);
// For a page that connects by itself when it's opened: with what is known, asking nothing. done()'s error is notTrusted()
// for a server that was never connected to, notSignedIn() for one whose password nobody has typed yet (it isn't even
// contacted then: a sign-in without a password would only be a refused one in its log).
void connectQuietly(SshConnection* conn, const core::SshProfile& p, std::function<void(bool, QString)> done);
// The server of that name in the list replaced by p (added if there's none).
void storeServer(QList<core::SshProfile>& servers, const core::SshProfile& p);
// typed: a password or passphrase typed just now, tried before a kept one.
// whileShown: the questions only while parent can be seen; if it can't be by then, that's a Cancel.
void connectServer(SshConnection* conn, const core::SshProfile& p, QWidget* parent, std::function<void(bool, QString)> done,
                   std::function<void(const core::SshProfile&)> updated = {}, bool whileShown = false, const QString& typed = {});
