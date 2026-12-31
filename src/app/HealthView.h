// Health and Alerts, the second tab of the Overview page: what needs attention now, the drives' health, what has been, and
// the rules. It shows what the watching (Alerts.h) knows and asks no server by itself; what a button does on a server (a
// container's log, starting it again) goes over a connection of its own, opened by that click.
#pragma once

#include "Alerts.h"
#include "Settings.h"
#include "core/Docker.h"

#include <QDialog>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <functional>

class CardBoard;
class DockerHost;
class ElideLabel;
class ListTable;
class Page;
class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QMenu;
class QPushButton;
class QStandardItemModel;
class QToolButton;
class QVBoxLayout;
class SshConnection;

namespace pagetable {
class EmptyText;
}

// A thing that needs attention: its icon, what it is, a sentence, and at most two buttons, under the words where it's narrow.
class HealthRow : public QWidget {
    Q_OBJECT
public:
    struct Do {
        QString text;
        std::function<void()> run;
        QString whyNot;                                  // greyed out: why
        QString tip;
        bool primary = false;
    };
    struct What {
        QString key;                                     // of an alert; else what the row is about
        QString icon, tone;                              // FileIcons.h; "warn", "err", "ok", "muted"
        QString title, text;
        QList<Do> does;
    };
    explicit HealthRow(QWidget* parent = nullptr);
    void set(const What& w);
    const What& what() const { return m_what; }
    void setLine(bool on);                               // a line above it: all but the first one
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    void place();
    void paintIcon();
    What m_what;
    bool m_line = false, m_under = false;
    QGridLayout* m_grid;
    QLabel *m_icon, *m_title, *m_text;
    QWidget* m_buttons;
    QList<QPushButton*> m_does;
};

class HealthView : public QWidget {
    Q_OBJECT
public:
    HealthView(Settings& s, Page* page);
    ~HealthView() override;

    QWidget* chooser() const;                            // which servers are watched: it stands beside the tabs
    CardBoard* board() const { return m_board; }
    void refresh();                                      // everything, as Alerts has it now
    void resetView();
    QMenu* alertMenu(const QString& key);                // tests: the right-click menus
    QMenu* driveMenu(const QString& server, const QString& id);
    QMenu* historyMenu(const QList<qint64>& numbers);
    void showDetails(const QString& server, const QString& id);

signals:
    void changed();                                      // something to save
    void serverEdited();                                 // connecting set something up in its settings
    void serversWanted();
    void pageWanted(const QString& key);
    void dashboardWanted(const QString& server);
    void spaceWanted(const QString& server, const QString& folder, const QString& title);
    void consoleWanted(const QString& server, const QString& command);       // typed there, not run
    void guideWanted(const QString& article);

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void buildNow(QVBoxLayout* v, QLabel* title);
    void buildDrives(QVBoxLayout* v, QLabel* title);
    void buildHistory(QVBoxLayout* v);
    void buildRules(QVBoxLayout* v);
    void fillNow();
    void fillDrives();
    void fillHistory();
    void fillRules();
    void fillBottom();
    void fillChooser();
    void quietChanged();
    HealthRow::What rowOf(const core::health::Alert& a);
    ElideLabel* besideTitle(QLabel* title);
    QString namedText(const QString& server, const QString& text) const;     // with the server's name, where there are several
    // Something on a server, by a click: connected first (with questions, if it needs them), then done.
    void with(const QString& server, std::function<void()> then);
    void startContainer(const QString& server, const QString& name);
    void stayedOn(const QString& server, const QString& name);
    void showContainerLog(const QString& server, const QString& name);
    void showServiceLog(const QString& server, const QString& name);
    void withContainer(const QString& server, const QString& name, std::function<void(const core::docker::Container&)> then);
    void connectTo(const QString& server);

    Settings& m_s;
    Page* m_page;
    CardBoard* m_board;
    QWidget* m_choose;
    QToolButton* m_servers;
    ElideLabel *m_nowSub, *m_drivesSub, *m_last;
    QVBoxLayout* m_rows;
    QList<HealthRow*> m_now;
    QPushButton* m_look;

    ListTable *m_drives, *m_history;
    QStandardItemModel *m_driveModel, *m_historyModel;
    pagetable::EmptyText *m_noDrives, *m_noHistory;
    QWidget* m_drivesHelp;
    QString m_helpFor;                                   // what the help under the drives was made for

    struct RuleRow {
        QCheckBox* on;
        QLabel* why;
        QComboBox *when, *tell;
    };
    QHash<int, RuleRow> m_rules;
    QComboBox *m_quietFrom, *m_quietTo;
    QList<QWidget*> m_quietRest;                         // the words around them, gone without quiet hours
    bool m_filling = false;

    SshConnection* m_conn;                               // for what a click does on a server
    DockerHost* m_docker;
    QString m_connectedTo;
    QString m_starting;                                  // the container that is being started: "server|name"
    QTimer m_clock;                                      // "1 minute ago"
};

// What a drive says, each value with a few words about what it means.
class DriveDetails : public QDialog {
    Q_OBJECT
public:
    DriveDetails(const QString& server, const core::smart::Disk& d, const core::smart::Verdict& v, QWidget* parent);
};
