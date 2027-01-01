// What is wrong, and where it is put right: a message that names something the user can set or do elsewhere leads there with a
// click. "Packrat doesn't know where the films are on Media Server." opens that server's settings, with the keyboard in Media Folder.
//
// - A Place says what is meant (At), never where it stands today: only MainWindow::go() and the pages' leadTo() know that.
// - find() has the place for a text, out of one table (Fixes.cpp). So what comes out of core, out of work in the background and
//   out of jobs.json after the next start is covered as well. A sure case gives its Place itself: Page::failAt(text, place),
//   Jobs::failed(id, text, headline, place).
// - Where it is clickable: the bubble (Bubble.h), a failed job's row and its notification (Jobs.h), the notices in the middle
//   of a page (Notice.h), and every label with such a text (Labels, for the whole app).
//
// A new message with a place: give it a line in the table, and its text to the test fixes (jobs_tests).
#pragma once

#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>

class QLabel;
class QWidget;

namespace core {
struct SshProfile;
}

namespace fixes {

enum class At {
    Nowhere,
    // A server's settings
    ServerAddress, ServerPort, ServerUser, ServerSecret, ServerKey, ServerMediaFolder, ServerReadOnly,
    AddServer,
    ServerSignIn,                              // connected with all its questions: its key, its password
    // The app's settings
    LibraryFolder, YouTubeSignIn, DownloadTools, JellyfinKey,
    // On a page
    JellyfinSignIn, JellyfinAddress,
    AddChannel, ChannelFolder,
    StagingFolder, SourceFolder, TargetFolder,
    TorrentSignIn, TorrentPort, TorrentSaveTo, TorrentConnection, TorrentFeeds,
    TransferMethod, SyncPair,
    ProxySignIn, DuckDns, TailscaleKey, VpnSignIn,
    BackupFolder, BackupPassword,
    Last = BackupPassword
};

struct Place {
    At at = At::Nowhere;
    QString server = {};                       // for sure this one; else the one the text names, else the page's own (hint)
    QString item = {};                         // what it is about: a pair's id, "express"
    QString text = {};                         // what was said
    QString hint = {};
    explicit operator bool() const { return at != At::Nowhere; }
};

Place find(const QString& text, const QString& hint = {});        // Nowhere: nothing can be set or done elsewhere
QString words(At at);                          // the link's: "Set Media Folder…"
QString nameOf(At at);                         // "ServerMediaFolder", for the tests and the log
bool isServers(At at);                         // one of a server's settings
// Which server is meant; empty: none has been added.
QString serverOf(const Place& p, const QList<core::SshProfile>& servers, const QString& current);

// What a window or a page does with a place of its own. False: it isn't here, or can't be shown now.
class Holder {
public:
    virtual ~Holder() = default;
    virtual bool leadTo(const Place& p) = 0;
};

// Opens the place, a moment later: what was clicked may be gone by then, and some places are windows that wait for an answer.
// from: what was clicked. A window or a page around it that has the place itself shows it.
void go(const Place& p, QWidget* from = nullptr);
void setOpener(QObject* owner, std::function<void(const Place&)> f);        // the main window's

// The keyboard goes into the field, all of it is chosen, and a scrolled page moves to it.
void focus(QWidget* field);

// Every label whose text has a place can be clicked: the pointing hand, a line under it while the pointer is there, and the
// link's words as its tooltip. One for the app; main window and tests make it.
class Labels : public QObject {
public:
    explicit Labels(QObject* parent);
    static Place of(const QLabel* l);
    static void mark(QLabel* l, const Place& p);           // for sure this one, whatever the label says (Nowhere: none)
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void enter(QLabel* l);
    void leave();
    QPointer<QLabel> m_over;
    bool m_hadCursor = false, m_ownTip = false;
    QPoint m_pressed;
};

}  // namespace fixes
