// How the Files page shows a folder: Details (a list with columns), List, icons and posters in four sizes, Columns (the
// folders above side by side, as Finder's) and Gallery (one item large over a strip of all of them). Ctrl and the mouse
// wheel step through the sizes, as in File Explorer. All of them show the same model with one selection between them,
// so a change of the view keeps what's chosen, and they have the same keys, drags and drops.
#pragma once

#include "ListTable.h"
#include "core/Ssh.h"

#include <QAbstractTableModel>
#include <QHash>
#include <QListView>
#include <QMimeData>
#include <QScrollArea>
#include <QSet>
#include <QSortFilterProxyModel>
#include <functional>

class MediaProbe;
class QHBoxLayout;
class QLabel;
class Thumbs;

enum class FileView { Details, List, Small, Medium, Large, ExtraLarge, Columns, Gallery };

namespace fileviews {
QString key(FileView v);                                  // "details", "large"...: kept in the settings
FileView fromKey(const QString& key, FileView otherwise = FileView::Details);
QString title(FileView v);                                // "List", "Large Icons"...
QList<FileView> all();
bool isIcons(FileView v);                                 // Small to Extra Large
// Ctrl+wheel: up is larger. The list, Small, Medium, Large, Extra Large; Names Only and Columns are beside the list,
// Gallery is the largest.
FileView stepped(FileView from, int steps);
// The colors of a chosen row or tile, and of the one under the pointer.
QColor chosenColor(const QPalette& pal);
QColor hoverColor(const QPalette& pal);
QColor raised(const QColor& c, const QPalette& pal);   // what lies on it: a little nearer to the text
}  // namespace fileviews

class RemoteModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Name, Modified, Kind, Size, Picture, Sound, PlaysOn, ColumnCount };   // from Picture on: what is inside a film (MediaProbe)
    enum Role { SortRole = Qt::UserRole + 1, IsDirRole, IsParentRole, IsHiddenRole, PathRole, ToneRole };   // ToneRole: "ok", "warn", "err"
    using QAbstractTableModel::QAbstractTableModel;
    // parentRow: a ".." row first, the folder above (not in the root folder). kinds: what the Type column says for
    // each entry instead of its kind (the Trash: where it was), empty for none.
    void setEntries(const QList<core::RemoteEntry>& e, bool parentRow = false, const QStringList& kinds = {});
    void setFolder(const QString& path) { m_folder = path; }  // the entries' folder (their pictures go by the full path)
    QString folder() const { return m_folder; }
    bool isParent(int row) const { return m_parentRow && row == 0; }
    int entryIndex(int row) const { return row - (m_parentRow ? 1 : 0); }   // -1 for ".."
    // The entry of a row; nullptr for the ".." row, so it's never renamed, deleted or downloaded.
    const core::RemoteEntry* at(int row) const
    {
        const int i = entryIndex(row);
        return i >= 0 && i < m_entries.size() ? &m_entries.at(i) : nullptr;
    }
    QString pathAt(int row) const;
    const QList<core::RemoteEntry>& entries() const { return m_entries; }
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    void setKindHeader(const QString& h, const QString& time = QStringLiteral("Modified"));   // the Trash: "Was In", "Deleted"
    bool isHidden(int row) const;
    void setCut(const QSet<QString>& paths);                  // cut, not pasted yet: shown faint
    bool isCut(int row) const { return !m_cut.isEmpty() && m_cut.contains(pathAt(row)); }
    void setMarks(const QStringList& patterns) { m_marks = patterns; }   // a search's words, marked in the names it found
    const QStringList& marks() const { return m_marks; }
    void setMedia(MediaProbe* m) { m_media = m; }             // what is known of the films; the model never asks for more
    bool hasMedia() const;                                    // a film or a sound file is among them
    void setName(const QString& path, const QString& name);   // it was given a new one; the list is read again soon
    void mediaChanged();                                      // sorted by it: into the new order

private:
    QVariant media(const core::RemoteEntry& e, const QModelIndex& index, int role) const;
    MediaProbe* m_media = nullptr;
    QList<core::RemoteEntry> m_entries;
    QStringList m_kinds;
    QString m_kindHeader = QStringLiteral("Type"), m_timeHeader = QStringLiteral("Modified");
    QString m_folder;
    QSet<QString> m_cut;
    QStringList m_marks;
    bool m_parentRow = false;
};

class RemoteSort : public QSortFilterProxyModel {   // ".." first, then folders, like File Explorer; the filter box
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void resort();                                            // in order again (the list itself doesn't when rows come and go)
    void setFilterText(const QString& text);
    void setShowHidden(bool on);
    void setParentShown(bool on);                             // ".." (not among the icons)
    const RemoteModel* files() const { return static_cast<const RemoteModel*>(sourceModel()); }

protected:
    bool lessThan(const QModelIndex& a, const QModelIndex& b) const override;
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    void refilter();
    QString m_text;
    QStringList m_patterns;
    bool m_hidden = false;
    bool m_parent = true;
};

// What's dragged out of the list: the app's own list of server paths, and, when Windows asks for files (a drop on
// Explorer or the desktop), the files themselves, downloaded right then into a temporary folder.
class RemoteMime : public QMimeData {
    Q_OBJECT
public:
    static QString internalFormat() { return QStringLiteral("application/x-packrat-remote"); }
    static bool droppable(const QMimeData* d);                // the app's own items, or files of this PC
    static QStringList folders(const QMimeData* d);           // the folders among the app's own items
    // What a drop does: inside the app it moves (Ctrl: copies); from Windows it copies up.
    static Qt::DropAction actionFor(const QMimeData* d, Qt::KeyboardModifiers keys);
    std::function<QStringList()> download;                    // local copies of the items (empty: none)
    QStringList formats() const override;
    bool hasFormat(const QString& mime) const override;

protected:
    QVariant retrieveData(const QString& mime, QMetaType type) const override;

private:
    mutable bool m_fetched = false;
    mutable QList<QUrl> m_urls;
};

// What the page does for every view alike.
struct FileHooks {
    std::function<void()> onOpen, onUp, onRename, onDelete, onDeleteForever, onProperties, onOpenInTab, onEscape;
    std::function<QMimeData*()> makeDrag;                     // the selection as a drag (nullptr: nothing to drag)
    // A drop: folderRow is the source-model row of the folder dropped on (-1: the list itself, the folder shown).
    std::function<void(const QMimeData*, Qt::DropAction, int folderRow)> onDrop;
    std::function<bool()> takesDrops;                         // false: nothing can be dropped here now
    std::function<void()> onNoDrop;                           // files of this PC are held over it all the same
    bool canDrop(const QMimeData* d) const { return onDrop && RemoteMime::droppable(d) && (!takesDrops || takesDrops()); }
    // Windows never hands over what is refused here, so it is said as soon as they come in.
    void refuse(const QMimeData* d) const { if (onNoDrop && RemoteMime::droppable(d) && !d->hasFormat(RemoteMime::internalFormat())) onNoDrop(); }
    std::function<bool(int sourceRow)> isFolderRow;
    // The buttons of the row under the pointer ("download", "rename", "trash"), and a click on one (the row is chosen).
    std::function<QStringList()> rowActions;
    std::function<QString(const QString& action)> rowActionTip;
    std::function<bool(const QString& action)> rowActionOff;  // drawn faint: its tip says why
    std::function<void(const QString& action)> onRowAction;
    // The keys of a file manager: Enter opens, Backspace goes up, F2 renames, Delete to the Trash, Shift+Delete for
    // good, Alt+Enter Properties, Esc chooses nothing. false: not one of them.
    bool key(QKeyEvent* e) const;
};

// Details: rounded rows with a picture or an icon, the columns, and buttons in the row under the pointer. Items are
// dragged by pressing on them (a selection box from the free space); drops of the app's own items or Windows files go
// into the folder row under the pointer or the folder shown.
class RemoteTable : public ListTable, public FileHooks {
    Q_OBJECT
public:
    explicit RemoteTable(QWidget* parent = nullptr);
    void setThumbs(Thumbs* t) { m_thumbs = t; }
    Thumbs* thumbs() const { return m_thumbs; }
    int dropRow() const { return m_dropRow; }                 // tests: the row highlighted under a drag
    void setBottomRoom(int px);                               // the last rows can be scrolled out from under a bar over the list
    QRect actionRect(int row, int i) const;                   // the i-th button of a row, in the viewport
    // The picture and the name: pulling them drags the item, pulling the rest of the row draws a selection box.
    QRect handleRect(int row) const;
    QRect nameRect(int row) const;                            // where the name is written, in the viewport

protected:
    bool viewportEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void updateGeometries() override;

private:
    int m_room = 0;
    int folderRowAt(const QPoint& viewportPos) const;         // source row of a folder under the point, else -1
    int actionAt(const QPoint& viewportPos) const;            // the button of the hovered row under the point, else -1
    Thumbs* m_thumbs = nullptr;
    bool m_armed = false;                                     // pressed on an item: moving starts a drag
    QString m_action;                                         // the button of the row that's pressed
    QPoint m_pressPos;
    int m_dropRow = -1;                                       // proxy row highlighted under a drag
};

// Every other view of the folder: List, the icon sizes, the active column of Columns, the strip of Gallery.
class RemoteGrid : public QListView {
    Q_OBJECT
public:
    enum class Shape { List, Icons, Column, Strip };
    // hooks: the table's (its keys, drags and drops are these views' too). column: a list of its own model instead.
    RemoteGrid(const FileHooks* hooks, Thumbs* thumbs, QWidget* parent = nullptr);
    void setLevel(FileView v);                                // List, Small, Medium, Large, Extra Large
    void setShape(Shape s);
    Shape shape() const { return m_shape; }
    void setTall(bool on);                                    // tiles for posters (else for pictures and folders)
    bool tall() const { return m_tall; }
    void setChosenPath(const QString& path) { m_chosen = path; viewport()->update(); }   // Columns: the folder that is open beside it
    QSize pictureBox() const;                                 // a tile's picture
    QSize tile() const;
    QRect pictureRect(const QRect& tile) const;
    QRect tickRect(const QModelIndex& i) const;               // the round tick of a tile, in the viewport
    int columns() const;                                      // tiles side by side
    QRect nameRect(const QModelIndex& i) const;               // where the name is written, in the viewport
    int dropRow() const { return m_dropRow; }
    void setBottomRoom(int px);
    QModelIndex hovered() const { return m_hover; }
    void setTyped(const QModelIndex& i)                       // its new name is being typed there: the old one isn't painted under it
    {
        if (m_typed == i) return;
        m_typed = i;
        viewport()->update();
    }

    // For the delegate
    void paintItem(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const;

signals:
    void stepped(bool right);                                 // Columns: the keys Right and Left

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void updateGeometries() override;
    void reset() override;                                    // another folder's names: List's columns get their width
    void rowsInserted(const QModelIndex& parent, int start, int end) override;
    QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index, const QEvent* event) const override;

private:
    int m_room = 0;
    void fitGrid();
    void setHover(const QModelIndex& i);
    int folderRowAt(const QPoint& pos) const;
    void paintRow(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const core::RemoteEntry* e, const QString& path) const;
    void paintTile(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const core::RemoteEntry* e, const QString& path) const;
    const FileHooks* m_hooks;
    Thumbs* m_thumbs;
    Shape m_shape = Shape::Icons;
    FileView m_level = FileView::Large;
    bool m_tall = true;
    bool m_armed = false;
    QPoint m_pressPos;
    QPersistentModelIndex m_hover;
    QPersistentModelIndex m_typed;
    QTimer m_fit;                                             // List: fits its columns, once for many rows
    int m_dropRow = -1;
    QString m_chosen;
};

// The folders above side by side, the folder shown, and what's inside the folder chosen in it.
class ColumnsView : public QScrollArea {
    Q_OBJECT
public:
    ColumnsView(const FileHooks* hooks, Thumbs* thumbs, QWidget* parent = nullptr);
    RemoteGrid* active() const { return m_active; }
    // The folder shown changed: its columns, from the top folder down. Listings not known yet are asked for (wanted).
    void setFolder(const QString& path);
    void setListing(const QString& folder, const QList<core::RemoteEntry>& entries);
    void setPeek(const QString& folder);                      // the folder chosen: its contents at the right; "": none
    void setShowHidden(bool on);
    void forget();                                            // disconnected
    bool shows(const QString& folder) { return side(folder) != nullptr; }
    QStringList shown() const;                                // tests: the folders whose columns are there, left to right

signals:
    void wanted(const QString& folder);                       // list it, then setListing()
    void picked(const QString& folder, const QString& name);  // a click in another column: open that folder with it chosen
    void opened(const QString& path);                         // a double click on a folder in another column

private:
    struct Side {
        QString folder;
        RemoteGrid* list = nullptr;
        RemoteModel* model = nullptr;
        RemoteSort* sort = nullptr;
    };
    Side* side(const QString& folder);
    Side make(const QString& folder);
    void place();
    void step(bool right);                                    // the keys Right and Left: into the chosen folder, back out of it
    const FileHooks* m_hooks;
    Thumbs* m_thumbs;
    QWidget* m_row;
    QHBoxLayout* m_lay;
    RemoteGrid* m_active;
    QList<Side> m_sides;                                      // the folders above, from the top
    Side m_peek;
    QString m_folder;
    QHash<QString, QString> m_last;                           // what was chosen in a folder one went back out of
    bool m_hidden = false;
};

// One item large, its name and what it is, over a strip with all of them.
class GalleryView : public QWidget {
    Q_OBJECT
public:
    GalleryView(const FileHooks* hooks, Thumbs* thumbs, QWidget* parent = nullptr);
    RemoteGrid* strip() const { return m_strip; }
    void showItem(const QString& path, const core::RemoteEntry* e);   // nullptr: nothing chosen
    QString shownPath() const { return m_path; }              // tests

signals:
    void opened();                                            // a double click on the picture

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;

private:
    QRect stage() const;
    Thumbs* m_thumbs;
    RemoteGrid* m_strip;
    QString m_path;
    core::RemoteEntry m_entry;
    bool m_have = false;
};
