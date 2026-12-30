// What's under the Docker page's tabs: containers, Compose stacks, images, volumes and networks. Each is a list with a
// search field, a menu for each row and, for containers and stacks, everything about the chosen one beside it. The list
// and the chosen one are cards: dragged, sized, folded and locked as on the other pages (CardBoard).
#pragma once

#include "DockerHost.h"
#include "RowList.h"

#include <QWidget>

#include <functional>

class ButtonRows;
class CardBoard;
class EmptyList;
class FactValue;
class QComboBox;
class QGridLayout;
class QHBoxLayout;
class QLineEdit;
class QMenu;
class QPushButton;
class QToolButton;
class QVBoxLayout;

// Names and their values under one another, each name beside its value's first line. The values change in place, can be
// marked and copied, and never break before a unit ("13.1 MB") or inside the path behind an arrow.
class FactGrid : public QWidget {
public:
    explicit FactGrid(QWidget* parent = nullptr);
    void set(const QList<QPair<QString, QString>>& facts, const QHash<QString, QString>& tones = {});   // tones: by the fact's name

private:
    QStringList m_names;
    QList<FactValue*> m_values;
};

// The chosen thing beside its list: its name, what's known about it (values change in place), and its buttons.
class DetailsCard : public QWidget {
public:
    explicit DetailsCard(QLabel* title);   // title: of the card it is in
    void setTitle(const QString& text);
    void setFacts(const QList<QPair<QString, QString>>& facts, const QHash<QString, QString>& tones = {});
    // Nothing is chosen: these words instead of all the rest, until the next facts.
    void setNothing(const QString& text);
    // Right under the name, so that the buttons are there in a low window too; and below the facts.
    QVBoxLayout* above() const { return m_above; }
    QVBoxLayout* below() const { return m_below; }

private:
    QLabel *m_title, *m_nothing;
    QWidget* m_all;
    FactGrid* m_facts;
    QVBoxLayout *m_above, *m_below;
};

// The containers of a stack: a dot, a name, since when it runs; a click shows it under Containers.
class MemberList : public QWidget {
    Q_OBJECT
public:
    struct Member {
        QString id, name, state, since, tone;
        bool operator==(const Member&) const = default;
    };
    explicit MemberList(QWidget* parent = nullptr);
    void set(const QList<Member>& members);
    const QList<Member>& members() const { return m_members; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void clicked(const QString& id);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    int rowHeight() const;
    int rowAt(const QPoint& at) const;
    QList<Member> m_members;
    int m_over = -1;
};

class DockerTab : public QWidget {
    Q_OBJECT
public:
    DockerTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    void refresh() { fill(); }
    ListTable* list() const { return m_table; }
    void choose(const QString& id);
    bool says(const QString& reason) const;                // the card of the chosen one says this as what went wrong
    QString chosenId() const;
    virtual QMenu* menuFor(const QStringList& ids) = 0;   // what can be done with these; greyed out with the reason
    void resetView();
    void saveState();
    void applyLook();
    void focusSearch();

signals:
    void said(const QString& text, bool problem);          // what a change came to
    void saidWith(const QString& text, const QString& action, std::function<void()> run);   // a problem, and what helps with it
    void checkWanted();                                    // whether there are newer images
    void settingsChanged();
    void insideWanted(const QString& container);           // the console, inside this container
    void consoleWanted(const QString& folder);             // the console, in this folder of the server
    void fileWanted(const core::docker::Stack& s);         // a stack's file in the editor
    void containerWanted(const QString& id);               // shown under Containers

protected:
    // What an empty list says, and what to do about it.
    struct Empty {
        QString title, text, button;
        std::function<void()> run = {};
        bool on = true;
    };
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
    void put(const QList<QList<QStandardItem*>>& rows, const Empty& none);
    // good: once it worked. bad: the first sentence when it didn't, before the reason ("web wasn't started.").
    DockerHost::Done told(const QString& good, const QString& bad = QString());
    // The same for something started: a program that ends at once was called started. So the lists are read again a moment
    // later, and if one of these (ids) isn't on any more, that is said, with the way to its log.
    DockerHost::Done toldStarted(const QString& name, const QStringList& ids, const QString& good, const QString& bad);
    bool fellOver(const QString& name, const QStringList& ids);
    virtual void showLogOf(const QString&) {}              // of a container (id)
    // Asks, then starts it (the row shows how far it is). gone: something is taken away for it.
    void sure(const core::ts::Ask& ask, std::function<void()> run, bool gone = false);
    void showDetails();
    bool eventFilter(QObject* o, QEvent* e) override;      // Escape in the search field

    DockerHost& m_d;
    Settings& m_s;

private:
    ListTable* m_table = nullptr;
    QStandardItemModel* m_model = nullptr;
    pagetable::RowFilter* m_filter = nullptr;
    EmptyList* m_empty = nullptr;
    QLineEdit* m_search = nullptr;
    QComboBox* m_show = nullptr;
    QHBoxLayout* m_top = nullptr;
    CardBoard* m_board = nullptr;
    DetailsCard* m_details = nullptr;
    QString m_title, m_choose;                             // m_choose: "Choose a container..."
    QString m_picked;                                      // the last one that was chosen, not just the first of a search
    bool m_finished = false, m_filling = false;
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
    void showLogOf(const QString& id) override;
    QMenu* menuOf(const core::docker::Container& c);

    DetailsCard* m_card;
    QPushButton *m_startStop, *m_restart, *m_log, *m_inside, *m_web, *m_update;
};

class StacksTab : public DockerTab {
public:
    StacksTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;
    // ended: how it went, for the one who asked for it; true: it has shown a failure itself, so the page needn't.
    using Ended = std::function<bool(bool ok, const QString& text)>;
    void start(const core::docker::Stack& s, Ended ended = {});
    QPushButton* newButton() const { return m_new; }
    void chooseWhenThere(const QString& name) { m_wanted = name; }   // a new one: as soon as it's in the list

protected:
    void fill() override;
    void chosenChanged() override;
    void open(const QString& id) override;

private:
    void run(const core::docker::Stack& s, core::docker::StackDo what);
    void showLog(const core::docker::Stack& s);
    void showLogOf(const QString& id) override;

    DetailsCard* m_card;
    MemberList* m_members;
    QString m_wanted;
    QPushButton *m_new, *m_startStop, *m_restart, *m_update, *m_log, *m_file;
};

class ImagesTab : public DockerTab {
public:
    ImagesTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;
    void download();

protected:
    void fill() override;

private:
    QPushButton* m_new;
};

class VolumesTab : public DockerTab {
public:
    VolumesTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;

protected:
    void fill() override;

private:
    void create();
    QPushButton *m_measure, *m_new;
};

class NetworksTab : public DockerTab {
public:
    NetworksTab(DockerHost& d, Settings& s, QWidget* parent = nullptr);
    QMenu* menuFor(const QStringList& ids) override;

protected:
    void fill() override;

private:
    void create();
    QPushButton* m_new;
};
