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

#include <utility>

class CardTitle;
class Dashboard;
class ElideLabel;
class JellyfinClient;
class QGridLayout;
class QListWidget;
class QMenu;
class QPushButton;
class QStandardItemModel;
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
QString withYear(const core::check::Finding& f);   // "Metropolis (1927)"
QString cardAbout(core::check::Kind k);       // what it looks for, in a line or two
core::check::Finding asFinding(const core::check::Ignored& i);
QString keepText(core::check::Keep k);        // "The Better Picture"

class FindingsModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Field { Name, NewName, Match, What, Folder, Changed, Size, Year, Missing, List, Since, Only, Added };
    FindingsModel(int list, QObject* parent);
    const QList<Field>& fields() const { return m_fields; }
    int column(Field f) const { return int(m_fields.indexOf(f)); }
    void setRows(const QList<core::check::Finding>& rows);        // (Duplicates: the titles; each copy gets a row of its own)
    const QList<core::check::Finding>& rows() const { return m_rows; }
    bool canTick(int row) const { return m_rows.at(row).cannot.isEmpty() && (isTicked(row) || !isLast(row)); }
    bool isLast(int row) const;                                   // Duplicates: all other copies of its title are ticked
    int mostTicks(const QList<int>& rows) const;                  // how many of these can be ticked at the same time
    bool isCopies() const { return m_list == int(core::check::Kind::Twice); }
    int titleOf(int row) const { return m_titleOf.value(row, -1); }
    const QList<core::check::Finding>& titles() const { return m_titles; }
    void setKeep(core::check::Keep k) { m_keep = k; }             // which copy stays when all of them are to be ticked
    // The copies these rows stand for: for each title the ones that would go.
    QList<std::pair<core::check::Finding, QSet<int>>> copiesOf(const QList<core::check::Finding>& rows) const;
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
    QList<core::check::Finding> m_titles;      // Duplicates: what was found, and for each row which one and which copy of it
    QList<int> m_titleOf, m_copyOf;
    core::check::Keep m_keep = core::check::Keep::Better;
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
QString textsText(int episodes);              // what somebody should know before the only subtitles go

class ListDialog : public AskDialog {
    Q_OBJECT
public:
    enum Look { Renames, Trash, Matches, Stayed };
    ListDialog(Look look, const QString& title, const QString& okText, const QString& about, const QList<Line>& lines, const QString& sum, Settings& s, QWidget* parent);
    QCheckBox* addBox(const QString& text, bool on, const QString& tip);
    // Another list, after a tick in the window. why: it can't be confirmed like this.
    void setLines(const QList<Line>& lines, const QString& title, const QString& okText, const QString& sum, const QString& why);
    ListTable* table() const { return m_table; }
    QString sum() const;

private:
    void fillLines(const QList<Line>& lines);
    Look m_look;
    QStandardItemModel* m_lines = nullptr;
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
    void setFate(const QString& going, const QString& tip);        // of a show: what of it goes, when it isn't the one that is kept
    QString fate() const { return isChecked() ? QStringLiteral("Stays where it is") : m_locked ? QStringLiteral("Stays where it is, too") : m_going.isEmpty() ? QStringLiteral("Goes to the Trash") : m_going; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QFont large() const;
    QString m_name, m_size, m_going;
    bool m_locked = false;
};

// The seasons of a copy, a field for each: also in another copy, only in this one, or not in it.
class SeasonFields : public QWidget {
    Q_OBJECT
public:
    enum State { None, Both, Some, Only };     // Some: a part of its episodes is in another one too
    struct Season {
        int number = 0;
        State state = None;
    };
    explicit SeasonFields(const QList<Season>& l, QWidget* parent = nullptr);
    const QList<Season>& seasons() const { return m_all; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override { return {200, heightForWidth(200)}; }
    QSize minimumSizeHint() const override { return {120, 26}; }
    QRect fieldAt(int i, int width) const;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QList<Season> m_all;
};

// Duplicates > Compare: the titles at the left, the chosen one's copies beside each other.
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
    QList<SeasonFields*> seasonFields() const;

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
