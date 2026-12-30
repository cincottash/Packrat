// The Tailscale page's dialogs. Each asks Tailscale while it is still open: it closes when that worked, and says inside
// what Tailscale had against it otherwise, so nothing typed is lost. Shown with open(): the window goes on working.
#pragma once

#include "Tailnet.h"
#include "core/TailscaleWords.h"

#include <QDialog>
#include <QPointer>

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
    void setWork(std::function<void(Tailnet::Done)> work) { m_work = std::move(work); }
    void setBusyText(const QString& text) { m_busyText = text; }     // while the work goes on
    void setReady(bool ready, const QString& why = QString());        // may OK be pressed; why not, as its tooltip
    void hint(const QString& text);                                  // what is wrong with what was typed, in red under it; empty: nothing
    QPushButton* okButton() const { return m_ok; }

public slots:
    void accept() override;

protected:
    void showEvent(QShowEvent* e) override;

signals:
    void worked(const QString& text);                                 // what the work brought (a link, a new key)

private:
    void showBusy(bool on);
    QVBoxLayout* m_body;
    QLabel* m_error;
    QPushButton *m_ok, *m_cancel;
    QPointer<QWidget> m_focus;
    std::function<void(Tailnet::Done)> m_work;
    QString m_busyText = QStringLiteral("Asking Tailscale…");
    bool m_ready = true, m_busy = false;
};

namespace tsdialogs {

AskDialog* key(Tailnet& net, QWidget* parent);                        // connecting to Tailscale, once
AskDialog* rename(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
AskDialog* routes(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
AskDialog* tags(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
AskDialog* address(Tailnet& net, const core::ts::Machine& m, QWidget* parent);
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
// One line to type (a nameserver, a domain); problem: what's wrong with it, or empty.
AskDialog* line(const QString& title, const QString& label, const QString& placeholder, const QString& okText,
                std::function<QString(const QString&)> problem, std::function<void(const QString&, Tailnet::Done)> work, QWidget* parent);
// Something shown once (a new key, a link), with Copy.
QDialog* once(const QString& title, const QString& text, const QString& secret, QWidget* parent);
// Everything known about a machine.
QDialog* details(const core::ts::Machine& m, const QString& server, QWidget* parent);

}  // namespace tsdialogs
