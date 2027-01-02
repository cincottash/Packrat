// The small windows of Sync Folders: a pair's name and folders (Add Pair…, Edit Pair…), a folder on the server to choose,
// and what became of every file in the last run.
#pragma once

#include "SyncFoldersRun.h"
#include "SyncPair.h"
#include "TailscaleDialogs.h"
#include "core/Ssh.h"

#include <QAbstractButton>
#include <QDialog>
#include <functional>

class ElideLabel;
class PathBar;
class QCheckBox;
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
    QAbstractButton* m_up;
    QPushButton *m_new, *m_ok;
    int m_asked = 0;                    // answers to older questions are dropped
    bool m_connected = false;
};

// One of several choices, as a panel: its name, and under it what it means. Side by side in one parent only one is on.
class ChoicePanel : public QAbstractButton {
    Q_OBJECT
public:
    ChoicePanel(const QString& title, const QString& about, QWidget* parent = nullptr);
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override { return {480, heightForWidth(qMax(width(), 480))}; }

protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }

private:
    QFont bold() const;
    const QString m_about;
};

class PairDialog : public AskDialog {
    Q_OBJECT
public:
    // from: the pair to change; without an id, a new one.
    PairDialog(SyncFolders* tab, const SyncPair& from, QWidget* parent);
    SyncPair pair() const;
    syncpair::How how() const;

signals:
    void done(const SyncPair& p);

private:
    void check();
    SyncFolders* m_tab;
    SyncPair m_from;
    QLineEdit *m_name, *m_pc, *m_folder;
    QComboBox* m_server;
    QList<ChoicePanel*> m_hows;         // in the order of syncpair::hows()
    QCheckBox* m_trash;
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
