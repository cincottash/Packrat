// Properties of files and folders on the server (right-click > Properties, Alt+Enter), as File Explorer's and
// Dolphin's: size (a folder's whole contents, worked out on the server), how many files and folders it holds, size on
// disk, dates, where it is, the drive's free space; and a Permissions tab (owner, group, read / write / run) that can
// change them. It opens at once and fills in when the server has answered.
// Several items that differ in a right show a dash there, and only the rights that were changed are sent: a text file
// never gets a folder's "Open" as its "Run". What goes wrong is said in the window, which stays open.
#pragma once

#include "core/RemoteOps.h"
#include "core/Ssh.h"

#include <QDialog>
#include <QHash>

#include <functional>

class QCheckBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;

class RemoteProperties : public QDialog {
    Q_OBJECT
public:
    RemoteProperties(const QList<core::RemoteEntry>& items, const QString& folder, QWidget* parent = nullptr);
    void setProps(const QList<core::remote::Props>& props);
    void setFailed(const QString& why);
    void setReadOnly(const QString& why);   // the rights and the owner are only shown, with the reason below them
    // OK with something changed calls this instead of closing: then saved() closes, notSaved() says why it didn't work.
    void onSave(std::function<void()> f) { m_save = std::move(f); }
    void saved();
    void notSaved(const QString& why);

    // What to change (nothing when the Permissions tab wasn't touched).
    core::remote::Rights rights() const;
    bool ownerChanged() const;
    QString owner() const;
    QString group() const;
    bool recursive() const;                    // also to everything inside the folders
    QString shownValue(const QString& field) const;   // tests: the General tab's value of "Size", "Contains", ...
    QCheckBox* bit(int who, int what) const { return m_bits[who * 3 + what]; }   // tests: 0-2 owner, group, others; read, write, run

private:
    void setRow(const QString& field, const QString& value);
    void updateModeText();
    void ok();
    QList<core::RemoteEntry> m_items;
    QString m_folder;
    QTabWidget* m_tabs;
    QFormLayout* m_form;
    QHash<QString, QLabel*> m_values;
    QCheckBox* m_bits[9] = {};
    QLabel* m_modeText = nullptr;
    QLabel* m_problem = nullptr;
    QLabel* m_locked = nullptr;
    QLineEdit* m_owner = nullptr;
    QLineEdit* m_group = nullptr;
    QCheckBox* m_recursive = nullptr;
    QPushButton* m_ok = nullptr;
    int m_all = 0, m_none = 0;                 // rights that every item has, and that none has, at the start
    QString m_startOwner, m_startGroup;
    bool m_loaded = false;
    std::function<void()> m_save;
};
