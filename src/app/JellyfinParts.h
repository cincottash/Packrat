// What the cards of the Jellyfin page are made of: a list with a search field, the server's settings as a form with Save
// and Undo, and who is watching what.
#pragma once

#include "JellyfinClient.h"
#include "RowList.h"
#include "Settings.h"

#include <QHash>
#include <QPointer>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QToolButton;
class QVBoxLayout;

namespace vpnparts {
class SwitchLine;
}

namespace jellyparts {

// A list in a card. A row has a menu (its three dots in the last column, or a right-click).
class List : public QWidget {
    Q_OBJECT
public:
    struct Shape {
        QString key;                                              // in the settings: "jellyfin_users"
        QStringList headers;                                      // the first: the name; the last one, for the dots, is ""
        QList<pagetable::RowDelegate::Kind> kinds;
        ListColumns columns;                                      // widths, least, sort; the key and the wide column are set here
        QString search = {};                                      // the search field's hint; empty: there is none
        QList<QPair<QString, QString>> shows = {};                // the Show box, "all" first; empty: there is none
        bool sentence = false;                                    // a name's second line is words (cut at their end), not a path
    };
    List(Settings& s, const Shape& shape, QWidget* parent = nullptr);

    // The rows, the first cell of each with kIdRole, kStateRole and kTextRole (cells below). none: said while there are none.
    void put(const QList<QList<QStandardItem*>>& rows, const QString& none);
    static QList<QStandardItem*> row(const QString& id, const QString& name, const QStringList& chips = {}, const QString& under = {}, const QStringList& states = {}, const QString& found = {});
    static QStandardItem* cell(const QString& text, const QVariant& sort = {}, const QString& more = {});   // more: a second line, or a state's tone
    static QStandardItem* dots();
    ListTable* table() const { return m_table; }
    QString chosen() const;                                       // its id; empty: none, or several
    QStringList all() const { return pagetable::selectedIds(m_table); }
    void choose(const QString& id);                               // and scrolled to
    void chooseFirst();                                           // the first one as they are sorted now
    void focusSearch();
    void searchFor(const QString& text);                          // as if it was typed there
    bool hasSearch() const { return m_search != nullptr; }
    QHBoxLayout* top() const { return m_top; }                    // beside the search field: buttons
    std::function<QMenu*(const QString& id)> menuFor;
    std::function<void(const QString& id)> rename, remove;        // F2 and Delete, where they do something

signals:
    void chosenChanged();
    void opened(const QString& id);                               // double-clicked, or Enter
    void clicked(const QString& id, int column);
    void settingsChanged();

private:
    void popup(int row, const QPoint& at);
    Settings& m_s;
    ListTable* m_table;
    QStandardItemModel* m_model = nullptr;
    pagetable::RowFilter* m_filter;
    pagetable::EmptyText* m_empty;
    QLineEdit* m_search = nullptr;
    QComboBox* m_show = nullptr;
    QHBoxLayout* m_top = nullptr;
    QString m_none, m_last;
    int m_dots = -1;
    bool m_filling = false;
};

// Some values of a JSON object as lines: switches, boxes to type in, drop-downs. What isn't shown stays as it is.
struct Field {
    // Lines: a list, one in each line; Words: a text; Code: one in the log's font.
    enum Type { Switch, Text, Secret, Number, Choice, Lines, Words, Code, Ticks };
    Type type = Text;
    QString key;                                                  // "EnableHttps"; inside another object: "TrickplayOptions.Interval"
    QString title, note = {};
    QList<QPair<QString, QString>> choices = {};                  // Choice, Ticks (a list of the ticked ones): shown, value
    int least = 0, most = 65535;                                  // Number: typed, such as a port
    QString hint = {};                                            // in an empty box
    std::function<QString(double)> say = {};                      // Choice: the values are numbers, and this is how one looks ("3 min")
    QString usual = {};                                           // Choice: what nothing stands for ("auto")
    std::function<QString(const QJsonObject&)> off = {};          // why it can't be changed with these values of the others; empty: it can
};

class Form : public QWidget {
    Q_OBJECT
public:
    explicit Form(const QList<Field>& fields, QWidget* parent = nullptr);
    void setValues(const QJsonObject& now);                       // what was changed here and not saved yet stays
    void setChoices(const QString& key, const QList<QPair<QString, QString>>& choices);
    void put(QJsonObject& into) const;                            // what was changed here
    void change(const QJsonObject& draft);                        // ... and back into the form, as if it was changed again
    bool isChanged() const;
    void undo();
    void saved();                                                 // what is shown is on the server now
    void setBusy(bool on);
    QString problem() const;                                      // what can't be saved like this; empty: all of it can
    QWidget* editor(const QString& key) const { return m_editors.value(key); }
    QPushButton* saveButton() const { return m_save; }
    QPushButton* undoButton() const { return m_undo; }
    // What is wrong with the changed values together: the field and why. Empty: nothing.
    std::function<QPair<QString, QString>(const QJsonObject&)> check;
    // Said when it was saved, of what was changed; empty: "Saved."
    std::function<QString(const QStringList& keys)> good;
    QStringList changedKeys() const;

signals:
    void changed();
    void saveWanted();

private:
    void fill(const Field& f, const QJsonObject& from);
    bool isChanged(const Field& f) const;
    void edited();
    QPair<QString, QString> wrong() const;
    QJsonValue valueOf(const Field& f) const;
    static QList<QCheckBox*> ticksOf(QWidget* w);
    QList<Field> m_fields;
    QHash<QString, QWidget*> m_editors;
    QJsonObject m_now;
    QPushButton *m_save, *m_undo;
    QPointer<QWidget> m_last;                                     // changed last: the keys go back there after Save
    QLabel* m_said;
    bool m_filling = false, m_busy = false, m_known = false;
};
QJsonValue at(const QJsonObject& o, const QString& path);         // "TrickplayOptions.Interval"
void setAt(QJsonObject& o, const QString& path, const QJsonValue& v);

// Who is watching what: its picture, how far it is, whether it plays as it is or is converted and why, and buttons.
class Watching : public QWidget {
    Q_OBJECT
public:
    explicit Watching(JellyfinClient& c, QWidget* parent = nullptr, bool quiet = false);   // quiet: no buttons, and what is converted in a sentence
    void refresh();
    QStringList texts() const;                                    // tests: "The General | sam on Living Room TV | 26:10 of 1:18:00 | Plays directly | ..."
    QToolButton* button(const QString& session, const QString& what) const;   // "pause", "stop", "message"

signals:
    void said(const QString& text, bool problem);
    void opened(const core::jelly::Item& item);

private:
    class Line;
    JellyfinClient& m_c;
    QVBoxLayout* m_v;
    QLabel* m_none;
    QList<Line*> m_lines;
    bool m_quiet;
};

vpnparts::SwitchLine* switchLine(const QString& title, const QString& note = {});   // its switch is in line with the boxes under it
// A button for a card: a name, its look ("", "primary", "record") and what it does.
QPushButton* button(QLayout* into, const QString& text, std::function<void()> run, const char* look = "", const QString& tip = {});
void roomFor(QPushButton* b, const QStringList& texts);          // it stays as wide as the longest of the words it will have
// May it be pressed; else why not, as its tooltip.
void may(QWidget* w, const QString& whyNot, const QString& usual = {});
void tint(QLabel* l, const QString& tone);                        // "": muted; "err", "warn", "ok"
QAction* add(QMenu* m, const QString& text, const QString& whyNot, std::function<void()> run, const QString& tip = {});
QLabel* text(const QString& t, const char* look = "");            // a wrapped line of text

}  // namespace jellyparts
