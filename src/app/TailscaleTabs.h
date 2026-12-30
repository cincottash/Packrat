// What's under the Tailscale page's tabs. Each tab shows one part of the network (Tailnet has it) and asks for it when
// it's opened; without a key it says what a key would show there. A change goes to Tailscale at once, as on its website.
#pragma once

#include "Settings.h"
#include "Tailnet.h"

#include <QJsonObject>
#include <QWidget>

#include <functional>

class AskDialog;
class CardBoard;
class DaysBox;
class ListTable;
class Notice;
class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QStandardItemModel;
class QToolButton;
class QVBoxLayout;

class TailTab : public QWidget {
    Q_OBJECT
public:
    // needsKey: what a key shows here, said while there is none; empty: the tab has something to show without one.
    TailTab(Tailnet& net, Settings& s, const QString& needsKey, const QList<Tailnet::Part>& parts, QWidget* parent = nullptr);
    void opened();                            // it's looked at: asks for what isn't there yet or is older than a minute
    void load();                              // asks again
    void refresh();                           // shows what's there
    const QList<Tailnet::Part>& parts() const { return m_parts; }
    QWidget* content() const { return m_content; }
    bool showsNotice() const;                 // nothing to show yet: its middle says why, with the button that leads on
    virtual void resetView();                 // its cards; a tab adds its list
    virtual void saveState() {}
    virtual void applyLook() {}
    virtual void focusSearch() {}
    virtual bool unsaved() const { return false; }

signals:
    void said(const QString& text, bool problem);   // what a change came to
    void keyWanted();
    void settingsChanged();

protected:
    virtual void fill() = 0;
    // For a change that needs no dialog: says how it went.
    Tailnet::Done told(const QString& done);
    // Shows a dialog; what's said once it worked.
    void open(AskDialog* d, const QString& done);
    void copy(const QString& text, const QString& what = QString());   // to the clipboard, and says so
    ListTable* keep(ListTable* t);             // its layout is saved when it changes
    void onKeys(ListTable* t, std::function<void()> enter, std::function<void()> del);   // Enter and Delete in a list
    CardBoard* board(const QString& key);      // the tab's cards (once, before anything is put in)

    Tailnet& m_net;
    Settings& m_s;

private:
    QString m_needsKey;
    QList<Tailnet::Part> m_parts;
    QWidget* m_content;
    CardBoard* m_board = nullptr;
    Notice* m_notice;
    QDateTime m_asked;
};

namespace tailtabs {
TailTab* services(Tailnet& net, Settings& s);
TailTab* dns(Tailnet& net, Settings& s);
TailTab* users(Tailnet& net, Settings& s);
TailTab* rules(Tailnet& net, Settings& s);
TailTab* log(Tailnet& net, Settings& s);
TailTab* settings(Tailnet& net, Settings& s);
}  // namespace tailtabs

// Machines: the list, with a menu for each, and everything about the chosen one beside it.
class MachinesTab : public TailTab {
    Q_OBJECT
public:
    MachinesTab(Tailnet& net, Settings& s, QWidget* parent = nullptr);
    void setPrefs(const QJsonObject& prefs) { m_prefs = prefs; }
    QMenu* machineMenu(const core::ts::Machine& m, QWidget* parent);   // what can be done with it; greyed out with the reason
    core::ts::Machine chosen() const;
    void choose(const QString& nameOrId);
    void useForServer(const QString& server, const core::ts::Machine& m);
    ListTable* list() const { return m_table; }
    void resetView() override;
    void saveState() override;
    void focusSearch() override;
    void applyLook() override;

signals:
    void serverEdited();                       // a server got its Tailscale address here
    void openConsole(const core::SshProfile& server);
    void lookAgain();                          // this computer's own status is worth a look

protected:
    void fill() override;

private:
    void menuAt(int row, const QPoint& at);
    void showAll(const core::ts::Machine& m);  // everything about it, in a window
    void changeAddress(const core::ts::Machine& m);
    QString whyNoTest(const core::ts::Machine& m) const;
    const core::SshProfile* serverOf(const core::ts::Machine& m) const;
    QString serverText(const core::ts::Machine& m) const;   // "Media Server in Packrat"
    void showDetails();
    void testConnection(const core::ts::Machine& m);
    void sendFiles(const core::ts::Machine& m);
    void setNeverExpires(const core::ts::Machine& m, bool never);
    void rename(const core::ts::Machine& m);
    void removeMachine(const core::ts::Machine& m);

    QJsonObject m_prefs;
    ListTable* m_table = nullptr;
    QStandardItemModel* m_model = nullptr;
    QLabel* m_empty = nullptr;
    QLineEdit* m_search = nullptr;
    QComboBox* m_show = nullptr;
    CardBoard* m_cards = nullptr;
    QWidget* m_details = nullptr;
    QLabel* m_title = nullptr;
    QWidget* m_factsHolder = nullptr;
    QList<QPair<QString, QString>> m_facts;
    QCheckBox* m_never = nullptr;
    QLabel* m_neverNote = nullptr;
    QLabel* m_test = nullptr;
    QString m_testOf;                          // the machine m_test is about
    QString m_choice;                          // the machine the user chose: still that one when a search hid it for a while
    bool m_filling = false;
    QPushButton *m_console = nullptr, *m_copy = nullptr, *m_ping = nullptr, *m_rename = nullptr, *m_remove = nullptr;
    QToolButton* m_more = nullptr;
};
