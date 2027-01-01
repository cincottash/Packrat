// The YouTube page (Sources > YouTube): channels and their options on the left; the chosen channel's videos, the
// download's progress and the Activity log on the right; Check for New Videos and Start / Pause / Stop Download in
// its bottom bar.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "SettingsDialog.h"
#include "core/DownloadQueue.h"
#include "core/Engine.h"

#include <QDate>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <functional>
#include <memory>

class QAction;
class QActionGroup;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class SlidingList;
class QMenu;
class ActivityLog;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;
class Cards;
class Net;
class Shortcuts;
class SteadyLines;
class ThumbPreview;
class Tools;
namespace pagetable {
class EmptyText;
}
class VideoFilter;
class VideoModel;
class VideoTable;

class YouTubePage : public Page, public GoSource {
    Q_OBJECT
public:
    // tools: the download tools (nullptr with the sample engine, which needs none).
    YouTubePage(Settings& s, core::Engine* engine, Tools* tools, QWidget* parent = nullptr);
    ~YouTubePage() override;
    // Asks Jellyfin to look at its libraries with the Jellyfin page's sign-in, when there is no API key. false: nobody is
    // signed in there who may ask for it.
    using Said = std::function<void(bool ok, const QString& text)>;
    void setJellyfinScan(std::function<bool(Said)> f) { m_jellyfinScan = std::move(f); }

    QString key() const override { return QStringLiteral("youtube"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("YouTube"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    void addViewItems(QMenu* view) override;
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    void setActivityShown(bool shown) override;
    bool activityShown() const override;
    void resetView() override;
    void focusSearch() override;
    void selectAll() override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void saveState() override;
    QList<Doing> doing() const override;
    void log(const QString& text, bool detailed = false) override;

    QList<core::Channel> channels() const;
    void setChannels(const QList<core::Channel>& channels);
    void selectChannel(int index);
    void goToVideo(const QString& channel, const QString& id);
    void startDownload();
    void hoverRowForShots(int row) { showPreview(row); placePreview(row); }
    void openSettings(int page = 0, const QString& option = {});   // the Settings window, at this page (and option)
    void setServerWork(const SettingsDialog::ServerWork& w) { m_serverWork = w; }   // for its Servers page
    void setShortcuts(Shortcuts* s) { m_shortcuts = s; }   // for the Settings window's Keyboard Shortcuts page
    void unitsChanged() override;
    bool isSample() const { return m_engine->isSample(); }
    // --update-all: check every channel and download what's chosen, with no window and no dialogs. The Activity
    // lines also go to update-all.log in the app data folder. unattendedDone() at the end.
    void runUnattended();
    void updateAll();                            // the scheduled update, done by the window that is open
    void handOver();                             // the unattended one ends for a window
    // Automatic Checks of Channels: the window, and the channels whose time has come (looked at three times a minute).
    void openChecks();
    void checkWhatIsDue();
    void checkAsInSettings();              // every channel without a time of its own, and what is ticked is downloaded then
    void setClock(std::function<QDateTime()> f) { m_clock = std::move(f); }   // tests
    // Looks in the channels' folders again (all channels when ids is empty), on a worker thread: downloaded videos
    // whose files are gone become Deleted (unticked), videos found there become Downloaded. By itself at the start,
    // when a channel is chosen and when the window is used again (not more often than every few seconds a channel);
    // manual: Refresh From Disk, which also says when nothing changed. diskRefreshed() when the results are in.
    void refreshFromDisk(const QStringList& ids, bool manual);

signals:
    void unattendedDone(int exitCode);
    void diskRefreshed();

protected:
    bool eventFilter(QObject* watched, QEvent* e) override;

private:

    // Building the page
    void buildMenus();
    QWidget* buildLeft();
    QWidget* buildRight();
    QWidget* buildBottom();
    QFrame* makeCard(const QString& title, QVBoxLayout** body, QLabel** titleLabel = nullptr);
    QToolButton* linkButton(const QString& text);
    void setCardOpen(const QString& name, bool open, bool save = true);
    void setupCardMover();

    // Channels
    core::Channel* current() const;
    int currentIndex() const;
    core::Channel* channelById(const QString& id) const;
    void refreshChannelList();
    void showChannel();
    void loadChannelOptions();
    void channelOptionsChanged();
    void checkFolder();                     // the red line under Save To, once a folder was typed or chosen
    bool canSaveTo(const core::Channel& c) const;   // it has a folder, and nothing is known against it
    // Keep: every video, or only the newest ones. Fewer than before deletes files, so it's asked first.
    void fillKeep(int keep);
    void keepPicked();
    void useForNewChannels();
    void addChannel();
    void onLookedUp(const QString& url, const core::Channel& c);
    void onLookUpFailed(const QString& url, const QString& reason);
    void checkChannels(const QList<int>& indexes);
    void onChecked(const QString& channelId, const core::Channel& fresh);
    void withTools(std::function<void()> then);   // fetches missing download tools first (real engine)
    void applyEngineOptions();
    void writeChannelArt(const core::Channel& c);
    void onCheckFailed(const QString& channelId, const QString& reason);
    void checkEnded();                      // the last of the channels has answered
    // Shorts' lengths and dates, looked up after a listing (YouTube's Shorts tab gives neither).
    void fetchMissingDetails(const core::Channel& c);
    void onDetailsFound(const QString& channelId, const QString& videoId, int seconds, const QDate& uploaded);
    void applyDetails();
    void applyDiskResults(const QList<core::Channel>& scanned, bool manual);
    void removeChannel(int index);
    void moveChannel(int index, int by);
    void channelMenu(const QPoint& pos);
    void openFolder(const QString& folder);

    // Videos
    QList<int> selectedSourceRows() const;
    void chooseVisible(bool on);
    void toggleSelected();
    void setChosen(const QList<int>& rows, bool on);
    void videoMenu(const QPoint& pos);
    void copyLinks();                       // the selected videos' links, one per line
    QString whyNoChannel() const;           // empty when a channel is chosen
    QString whyNoFolder(const core::Channel* c) const;   // empty when the folder can be opened
    void showPreview(int proxyRow);         // the pointer is over this row now (-1: over none)
    void placePreview(int proxyRow);
    bool previewFloats() const;             // no strip for it beside the columns: it comes beside the pointer
    void applyPreviewRoom();               // the free strip right of the columns, while thumbnails are shown
    int previewWidth() const;
    void updateSummary();
    void updateEmptyText();
    void updateIncludeButton();
    // Include changed: kinds turned on tick their videos not downloaded yet, kinds turned off untick them and hide.
    void setIncluded(const QStringList& kinds);
    void clearStatuses(const QList<int>& rows);   // source rows
    void downloadAgain(const QList<int>& rows);
    void openVideo(const QModelIndex& row);        // on YouTube

    // Downloads
    void startOnly(const QSet<QString>& videoIds);   // these, whatever else is chosen
    bool loadNew();                                  // what checks found for channels whose new videos are downloaded; whether it began
    void beginDownload();
    void pauseDownload();
    void stopDownload();
    void retryFailed();
    void onJobStarted(const core::Job& job);
    void onJobFinished(const core::Job& job, const core::Outcome& outcome);
    void onAllDone(bool stopped);
    void updateButtons();
    void updateProgress();
    void reportJob();                            // the download that runs, in the window's list of jobs
    void afterDownload();

    void saveSettingsSoon();
    void saveChannelsSoon();
    void finishUnattended(int code);
    void logBad(const QString& text);       // red in Activity; no bubble

    std::function<bool(Said)> m_jellyfinScan;
    Settings& m_s;
    core::Engine* m_engine;
    Tools* m_tools = nullptr;
    Net* m_net = nullptr;
    QList<std::function<void()>> m_afterTools;   // waiting for the download tools
    bool m_startAfterCheck = false;              // the timed check downloads what it finds
    bool m_checkByHand = false;                  // Check for New Videos was clicked: its outcome is told
    int m_checked = 0, m_checkAdded = 0;         // of this round: channels that answered, videos found
    QStringList m_checkFailed;                   // ... and the channels that couldn't be checked
    QSet<QString> m_only;                        // the videos this run is for; empty: every chosen one
    QSet<QString> m_again;                       // ... whose files are replaced
    QHash<QString, QString> m_folderProblems;    // a Save To folder -> why nothing can be saved there
    QString m_toolsLine;                         // what the download tools are doing
    QString m_lastRun;                           // how the last download ended
    QString m_jobId, m_jobTitle, m_jobOf;        // in the list of jobs: what is downloaded, and whose it is
    bool m_sameJob = false;                      // what failed of it, once more
    bool m_bad = false;                          // log(): this line is about something that failed
    bool m_preparing = false;                    // Start clicked; the tools are being fetched or updated
    bool m_headless = false;                     // --update-all
    QTimer m_channelsSaveTimer;
    core::DownloadQueue* m_queue;
    QList<std::shared_ptr<core::Channel>> m_channels;
    QSet<QString> m_checking;              // channel ids being checked
    QString m_lookingUp;                   // the url being looked up

    // Bottom bar
    QPushButton* m_checkBtn = nullptr;
    QPushButton* m_diskBtn = nullptr;
    bool m_diskBusy = false;                 // a look at the folders is running on a worker thread
    QStringList m_diskAgain;                 // asked for meanwhile ("*": every channel)
    bool m_diskAgainManual = false;
    QHash<QString, qint64> m_diskLast;       // when each channel's folder was last looked at (ms since epoch)
    QTimer m_detailsTimer;                   // fills Shorts' details into the list a few times a second
    QHash<QString, QHash<QString, QPair<int, QDate>>> m_pendingDetails;   // channel -> video -> length, date
    QSet<QString> m_detailsAsked;            // channels whose missing details were asked for in this run
    int m_unattendedWaits = 0;               // --update-all: half-seconds waited for Shorts' details at the end
    QPushButton* m_chooseAll = nullptr;   // greyed out while the list shows nothing
    QPushButton* m_chooseNone = nullptr;
    QPushButton* m_startBtn = nullptr;
    QPushButton* m_pauseBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QLabel* m_startNote = nullptr;

    // Left column
    QScrollArea* m_leftScroll = nullptr;
    QVBoxLayout* m_leftCol = nullptr;
    QLineEdit* m_urlEdit = nullptr;
    QPushButton* m_addBtn = nullptr;
    QLabel* m_addNote = nullptr;
    SlidingList* m_channelList = nullptr;
    QFrame* m_channelsCard = nullptr;
    QWidget* m_optionsBody = nullptr;
    QLabel* m_optionsNote = nullptr;
    QLineEdit* m_csFolder = nullptr;
    QLabel* m_folderNote = nullptr;
    QComboBox* m_csQuality = nullptr;
    QComboBox* m_csFormat = nullptr;
    QComboBox* m_csNaming = nullptr;
    QComboBox* m_csSubs = nullptr;
    QComboBox* m_csSponsors = nullptr;
    QComboBox* m_csKeep = nullptr;
    QToolButton* m_asDefault = nullptr;
    bool m_loadingOptions = false;

    // Right column
    QVBoxLayout* m_rightCol = nullptr;
    QWidget* m_rightWidget = nullptr;
    QFrame* m_videosCard = nullptr;
    QFrame* m_progressCard = nullptr;
    QFrame* m_activityCard = nullptr;
    QLabel* m_videosTitle = nullptr;
    QToolButton* m_includeBtn = nullptr;     // Include: the chosen channel's kinds of uploads
    QList<QAction*> m_includeKinds;
    QAction* m_includeOnlyShorts = nullptr;
    QAction* m_includeAll = nullptr;
    QComboBox* m_rangeCombo = nullptr;
    QLineEdit* m_search = nullptr;
    VideoTable* m_table = nullptr;
    VideoModel* m_model = nullptr;
    VideoFilter* m_filter = nullptr;
    ThumbPreview* m_preview = nullptr;
    QTimer m_previewTimer;                   // it comes beside the pointer once that rests on a title
    QPoint m_pointer;                        // over the list, as last seen
    pagetable::EmptyText* m_emptyText = nullptr;
    SteadyLines* m_summary = nullptr;
    // The progress card: one of two pages, as high as the higher one, so nothing moves when a download starts or ends.
    QStackedWidget* m_progPages = nullptr;
    QLabel* m_idleTitle = nullptr;
    QLabel* m_idleLine = nullptr;
    SteadyLines* m_progLines = nullptr;      // a line for each download that may run at once
    QStringList m_slots;                     // ... which video has which line
    QProgressBar* m_progBar = nullptr;
    SteadyLines* m_progStats = nullptr;
    QLabel* m_progBytes = nullptr;
    QLabel* m_banner = nullptr;
    ActivityLog* m_log = nullptr;

    // Menus
    QMenu* m_menu = nullptr;
    QAction* m_thumbsAct = nullptr;
    QList<QPair<QAction*, std::function<QPushButton*()>>> m_buttonActions;
    QList<QAction*> m_channelActions;      // need a chosen channel
    QAction* m_removeAct = nullptr;        // also the channel list's (Delete there)
    QAction* m_retryAct = nullptr;
    QAction* m_clearStatusAct = nullptr;   // the selected videos' Failed, Unavailable or Deleted made blank
    QAction* m_libraryAct = nullptr;       // Open Library Folder
    QAction* m_channelFolderAct = nullptr; // Open Channel Folder
    QAction* m_copyLinksAct = nullptr;     // the chosen videos' links (Ctrl+C in the video list)
    QActionGroup* m_afterGroup = nullptr;
    Shortcuts* m_shortcuts = nullptr;
    SettingsDialog::ServerWork m_serverWork;

    Cards* m_cards = nullptr;
    QTimer m_saveTimer;
    QTimer m_uiTimer;                      // the Progress card, while a download runs
    QTimer m_autoCheckTimer;               // the check in Settings, of the channels without a time of their own
    QTimer m_dueTimer;
    std::function<QDateTime()> m_clock;
    QHash<QString, QDateTime> m_checkAgain;   // a check that failed by itself: not again before
    bool m_stoppedByHand = false;
};
