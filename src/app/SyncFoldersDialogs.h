// The small windows of Sync Folders: a pair's name and folders (Add Pair…, Edit Pair…), a folder on the server to choose,
// and what became of every file in the last run.
#pragma once

#include "SyncFoldersRun.h"
#include "SyncPair.h"
#include "TailscaleDialogs.h"
#include "core/Ssh.h"

#include <QDialog>
#include <functional>

class ElideLabel;
class PathBar;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class SshConnection;
class SyncFolders;
struct Settings;

// Chooses a folder on a server. It has a line of its own, open only as long as the window.
class ServerFolderDialog : public QDialog {
    Q_OBJECT
public:
    ServerFolderDialog(const core::SshProfile& server, const QString& start, QWidget* parent);
    ~ServerFolderDialog() override;
    QString folder() const { return m_folder; }

signals:
    void chosen(const QString& folder);

private:
    void list(const QString& folder);
    void say(const QString& text, bool bad = false);
    void makeFolder();
    void updateButtons();
    core::SshProfile m_server;
    SshConnection* m_conn;
    QString m_folder;                   // the one that's listed; empty: none yet
    PathBar* m_path;
    QListWidget* m_list;
    QLabel* m_line;
    QPushButton *m_up, *m_new, *m_ok;
    int m_asked = 0;                    // answers to older questions are dropped
    bool m_connected = false;
};

class PairDialog : public AskDialog {
    Q_OBJECT
public:
    // from: the pair to change; without an id, a new one.
    PairDialog(SyncFolders* tab, const SyncPair& from, QWidget* parent);
    SyncPair pair() const;

signals:
    void done(const SyncPair& p);

private:
    void check();
    SyncFolders* m_tab;
    SyncPair m_from;
    QLineEdit *m_name, *m_pc, *m_folder;
    QComboBox *m_server, *m_direction;
    QPushButton* m_choose;
    QLabel *m_nameLine, *m_pcLine, *m_folderLine;
    bool m_named = false;               // the name was typed, so it doesn't follow the folder
};

// What became of every file: what didn't go first.
class SyncReport : public QDialog {
    Q_OBJECT
public:
    SyncReport(const QString& name, const QString& server, const syncrun::Report& r, QWidget* parent);
    static QString summary(const syncrun::Report& r, const QString& server);   // "7 files copied to Media Server, 7 to this PC, 3 older ones moved to the Trash."

private:
    QByteArray m_columns;
    QStringList m_keep;
};
