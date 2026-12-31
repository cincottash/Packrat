// The Tailscale page's dialogs. Each asks Tailscale while it is still open: it closes when that worked, and says inside
// what Tailscale had against it otherwise, so nothing typed is lost. Shown with open(): the window goes on working.
#pragma once

#include "Tailnet.h"
#include "core/TailscaleWords.h"

#include <QComboBox>
#include <QDialog>
#include <QPointer>

class QFormLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

class AskDialog : public QDialog {
    Q_OBJECT
public:
    // danger: something is taken away; its button is red and Cancel is what Enter presses.
    AskDialog(const QString& title, const QString& okText, QWidget* parent, bool danger = false);
    QVBoxLayout* body() const { return m_body; }
    QLabel* say(const QString& text, bool muted = false);
    void question(const QString& text, const QString& more);          // as asks::sure: a sign, the question, what it means
    QFormLayout* form();                                              // a form in the body, and its rows:
    // A field with a line under it, as wide as the field: a muted hint, and in its place, in red, what's wrong. The line has
    // its room from the start (so many lines), so nothing moves. Under the first field stands what the work came to nothing for.
    QLabel* row(QFormLayout* f, const QString& label, QWidget* field, const QString& hint = QString(), int lines = 1);
    static void setHint(QLabel* line, const QString& text, bool wrong = false);   // wrong: its field gets a red border too
    QLabel* over(const QString& label, QLineEdit* field, const QString& hint = QString());   // one field alone, its label over it, as in asks::name
    void command(const QString& text);                                // one to type elsewhere: on a line of its own, with Copy
    void setWork(std::function<void(Tailnet::Done)> work) { m_work = std::move(work); }
    void setBusyText(const QString& text) { m_busyText = text; }     // while the work goes on, beside the buttons
    void setFoot(const QString& text);                                // ... and else: what the button will do, in a few words
    void onlyClose();                                                 // there is nothing to agree to: Close is the only button
    static QString notWanted() { return QStringLiteral("\u0001"); }  // the work's answer when somebody thought better of it: nothing is said
    void setReady(bool ready, const QString& why = QString());        // may OK be pressed; why not, as its tooltip
    void hint(const QString& text);                                   // what is wrong with what was typed, in red under it; empty: nothing
    QPushButton* okButton() const { return m_ok; }
    QHBoxLayout* foot() const { return m_foot; }                      // the row of the buttons, for something at its left

public slots:
    void accept() override;

protected:
    void showEvent(QShowEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

signals:
    void worked(const QString& text);                                 // what the work brought (a link, a new key)

private:
    void showBusy(bool on);
    void showProblem(const QString& text);
    QVBoxLayout* m_body;
    QHBoxLayout* m_foot;
    QLabel *m_doing, *m_error;
    QLabel* under(QVBoxLayout* v, QWidget* field, const QString& hint, int lines);
    QLabel* m_under = nullptr;                                        // the line of the first field
    QString m_why;
    QPushButton *m_ok, *m_cancel;
    QPointer<QWidget> m_focus;
    std::function<void(Tailnet::Done)> m_work;
    QString m_busyText = QStringLiteral("Asking Tailscale…"), m_footText;
    bool m_ready = true, m_busy = false;
};

// A number of days: the usual ones, and Other… for any from 1 to `most`.
class DaysBox : public QComboBox {
    Q_OBJECT
public:
    // title: of the small window behind Other… ("The Key Works For").
    DaysBox(const QString& title, const QList<int>& usual, int most, int now, QWidget* parent = nullptr);
    int days() const { return m_days; }
    void setDays(int days);

signals:
    void picked(int days);                                            // chosen by the user, and another number than before

private:
    void take(int days);
    QString m_title;
    QList<int> m_usual;
    int m_most, m_days = 0;
};

namespace tsdialogs {

AskDialog* key(Tailnet& net, QWidget* parent);                        // connecting to Tailscale, once
AskDialog* rename(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
AskDialog* routes(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
AskDialog* tags(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
// server: the app's server that is reached at this address, if any. It brings the new address (worked).
AskDialog* address(Tailnet& net, const core::ts::Machine& m, QWidget* parent, const QString& server = QString());
AskDialog* share(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
AskDialog* endSignIn(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
// server: the app's server that is reached through it, if any
AskDialog* remove(Tailnet& net, const core::ts::Machine& m, const QString& server, QWidget* parent);
AskDialog* service(Tailnet& net, const core::ts::Service& s, QWidget* parent);           // empty name: a new one
AskDialog* invite(Tailnet& net, QWidget* parent);
AskDialog* authKey(Tailnet& net, QWidget* parent);
AskDialog* webhook(Tailnet& net, QWidget* parent);
// danger: something is taken away (see AskDialog).
AskDialog* sure(const core::ts::Ask& ask, std::function<void(Tailnet::Done)> work, QWidget* parent, bool danger = true);
// One line to type (a nameserver, a domain); problem: what's wrong with it, or empty. hint: under the field.
AskDialog* line(const QString& title, const QString& label, const QString& placeholder, const QString& okText,
                std::function<QString(const QString&)> problem, std::function<void(const QString&, Tailnet::Done)> work, QWidget* parent,
                const QString& hint = QString());
// Something to pass on (a link) or to keep (a new key), with Copy; command: what to type with it on the other machine, "%1" is
// the secret. shownOnce: nobody can read it again, so it isn't closed without a question before it was copied.
QDialog* once(const QString& title, const QString& text, const QString& secret, QWidget* parent, const QString& command = QString(), bool shownOnce = true);
// Everything known about a machine.
QDialog* details(const core::ts::Machine& m, const QString& server, QWidget* parent);

}  // namespace tsdialogs
