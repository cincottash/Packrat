// What's under the Docker page's tabs: containers, Compose stacks, images, volumes and networks. Each is a list with a
// search field, a menu for each row and, for containers and stacks, everything about the chosen one beside it. The list
// and the chosen one are cards: dragged, sized, folded and locked as on the other pages (CardBoard).
#pragma once

#include "DockerHost.h"
#include "RowList.h"

#include <QWidget>

class CardBoard;
class QComboBox;
class QHBoxLayout;
class QLineEdit;
class QMenu;
class QPushButton;
class QToolButton;
class QVBoxLayout;

// The chosen thing beside its list: its name, what's known about it (values change in place), and its buttons.
class DetailsCard : public QWidget {
public:
    explicit DetailsCard(QLabel* title);   // title: of the card it is in
    void setTitle(const QString& text);
    void setFacts(const QList<QPair<QString, QString>>& facts, const QHash<QString, QString>& tones = {});   // tones: by the fact's name
    // Right under the name, so that the buttons are there in a low window too; and below the facts.
    QVBoxLayout* above() const { return m_above; }
    QVBoxLayout* below() const { return m_below; }

private:
    QLabel* m_title;
    QWidget* m_holder;
    QVBoxLayout *m_above, *m_below;
    QStringList m_names;
    QList<QLabel*> m_values;
};

class DockerTab : public QWidget {
    Q_OBJECT
public:
    DockerTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    void refresh() { fill(); }
    ListTable* list() const { return m_table; }
    void choose(const QString& id);
    QString chosenId() const;
    virtual QMenu* menuFor(const QStringList& ids) = 0;   // what can be done with these; greyed out with the reason
    void resetView();
    void saveState();
    void applyLook();
    void focusSearch();

signals:
    void said(const QString& text, bool problem);          // what a change came to
    void settingsChanged();
    void insideWanted(const QString& container);           // the console, inside this container
    void consoleWanted(const QString& folder);             // the console, in this folder of the server
    void fileWanted(const core::docker::Stack& s);         // a stack's file in the editor
    void containerWanted(const QString& id);               // shown under Containers

protected:
    virtual void fill() = 0;
    virtual void chosenChanged() {}                        // another row was chosen, or its values are new
    virtual void open(const QString&) {}                   // double-clicked
    // The search field, the Show box ("all" first) and the list. least, widths, fill: as in ListColumns; the first
    // column is the name, the last one the three dots. title: the list's card.
    void build(const QString& title, const QString& placeholder, const QList<QPair<QString, QString>>& shows, const QStringList& headers,
               const QList<pagetable::RowDelegate::Kind>& kinds, ListColumns columns, QByteArray* state);
    QPushButton* addButton(const QString& text, const QString& tip, std::function<void()> run);   // beside the Show box
    DetailsCard* addDetails();
    // The rows, the first cell of each with kIdRole, kStateRole and kTextRole; none: what's said while there is nothing.
    void put(const QList<QList<QStandardItem*>>& rows, const QString& none);
    DockerHost::Done told(const QString& good);
    // Asks, then starts it (the row shows how far it is). gone: something is taken away for it.
    void sure(const core::ts::Ask& ask, std::function<void()> run, bool gone = false);
    void showDetails();

    DockerHost& m_d;
    Settings& m_s;

private:
    ListTable* m_table = nullptr;
    QStandardItemModel* m_model = nullptr;
    pagetable::RowFilter* m_filter = nullptr;
    pagetable::EmptyText* m_empty = nullptr;
    QLineEdit* m_search = nullptr;
    QComboBox* m_show = nullptr;
    QHBoxLayout* m_top = nullptr;
    CardBoard* m_board = nullptr;
    DetailsCard* m_details = nullptr;
    QString m_title;
    bool m_finished = false;
};

class ContainersTab : public DockerTab {
public:
    ContainersTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;

protected:
    void fill() override;
    void chosenChanged() override;
    void open(const QString& id) override;

private:
    void run(const QStringList& ids, core::docker::Do what);
    void update(const core::docker::Container& c);
    void showLog(const core::docker::Container& c);
    QMenu* menuOf(const core::docker::Container& c);

    DetailsCard* m_card;
    QPushButton *m_startStop, *m_restart, *m_log, *m_inside, *m_web, *m_update;
    QToolButton* m_more;
};

class StacksTab : public DockerTab {
public:
    StacksTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;
    void start(const core::docker::Stack& s);
    QPushButton* newButton() const { return m_new; }

protected:
    void fill() override;
    void chosenChanged() override;
    void open(const QString& id) override;

private:
    void run(const core::docker::Stack& s, core::docker::StackDo what);
    void showLog(const core::docker::Stack& s);

    DetailsCard* m_card;
    QLabel* m_members;
    QPushButton *m_new, *m_startStop, *m_restart, *m_update, *m_log, *m_file;
    QToolButton* m_more;
};

class ImagesTab : public DockerTab {
public:
    ImagesTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;
    void download();

protected:
    void fill() override;
};

class VolumesTab : public DockerTab {
public:
    VolumesTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;

protected:
    void fill() override;

private:
    QPushButton* m_measure;
};

class NetworksTab : public DockerTab {
public:
    NetworksTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;

protected:
    void fill() override;
};
