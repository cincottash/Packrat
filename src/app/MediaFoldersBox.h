// The media folders in a server's settings: the list with what each one holds and how much room is free there, and below it
// those that the server has but that aren't in the list yet. The server is only looked at while the app is connected to it, or
// when Look for Folders is pressed.
#pragma once

#include "core/MediaFolders.h"

#include <QDialog>
#include <QWidget>

#include <functional>

class ElideLabel;
class PathField;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class QVBoxLayout;
class SshConnection;

// One of them: its path, chosen on the server or typed, and what it holds.
class MediaFolderDialog : public QDialog {
    Q_OBJECT
public:
    // others: the list without this one. server: for Choose…; its problem is said there.
    MediaFolderDialog(const core::MediaFolder& start, const QList<core::MediaFolder>& others, std::function<core::SshProfile()> server, QWidget* parent);
    core::MediaFolder folder() const;
    void accept() override;

private:
    void say(const QString& what);
    QList<core::MediaFolder> m_others;
    PathField* m_path;
    QComboBox* m_holds;
    QLabel* m_error;
    bool m_chosen = false;                         // what it holds was chosen: the name isn't asked any more
};

class MediaFoldersBox : public QWidget {
    Q_OBJECT
public:
    explicit MediaFoldersBox(const QList<core::MediaFolder>& folders, QWidget* parent = nullptr);
    ~MediaFoldersBox() override;

    QList<core::MediaFolder> folders() const { return m_folders; }
    void setFolders(const QList<core::MediaFolder>& folders);
    void setLibraries(const QList<core::mediafolders::Library>& libraries) { m_libraries = m_mapped = libraries; }   // as Jellyfin names them
    // The server as the window has it now, and the secret typed there. set: a key was set up on the way.
    std::function<core::SshProfile()> server;
    std::function<QString()> secret;
    std::function<void(const core::SshProfile&)> set;

    QWidget* addButton() const;
    void look(bool ask);                           // ask: with the questions a connection can have; else only if it is known
    void showSeen(const QList<core::mediafolders::Seen>& seen);   // what such a look found
    QString problem() const;                       // why the list can't be kept; empty: it can

signals:
    void changed();

private:
    void add(const core::MediaFolder& f);
    void edit();
    void remove();
    void fill();
    void fillFound();
    void updateButtons();
    void say(const QString& text, const QString& tone = {});
    int chosen() const;

    QList<core::MediaFolder> m_folders;
    QList<core::mediafolders::Library> m_libraries, m_mapped;          // mapped: their folders as the server has them
    QList<core::mediafolders::Seen> m_seen;
    QTableWidget* m_table;
    QPushButton *m_add, *m_edit, *m_remove, *m_look;
    QLabel* m_state;
    QWidget *m_found, *m_area = nullptr;
    QVBoxLayout* m_rows;
    SshConnection* m_conn = nullptr;
    bool m_looked = false, m_looking = false;
    int m_round = 0;
};
