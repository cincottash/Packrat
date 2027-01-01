// VPN page > Custom VPNs: the list of the user's own VPNs (OwnVpns), each with its state and a Connect button, what was done
// under it, and beside it everything about the chosen one. All are cards: dragged, sized, folded and locked as on the other
// pages (CardBoard).
#pragma once

#include "OwnVpns.h"

#include <QElapsedTimer>
#include <QWidget>

#include <functional>

class ActivityLog;
class Dashboard;
class DetailsCard;
class ListTable;
class QLabel;
class QMenu;
class QPushButton;
class QStandardItemModel;
class QToolButton;

namespace pagetable {
class EmptyText;
}

class OwnVpnView : public QWidget {
    Q_OBJECT
public:
    OwnVpnView(Settings& s, OwnVpns& own, QWidget* parent = nullptr);
    ListTable* list() const { return m_table; }
    Dashboard* board() const { return m_board; }
    void choose(const QString& key);
    QString chosenKey() const;
    QMenu* menuFor(const QString& key);        // what can be done with it; greyed out with the reason
    void toggle(const QString& key);           // connects it, or disconnects
    void remove(const QString& key);           // out of the list, with an Undo
    void resetView();
    void saveState();
    void applyLook();
    void refresh();
    void setLines(const QStringList& lines);   // the Activity card
    void addLine(const QString& text, const QString& tone);
    bool activityShown() const;
    void setActivityShown(bool shown);
    // Asked before one connects (its key and name); it runs what it is given, or doesn't.
    void setGate(std::function<void(const QString&, const QString&, std::function<void()>)> gate) { m_gate = std::move(gate); }

signals:
    void settingsChanged();
    void activityToggled(bool shown);
    void filesDropped(const QStringList& files);   // WireGuard or OpenVPN files
    void told(const QString& text, const QString& tone, const QString& action, std::function<void()> run);   // Page::tell

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void showDetails();
    void showDrop(bool over);                  // the card of the list, while a file is held over the page
    void connectTo(const QString& key);
    void rename(const QString& key);
    void openLog(const QString& key);
    void tell(const QString& text, const QString& tone = {}, const QString& action = {}, std::function<void()> run = {}) { emit told(text, tone, action, std::move(run)); }

    Settings& m_s;
    OwnVpns& m_own;
    Dashboard* m_board;
    ListTable* m_table = nullptr;
    QStandardItemModel* m_model = nullptr;
    pagetable::EmptyText* m_empty = nullptr;
    DetailsCard* m_details = nullptr;
    QPushButton *m_go, *m_log;
    QToolButton* m_more;
    QLabel* m_note;                            // under the buttons: what is wrong with it and what helps, else how it works
    ActivityLog* m_activity;
    std::function<void(const QString&, const QString&, std::function<void()>)> m_gate;
    QString m_last;                            // a double-click on a Connect button is one click
    QElapsedTimer m_since;
};
