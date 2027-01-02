// Storage Cleanup (a tab of Storage Analyzer): what can go from a drive of the server without losing a film. It works with what
// the last Media Inspection found, never starts one by itself, and nothing is ticked beforehand. What is chosen is shown as an exact
// list first and then goes to the Trash of its drive; after 7 days that can be deleted for good here, by a click (RoomRunner).
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "RoomRunner.h"
#include "core/MakeRoom.h"

#include <QHash>
#include <QList>
#include <QMenu>
#include <QPointer>
#include <QSet>
#include <QShowEvent>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <optional>

class Dashboard;
class ElideLabel;
class LibraryCheckPage;
class ListTable;
class Notice;
class PathCombo;
class QFrame;
class QLabel;
class QPushButton;
class QStandardItemModel;
class QVBoxLayout;
class SearchBox;
struct Settings;
namespace backupparts {
class HeadText;
}
namespace librarycheck {
class AllBox;
}
namespace pagetable {
class EmptyText;
class RowFilter;
}
namespace roomparts {
class RoomBar;
class KindRow;
}

class RoomPage : public Page, public GoSource {
    Q_OBJECT
public:
    // checks: whose server, connection and findings it works with
    RoomPage(Settings& s, LibraryCheckPage* checks, QWidget* parent = nullptr);
    ~RoomPage() override;

    QString key() const override { return QStringLiteral("room"); }
    QString serverInUse() const override;
    QString title() const override { return QString::fromUtf8(core::room::kPageTitle); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    void setCardsLocked(bool locked) override;
    void resetView() override;
    void unitsChanged() override;
    void focusSearch() override;
    void takeKeyboard() override;
    void selectAll() override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void saveState() override;
    QList<Doing> doing() const override;
    void log(const QString& text, bool detailed = false) override;

    RoomRunner* runner() const { return m_run; }
    Dashboard* board() const { return m_board; }
    core::room::Kind kind() const { return m_kind; }
    void openKind(core::room::Kind k);
    // tests and the page's own clicks
    QList<core::room::Offer> chosen() const;                  // in the order they were ticked
    void tick(const QStringList& ids, bool on);
    void freeUp();                                            // looks once more, shows the exact list, and moves after a yes
    void emptyDue();
    void putBack();
    // place: "" as it opens, "chosen", "list" the exact list, "empty" the list of what goes for good
    void showSampleForScreenshot(const QString& place);

signals:
    void serversWanted();
    void serverEditWanted(const QString& name);
    void guideWanted(const QString& topic);
    void fileWanted(const QString& server, const QString& path);
    void pageWanted(const QString& key);

protected:
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void makeTop();
    void makeBoard();
    void makeFrom(QVBoxLayout* b);
    void makeList(QVBoxLayout* b);
    void makeTrash(QVBoxLayout* b);
    void makeMenu();
    void connected();                                         // the connection came or went
    void lookSoon();
    void showAll();
    void showNotice();                                        // in place of the cards, while there is nothing to show in them
    void showTop();
    void showKinds();
    void showList();
    void showTicks();
    void showTrash();
    void showBottom();
    void fillDrives();
    void rowMenu(const QPoint& at);
    QStringList marked() const;                               // the rows that are chosen in the list, by id
    QString whyNoFreeUp() const;
    QString driveName() const;
    void moved(const RoomRunner::Outcome& o);
    void offerUndo(const RoomRunner::Outcome& o);
    void undo();
    void told(const RoomRunner::Outcome& o, const QString& text, const QString& stayedTitle);
    void tellJob();
    bool isUsable() const;                                    // the cards are shown
    void saveSoon();

    Settings& m_s;
    LibraryCheckPage* m_checks;
    RoomRunner* m_run;
    QMenu* m_menu = nullptr;
    QTimer m_saveTimer, m_day;
    core::room::Kind m_kind = core::room::Kind::LeftOver;
    bool m_kindChosen = false;                                // by hand; until then the largest one is open
    QStringList m_chosen;                                     // ids of offers
    bool m_preparing = false, m_wasOpen = false, m_filling = false;
    std::optional<RoomRunner::Outcome> m_undo;
    QString m_jobId;                          // of what Jobs shows of it; empty: nothing

    Notice* m_notice;
    QString m_said;                                           // what m_notice shows
    QWidget* m_content;
    QFrame* m_top;
    PathCombo *m_drive = nullptr, *m_server = nullptr;
    ElideLabel* m_facts = nullptr;
    QLabel *m_sum = nullptr, *m_left = nullptr;
    roomparts::RoomBar* m_bar = nullptr;
    Dashboard* m_board = nullptr;
    backupparts::HeadText* m_listHead = nullptr;
    QHash<int, roomparts::KindRow*> m_kinds;
    SearchBox* m_search = nullptr;
    ListTable* m_table = nullptr;
    QStandardItemModel* m_model = nullptr;
    pagetable::RowFilter* m_filter = nullptr;
    pagetable::EmptyText* m_empty = nullptr;
    librarycheck::AllBox* m_all = nullptr;
    QLabel *m_trashText = nullptr, *m_trashMore = nullptr;
    QPushButton *m_emptyButton = nullptr, *m_back = nullptr;
    QFrame* m_bottomBar;
    ElideLabel* m_bottom;
    QPushButton *m_none, *m_go;
};
