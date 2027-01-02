// The Files screen: one folder of the server as a list or as pictures, with what can be done in it. Nothing is ever
// written over: a name that's taken gets a number. Deleting exists only when the user turned it on in Settings, and then
// moves to the server's Trash.
#pragma once

#include "PhoneServer.h"

#include "app/Thumbs.h"
#include "core/FolderHistory.h"
#include "core/RemoteOps.h"

#include <QAbstractListModel>
#include <QSet>
#include <QTimer>
#include <QUrl>

class PhoneFiles : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.files")
    Q_PROPERTY(QString folder READ folder NOTIFY folderChanged)
    Q_PROPERTY(QString title READ title NOTIFY folderChanged)
    Q_PROPERTY(QString placeText READ placeText NOTIFY placeTextChanged)  // "Media Server, 1.5 TB free"
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY folderChanged)
    Q_PROPERTY(QVariantList above READ above NOTIFY folderChanged)       // the folders above, the nearest first: name, path
    Q_PROPERTY(QString cameFrom READ cameFrom NOTIFY folderChanged)      // after going up or back: the folder it was in
    Q_PROPERTY(bool pinned READ pinned NOTIFY placesChanged)
    Q_PROPERTY(QVariantList places READ places NOTIFY placesChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY countChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY folderChanged)       // the list shows what a search below found
    Q_PROPERTY(int selected READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedInfo READ selectedInfo NOTIFY selectionChanged)   // "13.1 GB"
    Q_PROPERTY(QString clipboard READ clipboard NOTIFY clipboardChanged)
    Q_PROPERTY(QString work READ work NOTIFY workChanged)                // "Copying 3 items..."
    Q_PROPERTY(double progress READ progress NOTIFY workChanged)         // 0 to 1; below 0: unknown
    Q_PROPERTY(QString waiting READ waiting NOTIFY workChanged)          // "Waiting for the network…": it was cut, and goes on by itself
    Q_PROPERTY(QString ended READ ended NOTIFY endedChanged)             // why a transfer broke off by itself; stays until it's closed
    Q_PROPERTY(QString workInfo READ workInfo NOTIFY workChanged)        // "120 of 900 MB, ~4 min left"; empty: it isn't counted
    Q_PROPERTY(QString held READ held NOTIFY heldChanged)                // an upload that isn't done and can't go on: Read Only is on. Which one, or nothing
    Q_PROPERTY(bool hiddenFiles READ hiddenFiles WRITE setHiddenFiles NOTIFY viewChanged)
    Q_PROPERTY(QString sortBy READ sortBy WRITE setSortBy NOTIFY viewChanged)
    Q_PROPERTY(bool grid READ grid WRITE setGrid NOTIFY viewChanged)
    Q_PROPERTY(int columns READ columns NOTIFY viewChanged)              // of pictures, on a phone held upright
    Q_PROPERTY(bool tall READ tall NOTIFY tallChanged)                   // a folder of films: pictures in a poster's shape
public:
    enum Role { NameRole = Qt::UserRole + 1, InfoRole, IsDirRole, PathRole, SelectedRole, EditableRole, KindRole,
                PictureRole, ReadyRole, TitleRole };

    PhoneFiles(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);
    ~PhoneFiles() override;

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_shown.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString folder() const { return m_folder; }
    QString title() const;
    QString placeText() const;
    QVariantList above() const;
    QString cameFrom() const { return m_from; }
    bool canGoUp() const { return !m_folder.isEmpty() && m_folder != QLatin1String("/"); }
    bool pinned() const;
    QVariantList places() const;
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    int count() const { return int(m_shown.size()); }
    int hiddenCount() const { return m_hiddenCount; }
    QString filter() const { return m_filter; }
    void setFilter(const QString& f);
    bool searching() const { return !m_searchText.isEmpty(); }
    int selectedCount() const { return int(m_selected.size()); }
    QString selectedInfo() const;
    QString clipboard() const;
    QString work() const { return m_work; }
    double progress() const { return m_progress; }
    QString workInfo() const { return m_workInfo; }
    QString waiting() const { return m_waiting; }
    QString ended() const { return m_ended; }
    Q_INVOKABLE void closeEnded() { setEnded(QString()); }
    QString held() const { return m_held; }
    Q_INVOKABLE void giveUpHeld();                            // it won't be gone on with
    // What is being changed on the server at the moment, or nothing. (An upload that waits for a connection changes nothing.)
    QString changing() const { return m_now && m_now->changes && !(m_resting && m_now->goesOn) ? m_work : QString(); }
    bool hiddenFiles() const { return m_store.on(QStringLiteral("hidden_files"), false); }
    void setHiddenFiles(bool on);
    QString sortBy() const { return m_store.text(QStringLiteral("sort"), QStringLiteral("name")); }
    void setSortBy(const QString& s);
    bool grid() const { return m_store.on(QStringLiteral("files_grid"), false); }
    void setGrid(bool on);
    int columns() const { return qBound(kFewest, m_store.number(QStringLiteral("files_columns"), 3), kMost); }
    bool tall() const { return m_tall; }
    static constexpr int kFewest = 2, kMost = 4;

    // For the pictures' provider (ThumbImages), and the tests.
    Thumbs& thumbs() { return m_thumbs; }
    // For a picture on the whole screen (PhonePicture).
    Q_INVOKABLE bool isPicture(const QString& name) const;
    Q_INVOKABLE int rowOf(const QString& path) const { return m_rows.value(path, -1); }
    QStringList pictures() const;                             // the paths of those in the list, in its order
    qint64 sizeOf(const QString& path) const;                 // -1: it isn't in the list
    // Everything the screen shows is there (--screenshot).
    bool settled() const { return !m_loading && m_thumbs.idle(); }

    Q_INVOKABLE void start();                                 // the media folder, or the home folder
    Q_INVOKABLE void open(const QString& path);
    Q_INVOKABLE void up();
    Q_INVOKABLE bool back();                                  // false: nowhere to go back to
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void searchBelow();                           // the filter's text, in every folder below this one
    Q_INVOKABLE void endSearch();
    Q_INVOKABLE void togglePin();
    Q_INVOKABLE bool stepView(int steps);                     // above 0: larger, from the list to fewer and larger pictures

    Q_INVOKABLE void toggleSelected(int row);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectOnly(int row);

    // These work on what's selected.
    Q_INVOKABLE void copy(bool cut);
    Q_INVOKABLE void paste();
    Q_INVOKABLE void forgetClipboard();
    Q_INVOKABLE void rename();
    Q_INVOKABLE void duplicate();
    Q_INVOKABLE void trash();
    Q_INVOKABLE void properties();
    Q_INVOKABLE void copyPath();
    Q_INVOKABLE QString selectedName() const;

    Q_INVOKABLE void newFolder();
    Q_INVOKABLE void newFile();
    Q_INVOKABLE void upload(const QList<QUrl>& files);
    Q_INVOKABLE void download();                              // what's selected, folders too, into the phone's Download folder
    Q_INVOKABLE void saveToPhone(const QUrl& to);             // the one file selected, where the user said
    Q_INVOKABLE void stopWork();
    static QString whyItStayed(const QStringList& paths, const QString& why);      // what couldn't go to a Trash (moveToTrash), in a sentence

signals:
    void folderChanged();
    void placeTextChanged();
    void tallChanged();
    void placesChanged();
    void loadingChanged();
    void countChanged();
    void filterChanged();
    void selectionChanged();
    void clipboardChanged();
    void workChanged();
    void endedChanged();
    void heldChanged();
    void viewChanged();
    void said(const QString& text);
    void propertiesReady(const QVariantMap& p);

private:
    bool staysPut(const QStringList& paths, const QString& verb);   // one of them has to stay where it is; that was said
    QString folderName(const QString& path) const;                       // "/": the system's drive, or "Everything"
    // A name asked for something in a folder, new or (old) there already. What's wrong with it stands under the box, also
    // what only the server knew: then it's asked again, with what was typed.
    struct Naming {
        QString title, text, yes, folder, old;
        std::function<QString(core::SshSession& s, const QString& path)> make;   // what went wrong, or nothing
    };
    void askName(const Naming& n, const QString& typed, const QString& trouble = QString());
    struct Item {
        core::RemoteEntry entry;
        QString path;
        QString under;                                        // the folder a search found it in
    };
    enum class How { Go, Back, Quiet };
    void load(const QString& path, How how);
    void cancelSearch();
    void show();                                              // m_all, filtered and sorted, as the list
    void startPictures();                                     // a second line to the server, for the pictures
    void lookForPictures();
    void pictureArrived(const QString& path);
    void lookForSpace();
    void weighChosen();                                       // how much is in the chosen folders
    QList<Item> chosen() const;
    void moveToTrash(const QStringList& paths);
    void job(const QString& text, const QString& command, const QString& done, std::function<void()> worked = {});   // worked: when all of it did
    void setWork(const QString& text, double progress = -1, const QString& info = QString());
    // Something that is on its way over a connection of its own (so the folders go on answering), one at a time.
    struct Transfer {
        QString text, info, done;                             // info: what stands under the bar at first
        std::function<QString(core::SshSession&, Transfer&)> work;   // what went wrong, or nothing
        std::function<void()> then;                           // comes after it instead of `done` and a fresh look at the folder
        bool changes = false;                                 // something on the server: not with Read Only
        bool goesOn = false;                                  // when it's cut: it waits, and `work` begins again where it was
        std::function<QString()> left;                        // given up while it waits: tidies up, and says what is left of it
        std::function<void()> over;                           // it's over, whichever way
        std::shared_ptr<std::atomic_bool> stop = std::make_shared<std::atomic_bool>(false);
        std::atomic<qint64> moved{0};                         // pieces that went over the connection
        qint64 movedBefore = 0;
        int tries = 0;                                        // without a piece in between
        bool begun = false;
    };
    using Work = std::shared_ptr<Transfer>;
    // For what the server does by itself: it changes something there.
    void change(const QString& text, std::function<QString(core::SshSession&, std::shared_ptr<std::atomic_bool>)> work, const QString& done,
                std::function<void()> then = {});
    void begin(Work t);
    void run();
    void rest();                                              // waits for the connection
    void showWait();
    void connectionChanged();
    void finish(const QString& error);
    class Meter;                                              // says how far a transfer is
    struct Wanted;                                            // the files a download is about
    void fetch(std::shared_ptr<Wanted> w);
    void send(const UnfinishedUpload& u, bool again);
    void goOnUploading();                                     // with what an earlier run of the app didn't finish
    void lockTurned();                                        // Read Only was switched on or off
    void showHeld();

    PhoneStore& m_store;
    PhoneServer& m_server;
    std::function<void(const Question&, Answer)> m_ask;
    QString m_folder, m_from, m_error, m_filter, m_searchText;
    QList<Item> m_all, m_shown;
    QHash<QString, int> m_rows;                               // a path's place in m_shown
    Thumbs m_thumbs;
    QHash<QString, int> m_stamps;                             // counts an item's pictures: a new one is drawn again
    bool m_tall = false;
    qint64 m_free = -1;                                       // bytes where this folder is
    QHash<QString, qint64> m_weights;                         // folder -> everything in it; -1: asked, or it can't be said
    QTimer m_weigh;
    QSet<QString> m_selected;                                 // paths
    int m_hiddenCount = 0;
    bool m_loading = false;
    int m_round = 0;
    std::shared_ptr<std::atomic_bool> m_finding;              // a search is on its way; true ends it
    core::FolderHistory m_history;
    QStringList m_clip;
    bool m_cut = false;
    QHash<QString, bool> m_clipDirs;
    void setEnded(const QString& why);
    QString notConnected() const;
    QString m_work, m_workInfo, m_ended, m_held;
    int m_heldSaid = 0;                                       // the upload it was said of already
    bool m_locked = false;                                    // Read Only, as far as lockTurned() knows, of
    QString m_lockOf;                                         // this server
    QString m_waiting, m_soFar, m_about;                      // how far it is and which file, for the time it waits
    Work m_now;
    bool m_resting = false;                                   // m_now waits: nothing of it runs
    bool m_wasOn = false, m_wasOffline = false;
    QTimer m_next;                                            // its next try, with the server connected
    double m_progress = -1;
    std::unique_ptr<SshConnection> m_side;                    // for transfers
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
};
