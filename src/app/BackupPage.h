// Server Config Backup (Tools): the files that make a server what it is are copied to a folder on this PC, by hand or at a set time;
// what changed on the server since is shown line by line; and single files can be put back. What it does is in BackupRunner;
// this is how it looks and what it asks.
#pragma once

#include "BackupRunner.h"
#include "Page.h"
#include "Settings.h"
#include "core/SetupBackup.h"

#include <QHash>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

class Dashboard;
class ElideLabel;
class ListTable;
class Notice;
class PathCombo;
class PathField;
class JellyfinClient;
class QBoxLayout;
class CustomWhen;
class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QStackedWidget;
class QStandardItemModel;
namespace backupparts {
class HeadText;
class LinesView;
class PartRow;
}  // namespace backupparts
namespace pagetable {
class EmptyText;
}

class BackupPage : public Page {
    Q_OBJECT
public:
    explicit BackupPage(Settings& s, QWidget* parent = nullptr);

    QString key() const override { return QStringLiteral("backup"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString serverInUse() const override;
    QString title() const override { return QStringLiteral("Server Config Backup"); }
    QMenu* toolsMenu() override { return m_menu; }
    QString statusText() const override;
    QString statusTone() const override;
    bool activityShown() const override { return false; }
    void applyLook() override;
    void setCardsLocked(bool locked) override;
    void resetView() override;
    void saveState() override;
    void unitsChanged() override;
    void takeKeyboard() override;
    void selectAll() override;
    QList<Doing> doing() const override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void log(const QString& text, bool detailed = false) override;

    void setJellyfin(JellyfinClient* c);
    void setInUse(std::function<bool(const QString& server)> f) { m_inUse = std::move(f); }
    void serversChanged();
    void showSampleForScreenshot();

    // For the tests
    BackupRunner* runner() const { return m_runner; }
    Dashboard* board() const { return m_board; }
    QString chosen() const { return m_id; }                       // the backup that is looked at
    void choose(const QString& id);
    void restoreFrom(const QString& id, const QStringList& paths);  // asks: the Restore window
    QString whyNoRestore() const;

signals:
    void serverEdited();
    void serversWanted();
    void serverEditWanted(const QString& name);
    void guideWanted(const QString& page);

protected:
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void makeBoard();
    void makeIn(class QVBoxLayout* b);
    void makeWhen(QVBoxLayout* b);
    void makeAgainst(QVBoxLayout* b);
    void makeMenu();
    void showAll();
    void showIn();
    void showWhen();
    void showBottom();
    void fillBackups();
    void showAgainst();
    void showLines();
    void placeAgainst();
    const core::backup::Pair* pair() const;                       // the file whose lines are shown
    QStringList picked() const;                                   // files the user chose by hand in the list
    void openRestore(const std::shared_ptr<BackupRunner::Plan>& plan, const QStringList& paths, const QHash<QString, QByteArray>& whole);
    void askPasswords(const std::shared_ptr<BackupRunner::Plan>& plan, const BackupRunner::Choice& c, const QList<QPair<core::backup::Row, QList<int>>>& missing);
    void restoreNow(const std::shared_ptr<BackupRunner::Plan>& plan, const BackupRunner::Choice& c);
    void restored(const core::backup::Restored& r, qsizetype asked);
    void addFiles();
    void setPassword();
    void chooseFolder();
    void checkIt(const QString& id);
    void remove(const QStringList& ids);
    void saveKeys(const QString& id);
    QStringList chosenOnes() const;                               // the backups that are marked, at least the one that's looked at
    void showDetails(const QString& title, const QString& text);

    Settings& m_s;
    BackupRunner* m_runner;
    QPointer<JellyfinClient> m_jelly;
    QMenu* m_menu;
    std::function<bool(const QString&)> m_inUse;
    QString m_id;
    core::backup::Against m_against;
    bool m_chosen = false;                                        // another one than the newest is looked at
    bool m_filling = false, m_byHand = false, m_planning = false, m_adding = false;
    quint64 m_linesNumber = 0;
    QTimer m_day;                                                 // "3 Days Ago" goes on

    Notice* m_notice;
    Dashboard* m_board;
    backupparts::HeadText *m_inHead, *m_againstHead;
    QHash<QString, backupparts::PartRow*> m_parts;
    QPushButton *m_add, *m_password;
    PathCombo* m_server;
    PathField* m_folder;
    QPushButton* m_choose;
    QComboBox *m_when, *m_keep, *m_tell;
    CustomWhen* m_custom = nullptr;
    QLabel *m_note, *m_next;
    ListTable *m_backups, *m_changes;
    QStandardItemModel *m_backupRows, *m_changeRows;
    pagetable::EmptyText* m_noBackups;
    QStackedWidget* m_againstStack;
    QWidget* m_both;
    QBoxLayout* m_bothRow;
    backupparts::LinesView* m_lines;
    Notice* m_againstNotice;
    QFrame* m_bottomBar;
    ElideLabel* m_bottom;
    QPushButton *m_restore, *m_now;
};
