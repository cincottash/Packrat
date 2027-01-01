// What the Media Inspection page is made of: the list of one kind of finding with its ticks, the windows that show what will
// change before it does, and the two files of a film beside each other.
#pragma once

#include "ListTable.h"
#include "Settings.h"
#include "TailscaleDialogs.h"
#include "core/LibraryCheck.h"

#include <QAbstractButton>
#include <QAbstractTableModel>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QHash>
#include <QLabel>
#include <QWheelEvent>

class CardTitle;
class Dashboard;
class ElideLabel;
class JellyfinClient;
class QGridLayout;
class QListWidget;
class QMenu;
class QPushButton;
class QToolButton;
namespace pagetable {
class EmptyText;
class RowFilter;
}

namespace librarycheck {

// Which list: one of the kinds, or what is ignored.
constexpr int kIgnored = 100;
QString listTitle(int list);                  // "Left-Over Files", "Ignored"
QString listKey(int list);                    // "leftover", "ignored"
QString things(int list, int n);              // "23 files", "11 episodes"
QString cardAbout(core::check::Kind k);       // what it looks for, in a line or two
core::check::Finding asFinding(const core::check::Ignored& i);
QString keepText(core::check::Keep k);        // "The Better Picture"

class FindingsModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Field { Name, NewName, Match, What, Folder, Changed, Size, Year, Missing, CouldGo, List, Since };
    FindingsModel(int list, QObject* parent);
    const QList<Field>& fields() const { return m_fields; }
    int column(Field f) const { return int(m_fields.indexOf(f)); }
    void setRows(const QList<core::check::Finding>& rows);
    const QList<core::check::Finding>& rows() const { return m_rows; }
    bool canTick(int row) const { return m_rows.at(row).cannot.isEmpty(); }
    bool isTicked(int row) const { return m_ticked.contains(m_rows.at(row).id); }
    void tick(const QList<int>& rows, bool on);
    QList<core::check::Finding> ticked() const;
    void setWhyOff(const QString& why) { m_whyOff = why; }        // nothing can be ticked: a server that is read only

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_fields.size()); }
    QVariant data(const QModelIndex& i, int role) const override;
    bool setData(const QModelIndex& i, const QVariant& value, int role) override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& i) const override;

signals:
    void ticksChanged();

private:
    QString text(const core::check::Finding& f, Field field) const;
    int m_list;
    QList<Field> m_fields;
    QList<core::check::Finding> m_rows;
    QSet<QString> m_ticked, m_known;           // by id; m_known: seen before, so its tick is the user's
    QString m_whyOff;
};

// The two lines of a card: names with "and 6 more" behind them, each shortened to the width there is; or a sentence.
class CardText : public QLabel {
    Q_OBJECT
public:
    CardText();
    struct Row {
        QString text, end;                    // "the_general_1926_final.mkv", " and 6 more": the end is never cut off
        bool operator==(const Row&) const = default;
    };
    void setRows(const QList<Row>& rows);
    // In a card made higher there is room for more: the names one below the other instead of the rows, or under them.
    // "all" is how many there are, "names" may be only the first ones.
    void setNames(const QStringList& names, qsizetype all, bool underRows);
    // Instead of rows: shown only in a card that has the room for all of it.
    void setNote(const QString& text);
    void setSentence(const QString& text);
    QSize sizeHint() const override { return {QLabel::sizeHint().width(), minimumSizeHint().height()}; }
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void fit();
    QList<Row> m_rows;
    QStringList m_names;
    qsizetype m_all = 0;
    bool m_under = false;
    QString m_note;
};

// What is known about the last check, in one line: as many of the parts as there is room for; the tip has all of them.
class PartsLine : public QLabel {
    Q_OBJECT
public:
    PartsLine();
    void setParts(const QStringList& parts, const QStringList& more);

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void fit();
    QStringList m_parts;
};

// A drop-down of ticks: looks like the other ones, and its menu stays open while they are set.
class TicksCombo : public QComboBox {
public:
    explicit TicksCombo(QMenu* menu);
    void setShown(const QString& text);
    QMenu* menu() const { return m_menu; }
    void showPopup() override;
    void hidePopup() override {}

protected:
    void wheelEvent(QWheelEvent* e) override { e->ignore(); }

private:
    QMenu* m_menu;
    QElapsedTimer m_closed;                   // the click that closes the menu doesn't open it again
};

// The box in the list's heading: all of the rows shown, some, or none.
class AllBox : public QCheckBox {
public:
    using QCheckBox::QCheckBox;

protected:
    void nextCheckState() override { setCheckState(checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked); }
};

class FindingsList : public QWidget {
    Q_OBJECT
public:
    FindingsList(int list, Settings& s, QWidget* parent = nullptr);
    int list() const { return m_list; }
    void setRows(const QList<core::check::Finding>& rows, const QString& whyEmpty);
    FindingsModel* model() const { return m_model; }
    ListTable* table() const { return m_table; }
    QLineEdit* search() const { return m_search; }
    QComboBox* show() const { return m_show; }
    AllBox* allBox() const { return m_all; }
    QList<core::check::Finding> ticked() const;                    // as they are sorted
    QList<core::check::Finding> selected() const;                  // the rows that are marked
    void selectAll();
    void keepState();

signals:
    void ticksChanged();
    void settingsChanged();
    void menuWanted(const QPoint& at);
    void opened(const core::check::Finding& f);                    // double-click, Enter
    void deleteWanted();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void placeBox();
    void showBox();
    void fillShow();

    int m_list;
    Settings& m_s;
    FindingsModel* m_model;
    pagetable::RowFilter* m_filter;
    ListTable* m_table;
    QComboBox* m_show;
    QLineEdit* m_search;
    AllBox* m_all;
    pagetable::EmptyText* m_empty;
    QString m_whyEmpty;
};

// A window with a list of what will change, or of what didn't work.
struct Line {
    QString now, under;                       // "bonanza 1x03.mkv", "TV/Bonanza"
    QString after, afterUnder;                // the new name and its folder; or the kind; or why
    QString size;
    QString tip;
};
class ListDialog : public AskDialog {
    Q_OBJECT
public:
    enum Look { Renames, Trash, Matches, Stayed };
    ListDialog(Look look, const QString& title, const QString& okText, const QString& about, const QList<Line>& lines, const QString& sum, Settings& s, QWidget* parent);
    QCheckBox* addBox(const QString& text, bool on, const QString& tip);
    ListTable* table() const { return m_table; }
    QString sum() const;

private:
    ListTable* m_table;
    QLabel* m_sum;
};

// One of the two files: a large radio button that says what becomes of it.
class VersionPanel : public QAbstractButton {
    Q_OBJECT
public:
    explicit VersionPanel(QWidget* parent = nullptr);
    void setVersion(const QString& name, const QString& size, bool locked);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    int headHeight() const;                   // of its name and what becomes of it; the facts lie below
    QString fate() const { return isChecked() ? QStringLiteral("Stays where it is") : m_locked ? QStringLiteral("Stays where it is, too") : QStringLiteral("Goes to the Trash"); }

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QFont large() const;
    QString m_name, m_size;
    bool m_locked = false;
};

// Same Film Twice > Compare: the films at the left, the chosen one's files beside each other.
class CompareView : public QWidget {
    Q_OBJECT
public:
    CompareView(Settings& s, QWidget* parent = nullptr);
    Dashboard* board() const { return m_board; }
    void setJellyfin(JellyfinClient* c);
    void setFilms(const QList<core::check::Finding>& l);
    void setLocked(const QString& why);
    void refresh() { show(); }                                     // another theme, other units
    void choose(const QString& id);
    void next();
    const core::check::Finding* film() const { return m_at >= 0 && m_at < m_films.size() ? &m_films.at(m_at) : nullptr; }
    int at() const { return m_at; }
    int keep() const { return m_keep; }                            // which of its files stays
    void setKeep(int i);
    QList<VersionPanel*> panels() const { return m_panels; }

signals:
    void changed();                                                // another film, another file to keep
    void settingsChanged();
    void playWanted(const core::check::Finding& film, int version);

private:
    void show();
    void showList();
    core::check::Keep rule() const;

    Settings& m_s;
    QPointer<JellyfinClient> m_jelly;
    Dashboard* m_board;
    QListWidget* m_list = nullptr;
    QComboBox* m_rule = nullptr;
    QWidget* m_table = nullptr;
    QGridLayout* m_grid = nullptr;
    QLabel* m_place = nullptr;
    QPushButton* m_next = nullptr;
    QWidget* m_foot = nullptr;
    QLayout* m_play = nullptr;
    QList<VersionPanel*> m_panels;
    QList<core::check::Finding> m_films;
    int m_at = -1, m_keep = 0;
    QString m_why;
};

}  // namespace librarycheck
