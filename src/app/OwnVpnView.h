// VPN page > My VPNs: the list of the user's own VPNs (OwnVpns), each with its state and a Connect button, and beside it
// everything about the chosen one. Both are cards: dragged, sized, folded and locked as on the other pages (CardBoard).
#pragma once

#include "OwnVpns.h"

#include <QElapsedTimer>
#include <QWidget>

class CardBoard;
class DetailsCard;
class ListTable;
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
    void choose(const QString& key);
    QString chosenKey() const;
    QMenu* menuFor(const QString& key);        // what can be done with it; greyed out with the reason
    void toggle(const QString& key);           // connects it, or disconnects
    void resetView();
    void saveState();
    void applyLook();
    void refresh();

signals:
    void settingsChanged();

private:
    void showDetails();
    void rename(const QString& key);
    void remove(const QString& key);

    Settings& m_s;
    OwnVpns& m_own;
    CardBoard* m_board;
    ListTable* m_table = nullptr;
    QStandardItemModel* m_model = nullptr;
    pagetable::EmptyText* m_empty = nullptr;
    DetailsCard* m_details = nullptr;
    QPushButton *m_go, *m_rename;
    QToolButton* m_more;
    bool m_finished = false;
    QString m_last;                            // a double-click on a Connect button is one click
    QElapsedTimer m_since;
};
