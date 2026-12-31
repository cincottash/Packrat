// The Docker page's own windows: a log that goes on, everything about a container, a stack's file with a check before it
// is saved, a new stack, a name for something, Clean Up with each thing it would remove, and removing a volume.
#pragma once

#include "DockerHost.h"
#include "TailscaleDialogs.h"   // AskDialog
#include "core/ConfigFiles.h"

#include <QTimer>

class CodeEdit;
class LogColors;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QTableWidget;

// What a program writes: the last lines, read again every other second while Follow is on. Lines with an error are red,
// warnings yellow.
class DockerLog : public QDialog {
    Q_OBJECT
public:
    using Command = std::function<QString(int lines, bool times)>;
    DockerLog(DockerHost& d, const QString& title, Command command, QWidget* parent, bool times = true);     // times: it can say when each line came
    QPlainTextEdit* text() const { return m_view; }

protected:
    void changeEvent(QEvent* e) override;

private:
    void read();
    void show(const QByteArray& log);
    void showNote();                            // how many lines there are, or what went wrong
    void sayFor(const QString& text, const char* tone);   // for a moment: "Copied."
    DockerHost& m_d;
    Command m_command;
    QString m_name, m_all, m_count;
    QComboBox* m_lines;
    QCheckBox *m_times, *m_follow;
    QLineEdit* m_only;
    QPlainTextEdit* m_view;
    LogColors* m_colors;
    QLabel* m_note;
    QTimer m_again, m_said;
    bool m_reading = false, m_first = true, m_bad = false, m_withTimes = false;
};

// A stack's file: Docker checks it before it's saved, and the version before stays beside it (<name>.before-save).
// Save and Start leaves it open until the stack runs: what is wrong is said where it can be put right.
class ComposeEditor : public QDialog {
    Q_OBJECT
public:
    // An existing stack's file.
    ComposeEditor(DockerHost& d, SshConnection* c, const core::docker::Stack& s, QWidget* parent);
    // A new stack: a name, and its file in <home>/docker/<name>.
    ComposeEditor(DockerHost& d, SshConnection* c, const QString& home, QWidget* parent);
    QPlainTextEdit* editor() const;
    QLineEdit* nameField() const { return m_name; }
    bool changed() const;
    void reject() override;

    using Ended = std::function<bool(bool ok, const QString& text)>;   // true: the failure is shown here

public slots:
    void check();
    void save(bool start);

signals:
    void said(const QString& text, bool problem);
    void made(const QString& name);                    // a new stack's file is there
    void startWanted(const core::docker::Stack& s, const ComposeEditor::Ended& ended);   // saved: the stack should run with it now

private:
    void build(const QString& title);
    void openFile();
    void tell(const QString& text, const char* tone);
    void mistake(const QString& text, const QString& why);   // why; its line is marked
    void checkThen(std::function<void()> good);
    void write(bool start, bool force = false);
    void start();
    void setBusy(const QString& why);                  // empty: not any more
    void showButtons();
    void fitText();                                    // a new stack's text, as long as nothing was changed in it: with its name
    bool knownBad() const;
    QString folder() const;
    QString key() const { return QStringLiteral("stack:") + m_stack.name; }
    DockerHost& m_d;
    QPointer<SshConnection> m_conn;
    core::docker::Stack m_stack;
    QString m_home, m_busy;
    core::config::OpenFile m_file;
    bool m_new = false, m_read = false, m_starting = false, m_thenClose = false;
    QString m_badText, m_badWhy;                       // the text Docker had something against, and what
    QLineEdit* m_name = nullptr;
    QLabel *m_where, *m_note;
    CodeEdit* m_edit;
    QPushButton *m_check, *m_save, *m_start;
};

// Everything Clean Up could take, with a tick for each; it takes exactly what's ticked. Volumes are never in it. What can't
// be had again says so in yellow, and Tick All leaves it alone.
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
    QLabel *m_sum, *m_empty;
    QPushButton *m_all, *m_none;
    QHash<QString, bool> m_ticks;           // what was ticked or unticked by hand
    bool m_filling = false;
    int m_pressed = -1;                     // how the pressed row's box was: a click beside the box changes it, too
};

namespace dockerdialogs {
// bad: the first sentence ("web wasn't started."), then the reason; Docker's own words begin a new line.
QString notDone(const QString& bad, const QString& reason);

// One name to type: the field has the focus (and its old name marked), what's wrong with it stands under it, and while
// Docker is asked the window stays as it is. It closes once that worked.
struct NameAsk {
    QString title, label, start, example, okText, about;
    std::function<QString(const QString&)> problem;
    std::function<void(const QString&, DockerHost::Done)> work;
};
AskDialog* name(const NameAsk& n, QWidget* parent);
QDialog* details(DockerHost& d, const core::docker::Container& c, QWidget* parent);
// Its name has to be typed. work: started when the dialog closes.
AskDialog* removeVolume(const core::docker::Volume& v, std::function<void()> work, QWidget* parent);
}  // namespace dockerdialogs
