// The card SAVED COMMANDS beside the Console: its search field, the list with its folders, what its two signs mean, and the
// buttons for a new command and a new folder. A click chooses, the arrow (a double-click, Enter) runs, a drag sorts. It
// changes the list itself; what a command does on a server is the page's.
#pragma once

#include "SlidingList.h"
#include "core/Commands.h"

#include <QHash>
#include <QWidget>

class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
struct Settings;
namespace pagetable {
class EmptyText;
}

// The list: a header for each folder, and its commands under it.
class CommandList : public SlidingList {
    Q_OBJECT
public:
    enum Role { IdRole = Qt::UserRole + 1, FolderRole, LineRole, AsksRole, PlanRole, WhyRole, CountRole, FoldedRole };
    explicit CommandList(QWidget* parent = nullptr);
    static bool isHeader(const QModelIndex& i) { return i.data(IdRole).toString().isEmpty(); }
    QRect arrowRect(const QModelIndex& i) const;             // the arrow that runs a command, in the viewport
    bool arrowShown(const QModelIndex& i) const;
    bool overArrow(const QModelIndex& i) const;

signals:
    void arrowClicked(const QString& id);
    void dragOver();                                         // let go, or given up

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    bool viewportEvent(QEvent* e) override;
    void dragStarts(QListWidgetItem* it) override;
    void dragEnds() override;

private:
    QPersistentModelIndex m_pressed;                         // its arrow is held down
};

class CommandsCard : public QWidget {
    Q_OBJECT
public:
    explicit CommandsCard(Settings& s, QWidget* parent = nullptr);

    // How a command's schedule is, for its sign and its tip. tone: "" (all is well), "warn", "off".
    struct Sign {
        QString tone, tip;
        bool operator==(const Sign&) const = default;
    };
    void setSigns(const QHash<QString, Sign>& signs);        // by the command's id
    // Why nothing that asks first can be done on the server in use now, as a sentence; empty: it can.
    void setHeld(const QString& why);
    void applyLook();                                        // after another theme was chosen
    void refresh();                                          // the list again, from the settings
    QString chosen() const;                                  // its id; empty: none, or a folder
    void choose(const QString& id);
    CommandList* list() const { return m_list; }
    QLineEdit* search() const { return m_search; }
    QMenu* menuFor(const QModelIndex& i);                    // a right click; tests

public slots:
    void newCommand();
    void newFolder();
    void edit(const QString& id);
    void remove(const QString& id);
    void bringBack();

signals:
    void changed();                                          // to be saved
    void runWanted(const QString& id);
    void typeWanted(const QString& id);                      // only typed in, whatever it is
    void scheduleWanted(const QString& id);
    void switchWanted(const QString& id, bool on);           // Turn On, Turn Off
    void outputWanted(const QString& id);
    void removeWanted(const QString& id);                    // it is on a schedule: its lines there go too
    void edited(const QString& id);                          // its name or its line is another one
    void said(const QString& text, const QString& tone, const QString& action, std::function<void()> run);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void dropped(int to);
    void setFolded(const QString& folder, bool on);
    void renameFolder(const QString& folder);
    void removeFolder(const QString& folder);
    void take(const QString& id);                            // out of the list, with Undo
    QString folderNow() const;                               // of what is chosen: where a new command goes
    void openEditor(const core::commands::Command& c, bool isNew);
    core::commands::Store& store() const;

    Settings& m_s;
    QLineEdit* m_search;
    QPushButton* m_add;
    CommandList* m_list;
    pagetable::EmptyText* m_empty;
    QHash<QString, Sign> m_signs;
    QString m_held;
};
