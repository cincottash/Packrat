// The windows of the Server Config Backup page: Restore…, the passwords a restore needs, the backup password, another time for the
// backups, and the server's files that go in as well. They only ask: what is chosen in them is done by BackupRunner.
#pragma once

#include "BackupRunner.h"
#include "TailscaleDialogs.h"
#include "core/SetupBackup.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

class ListTable;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStandardItemModel;
class SshConnection;
class ToolIcon;
namespace pagetable {
class EmptyText;
}

namespace backupdialogs {

// Everything that would change on the server, each with a tick: nothing is ticked but what was chosen on the page before.
class RestoreDialog : public AskDialog {
    Q_OBJECT
public:
    // whole: files that are known with their passwords, from the locked part of the backup.
    RestoreDialog(std::shared_ptr<BackupRunner::Plan> plan, const QString& server, const QStringList& ticked, const QHash<QString, QByteArray>& whole, Settings& s, QWidget* parent);
    QStringList ticked() const;                                   // paths
    bool startAgain() const;
    // The passwords that have to be typed for what is ticked: path, and places in File::left.
    QList<QPair<core::backup::Row, QList<int>>> toType() const;
    QString sum() const { return m_sum; }

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void refresh();
    void tick(int row, bool on);
    bool isTicked(int row) const;
    int missing(const core::backup::Row& r) const;
    std::shared_ptr<BackupRunner::Plan> m_plan;
    QHash<QString, QByteArray> m_whole;
    ListTable* m_table;
    QStandardItemModel* m_model;
    QCheckBox* m_all;
    QComboBox* m_containers;
    QLabel* m_names;
    QString m_sum;
};

// One field for each password that the backup left out and that the server doesn't have any more.
class PasswordsDialog : public AskDialog {
    Q_OBJECT
public:
    PasswordsDialog(const QList<QPair<core::backup::Row, QList<int>>>& missing, const QString& okText, bool hasLocked, QWidget* parent);
    QHash<QString, QHash<int, QString>> typed() const;
    QPushButton* lockedButton() const { return m_locked; }        // "Use the Backup Password…"

private:
    struct Field {
        core::backup::File file;
        int n = 0;
        QLineEdit* edit = nullptr;
        QLabel* line = nullptr;
    };
    void check();
    QList<Field> m_fields;
    QPushButton* m_locked = nullptr;
};

struct NewPassword {
    QString text;
    bool keep = false;
};
std::optional<NewPassword> newPassword(QWidget* parent, bool another);
// Asks for the backup password and opens a locked part with it, on another thread. then(): what is in it.
void unlock(QWidget* parent, const QByteArray& locked, const QString& about, std::function<void(const QByteArray& contents, const QString& password)> then);
std::optional<core::backup::When> otherTime(QWidget* parent, const core::backup::When& now);

// More Files on the Server: its folders to look into, each file with a tick, and those that were added.
class FilesDialog : public AskDialog {
    Q_OBJECT
public:
    // itself: the files that go in without being added.
    FilesDialog(SshConnection* conn, const QString& start, const QStringList& added, const QStringList& itself, QWidget* parent);
    QStringList added() const { return m_paths; }

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void look(const QString& path);
    void fill();
    void set(const QString& path, bool on);
    SshConnection* m_conn;
    QStringList m_paths;
    QSet<QString> m_itself;
    QList<core::RemoteEntry> m_in;
    QString m_now = QStringLiteral("/");
    bool m_filling = false;
    ToolIcon* m_up;
    QLineEdit* m_path;
    QListWidget *m_list, *m_chosen;
    pagetable::EmptyText *m_empty, *m_none;
    QPushButton* m_remove;
};

}  // namespace backupdialogs
