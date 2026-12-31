// The windows of the saved commands: a command's name and line; its values in braces, asked for before it runs; its schedule
// on a server; and what its runs there have said. The exact line that runs is always shown.
#pragma once

#include "CommandHost.h"
#include "TailscaleDialogs.h"
#include "core/Commands.h"

#include <QHash>
#include <QMap>
#include <QWidget>
#include <QTimer>

#include <functional>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
struct Settings;

// One value in braces: a drop-down where the server knows them, with Other… for any one; a field where it doesn't.
class ValueField : public QWidget {
    Q_OBJECT
public:
    ValueField(const QString& name, const QString& start, QWidget* parent = nullptr);
    QString name() const { return m_name; }
    QString value() const;
    void setKnown(const CommandHost::Known& k);
    QComboBox* box() const { return m_box; }
    QLineEdit* field() const { return m_field; }
    std::function<QString()> askOther;                         // tests

signals:
    void changed();

private:
    void add(const QString& value, const QString& text);
    void choose(const QString& value);
    void other();
    QString m_name, m_start;
    core::commands::Kind m_kind;
    QComboBox* m_box = nullptr;
    QLineEdit* m_field = nullptr;
    int m_was = -1;
};

// The values of a command, and the line they make: for the window before it runs, and for its schedule.
class ValueFields : public QObject {
    Q_OBJECT
public:
    ValueFields(const QString& line, const QMap<QString, QString>& start, QFormLayout* form, QObject* parent);
    QList<ValueField*> all;
    QMap<QString, QString> values() const;
    core::commands::Filled filled() const;                    // problem: also what is missing
    void setKnown(const CommandHost::Known& k);
signals:
    void changed();
private:
    QString m_line;
};

// "Show a Container's Log": its values, the line that runs, and Run or Only Type It.
class FillDialog : public AskDialog {
    Q_OBJECT
public:
    FillDialog(const core::commands::Command& c, const QString& server, CommandHost& host, QWidget* parent);
    QPushButton* typeButton() const { return m_type; }
    QCheckBox* ask() const { return m_ask; }
    ValueFields* fields() const { return m_values; }
    QString line() const;

signals:
    void ready(const QString& line, bool run);

private:
    void refresh();
    void take(bool run);
    core::commands::Command m_c;
    QString m_server;
    ValueFields* m_values;
    QLabel* m_line;
    QCheckBox* m_ask;
    QPushButton* m_type;
    bool m_touched = false;
};

// "Free Up Space, on a Schedule"
class PlanDialog : public AskDialog {
    Q_OBJECT
public:
    // server: the one it is offered for first, for a command that isn't on a schedule yet.
    PlanDialog(Settings& s, CommandHost& host, const QString& id, const QString& server, QWidget* parent);
    QComboBox *when, *at, *server, *tell;
    QPushButton *output, *off;
    QTableWidget* results;
    QLabel *nextRun, *note;
    ValueFields* values() const { return m_values; }
    QString fields() const;                                   // the five of the cron line
    // The question with the exact lines; tests give their own answer.
    std::function<void(const QString& title, const QString& text, const QByteArray& lines, const QString& more, const QString& ok, std::function<void(bool)>)> confirm;

signals:
    void saved();                                             // the settings have another plan
    void outputWanted(const QString& id);

private:
    void fillAt();
    void refresh();
    void showState();
    void look(bool ask);
    void checkSoon();
    void turnOff();
    void save(std::function<void(bool, const QString&)> done);
    core::commands::Command* command() const;
    QString lineNow(QString* problem = nullptr) const;
    core::cron::Choice choice() const;

    Settings& m_s;
    CommandHost& m_host;
    QString m_id, m_other, m_checked, m_checkedFor;
    int m_lastAt[2] = {-1, -1};
    QString m_lastWhen;
    ValueFields* m_values = nullptr;
    QLabel* m_code = nullptr;
    core::cron::Check m_check;
    QTimer m_checkTimer;
    bool m_checking = false;
};

// What the last runs have said.
class OutputDialog : public QDialog {
    Q_OBJECT
public:
    OutputDialog(const QString& name, const QString& server, const QList<core::cron::Run>& runs, const QTimeZone& zone, QWidget* parent);
    QComboBox* which;
    QPlainTextEdit* text;
};

namespace commanddialogs {

// A new command, or one that is changed. done: when it is kept.
AskDialog* edit(QWidget* parent, const core::commands::Command& c, bool isNew, const QStringList& folders, std::function<void(const core::commands::Command&)> done);
// Another time than the drop-downs have: a cron line, said in words while it is typed.
void askWhen(QWidget* parent, const QString& fields, std::function<void(const QString& fields)> done);
// The lines as they will stand in the server's table, before anything is written.
void askLines(QWidget* parent, const QString& title, const QString& text, const QByteArray& lines, const QString& more, const QString& ok, std::function<void(bool)> done);
// A line in the letters of a console, in a box.
QFrame* codeBox(QLabel** text);

}  // namespace commanddialogs
