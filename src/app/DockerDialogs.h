// The Docker page's own windows: a log that goes on, everything about a container, a stack's file with a check before it
// is saved, a new stack, Clean Up with each thing it would remove, and removing a volume.
#pragma once

#include "DockerHost.h"
#include "TailscaleDialogs.h"   // AskDialog
#include "core/ConfigFiles.h"

#include <QTimer>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QTableWidget;

// What a program writes: the last lines, read again every other second while Follow is on.
class DockerLog : public QDialog {
    Q_OBJECT
public:
    using Command = std::function<QString(int lines, bool times)>;
    DockerLog(DockerHost& d, const QString& title, Command command, QWidget* parent);
    QPlainTextEdit* text() const { return m_view; }

private:
    void read();
    void show(const QByteArray& log);
    DockerHost& m_d;
    Command m_command;
    QString m_name, m_all;
    QComboBox* m_lines;
    QCheckBox *m_times, *m_follow;
    QLineEdit* m_only;
    QPlainTextEdit* m_view;
    QLabel* m_note;
    QTimer m_again;
    bool m_reading = false, m_first = true;
};

// A stack's file: Docker checks it before it's saved, and the version before stays beside it (<name>.before-save).
class ComposeEditor : public QDialog {
    Q_OBJECT
public:
    // An existing stack's file.
    ComposeEditor(DockerHost& d, SshConnection* c, const core::docker::Stack& s, QWidget* parent);
    // A new stack: a name, and its file in <home>/docker/<name>.
    ComposeEditor(DockerHost& d, const QString& home, QWidget* parent);
    QPlainTextEdit* editor() const { return m_edit; }
    QLineEdit* nameField() const { return m_name; }
    bool changed() const;
    void reject() override;

public slots:
    void check();
    void save(bool start);

signals:
    void said(const QString& text, bool problem);
    void startWanted(const core::docker::Stack& s);   // saved: the stack should run with it now

private:
    void build(const QString& title);
    void tell(const QString& text, const char* tone);
    void checkThen(std::function<void()> good);
    void write(bool start);
    void setBusy(bool on);
    void showButtons();
    QString folder() const;
    DockerHost& m_d;
    QPointer<SshConnection> m_conn;
    core::docker::Stack m_stack;
    QString m_home;
    core::config::OpenFile m_file;
    bool m_new = false, m_busy = false, m_read = false;
    QString m_badText;                      // the text Docker had something against: Save Anyway takes it
    bool m_force = false;                   // the file was changed by someone else meanwhile, and that was said
    QLineEdit* m_name = nullptr;
    QLabel *m_where, *m_note;
    QPlainTextEdit* m_edit;
    QPushButton *m_check, *m_save, *m_start;
};

// Everything Clean Up could take, with a tick for each; it takes exactly what's ticked. Volumes are never in it.
class CleanDialog : public AskDialog {
    Q_OBJECT
public:
    CleanDialog(DockerHost& d, QWidget* parent);
    DockerHost::Clean chosen() const;
    QTableWidget* list() const { return m_list; }

private:
    void fill();
    void count();
    DockerHost& m_d;
    QTableWidget* m_list;
    QLabel *m_sum, *m_measuring;
    QHash<QString, bool> m_ticks;           // what was ticked or unticked by hand
    bool m_filling = false;
};

namespace dockerdialogs {
QDialog* details(DockerHost& d, const core::docker::Container& c, QWidget* parent);
// Its name has to be typed. work: started when the dialog closes.
AskDialog* removeVolume(const core::docker::Volume& v, std::function<void()> work, QWidget* parent);
}  // namespace dockerdialogs
