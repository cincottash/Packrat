// A page's dashboard: the grid of cards (DashGrid) in its scroll area, and beside it, while the user customizes it, the list
// of every card there is, each with a tick (Overview, VPN, Jellyfin).
#pragma once

#include "DashGrid.h"

#include <QHash>
#include <QWidget>

class QCheckBox;
class QFrame;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

class Dashboard : public QWidget {
    Q_OBJECT
public:
    Dashboard(Settings& s, const QString& key, QWidget* parent = nullptr);
    DashGrid* grid() const { return m_grid; }
    void add(const DashGrid::Kind& k) { m_grid->add(k); }
    void start();                              // after the last add()
    bool customizing() const { return m_customizing; }
    void setCustomizing(bool on);
    void resetView();
    QCheckBox* tick(const QString& id) const { return m_ticks.value(id); }
    QPushButton* resetButton() const { return m_reset; }
    QPushButton* undoButton() const { return m_undo; }
    QCheckBox* snapBox() const { return m_snap; }
    void setLocked(bool locked);              // Lock Cards: no card comes or goes either
    QScrollArea* area() const { return m_area; }

protected:
    void resizeEvent(QResizeEvent* e) override;

signals:
    void changed();                            // something to save
    void customizingChanged(bool on);

private:
    void fillList();
    void showTicks();
    void giveRoom();                          // the list beside the cards, or over them
    void placeList();
    void showList(bool shown);

    DashGrid* m_grid;
    QScrollArea* m_area;
    QFrame* m_list;
    QWidget* m_shade;                         // the soft shadow of the list where it lies over the cards
    QVBoxLayout* m_rows;
    QLabel* m_held;                           // why nothing can be ticked
    QToolButton* m_side;                      // the list lies over the cards: to their other side
    bool m_over = false, m_atLeft = false;
    QPushButton *m_undo, *m_reset;
    QCheckBox* m_snap;                        // Snap Cards to Each Other
    QHash<QString, QCheckBox*> m_ticks;
    QHash<QString, QToolButton*> m_parts;
    bool m_customizing = false;
};
