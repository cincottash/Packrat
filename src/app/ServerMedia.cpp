// The Files page: what is inside its films and sound files (the columns Picture, Sound and Plays On, the details pane, Media
// Info…), and the new name typed right in the list (F2).
#include "ServerPage.h"

#include "Asks.h"
#include "FileJobs.h"
#include "FileViews.h"
#include "FilesChrome.h"
#include "MediaInfoDialog.h"
#include "MediaProbe.h"
#include "ReadOnly.h"
#include "RemotePreview.h"
#include "RenameInList.h"
#include "SshConnection.h"
#include "Thumbs.h"
#include "core/FileKinds.h"
#include "core/Format.h"
#include "core/MediaInfo.h"

#include <QAction>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>

#include <memory>
#include <utility>

using core::RemoteEntry;
namespace media = core::media;
namespace files = core::files;

namespace {

QString baseName(const QString& path) { return path.section(QLatin1Char('/'), -1); }

bool isPlayed(const RemoteEntry& e)
{
    const files::Kind k = e.isDir || e.broken ? files::Kind::Folder : files::kindOf(e);
    return k == files::Kind::Video || k == files::Kind::Music;
}

struct Named {
    int column;
    const char* key;                                          // in the settings
    const char* title;
};
const Named kColumns[] = {{RemoteModel::Size, "size", "Size"},          {RemoteModel::Modified, "modified", "Modified"}, {RemoteModel::Kind, "type", "Type"},
                          {RemoteModel::Picture, "picture", "Picture"}, {RemoteModel::Sound, "sound", "Sound"},          {RemoteModel::PlaysOn, "plays", "Plays On"}};

}  // namespace

// What the keys do while a name is typed in the list: at the right of the bar below, and in the quiet look, which has none,
// where the commands for what is chosen stand.
class RenameKeys : public QWidget {
public:
    explicit RenameKeys(QWidget* over) : QWidget(over), m_over(over)
    {
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(over ? 20 : 0, over ? 11 : 0, over ? 20 : 6, over ? 11 : 0);
        h->setSpacing(8);
        const struct { const char* key; const char* what; } keys[] = {{"Enter", "Save"}, {"Tab", "Save, then the next name"}, {"Esc", "Leave as it was"}};
        for (const auto& k : keys) {
            if (h->count() > 0) h->addSpacing(10);
            auto* key = new QLabel(QString::fromLatin1(k.key));
            key->setObjectName(QStringLiteral("keyHint"));
            auto* what = new QLabel(QString::fromLatin1(k.what));
            what->setObjectName(QStringLiteral("muted"));
            h->addWidget(key);
            h->addWidget(what);
        }
        if (over) over->installEventFilter(this);
        hide();
    }
    void place(int lift)
    {
        if (!m_over) return;
        m_lift = lift;
        const QSize s = sizeHint();
        setGeometry(qMax(4, (m_over->width() - s.width()) / 2), m_over->height() - s.height() - 16 - lift, qMin(s.width(), m_over->width() - 8), s.height());
        raise();
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (o == m_over && e->type() == QEvent::Resize && isVisibleTo(m_over)) place(m_lift);
        return QWidget::eventFilter(o, e);
    }
    void paintEvent(QPaintEvent*) override
    {
        if (!m_over) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette pal = window()->palette();
        p.setPen(QPen(pal.color(QPalette::Mid), 1));
        p.setBrush(fileviews::raised(pal.color(QPalette::Button), pal));
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    }

private:
    QWidget* m_over;
    int m_lift = 0;
};

// ---------------------------------------------------------------------------------------------------------------
// What is inside

void ServerPage::buildMedia()
{
    m_lookTimer.setSingleShot(true);
    m_lookTimer.setInterval(120);
    connect(&m_lookTimer, &QTimer::timeout, this, &ServerPage::lookAtMedia);
    const auto soon = [this] { m_lookTimer.start(); };
    connect(m_table->verticalScrollBar(), &QScrollBar::valueChanged, this, soon);
    connect(m_table->verticalScrollBar(), &QScrollBar::rangeChanged, this, soon);
    connect(m_table->horizontalHeader(), &QHeaderView::sectionResized, this, soon);
    connect(m_sort, &QAbstractItemModel::layoutChanged, this, soon);
    connect(m_sort, &QAbstractItemModel::rowsInserted, this, soon);
    connect(m_sort, &QAbstractItemModel::rowsRemoved, this, soon);
    connect(m_model, &QAbstractItemModel::modelReset, this, [this] {
        m_hasMedia = m_view != View::Trash && m_model->hasMedia();
        fitMediaColumns();
        m_lookTimer.start();
    });
    m_table->onHeaderMenu = [this](QMenu* m) {
        m->addSeparator();
        columnsMenu(m);
    };
    connect(m_media, &MediaProbe::arrived, this, [this](const QString& path) {
        if (path == m_previewPath) showInside();
        // Sorted by what came: into its place, once the pointer is off the list. Else nothing but the row's own words change.
        if (m_table->horizontalHeader()->sortIndicatorSection() >= RemoteModel::Picture) m_model->mediaChanged();
        else m_table->refit();
        m_table->viewport()->update();
    });
    fitMediaColumns();
}

// The columns turned off, and in a folder without films those that would be empty.
void ServerPage::fitMediaColumns()
{
    QSet<int> absent;
    for (const Named& n : kColumns)
        if (m_s.filesColumnsOff.contains(QLatin1String(n.key)) || (n.column >= RemoteModel::Picture && !m_hasMedia)) absent << n.column;
    // Where Picture says what kind of film it is, Type ("Video") is the first that a long name doesn't need beside it.
    m_table->setAbsent(absent, m_hasMedia ? QHash<int, int>{{RemoteModel::Kind, 340}, {RemoteModel::Modified, 260}} : QHash<int, int>());
}

void ServerPage::columnsMenu(QMenu* m)
{
    for (const Named& n : kColumns) {
        QAction* a = m->addAction(QString::fromLatin1(n.title));
        a->setObjectName(QStringLiteral("column_") + QLatin1String(n.key));
        a->setCheckable(true);
        a->setChecked(!m_s.filesColumnsOff.contains(QLatin1String(n.key)));
        if (n.column >= RemoteModel::Picture) a->setToolTip(QStringLiteral("In folders with films or music."));
        connect(a, &QAction::triggered, this, [this, key = QString::fromLatin1(n.key)](bool on) {
            m_s.filesColumnsOff.removeAll(key);
            if (!on) m_s.filesColumnsOff << key;
            fitMediaColumns();
            m_lookTimer.start();
            saveSettingsSoon();
        });
        // (The same columns are in the headings' menu, and Reset View Options brings them all back.)
        connect(m, &QMenu::aboutToShow, a, [this, a, key = QString::fromLatin1(n.key)] { a->setChecked(!m_s.filesColumnsOff.contains(key)); });
    }
}

MediaProbe::File ServerPage::mediaFile(const RemoteEntry& e) const { return {pathOf(e), e.size, e.modified.toSecsSinceEpoch()}; }

// The films in view are asked about, from the top one down; what isn't in view any more isn't.
void ServerPage::lookAtMedia()
{
    QList<MediaProbe::File> l;
    bool shown = false;
    for (int c = RemoteModel::Picture; c <= RemoteModel::PlaysOn; ++c) shown = shown || !m_table->horizontalHeader()->isSectionHidden(c);
    if (m_conn->isOpen() && isVisible() && m_fileView == FileView::Details && m_hasMedia && shown && m_view != View::Trash && m_sort->rowCount() > 0) {
        const int first = qMax(0, m_table->rowAt(0));
        int last = m_table->rowAt(m_table->viewport()->height() - 1);
        if (last < 0) last = m_sort->rowCount() - 1;
        for (int r = first; r <= last; ++r) {
            const RemoteEntry* e = m_model->at(m_sort->mapToSource(m_sort->index(r, 0)).row());
            if (e && isPlayed(*e)) l << mediaFile(*e);
        }
    }
    m_media->want(l);
    if (!l.isEmpty()) m_table->viewport()->update();
}

// The details pane: the film chosen, once it is known what is in it.
void ServerPage::showInside()
{
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.size() != 1 || !isPlayed(sel.first()) || pathOf(sel.first()) != m_previewPath) return;
    const RemoteEntry& e = sel.first();
    const MediaProbe::File f = mediaFile(e);
    media::Info i;
    if (const media::Info* known = m_media->known(f)) i = *known;
    else if (m_media->pending(f)) return;
    else i.why = QStringLiteral("The server didn't say what is in it.");
    m_preview->setMedia(i, playedLine(e, i.seconds));
}

// "Film, 56.9 GB, 1:53:07"
QString ServerPage::playedLine(const RemoteEntry& e, double seconds)
{
    QStringList l{media::kindWord(baseName(e.name), files::kindOf(e) == files::Kind::Music), core::fmt::size(e.size)};
    if (seconds > 0) l << core::fmt::length(qMax(1, int(seconds + 0.5)));
    return l.join(QStringLiteral(", "));
}

// The README's pictures: what a film would be, without a server.
void ServerPage::giveSampleMedia()
{
    int n = 0;
    for (const RemoteEntry& e : m_model->entries()) {
        if (!isPlayed(e)) continue;
        const MediaProbe::File f = mediaFile(e);
        media::Info i;
        i.path = f.path;
        i.size = f.size;
        i.container = QStringLiteral("MKV");
        i.seconds = 1874 + 61 * n++;
        i.bitRate = qint64(double(f.size) * 8 / i.seconds);
        media::Track picture, sound, text;
        picture.fps = 24;
        picture.s.type = QStringLiteral("Video");
        picture.s.codec = QStringLiteral("h264");
        picture.s.width = 1920;
        picture.s.height = 1080;
        picture.s.bits = 8;
        picture.s.range = QStringLiteral("SDR");
        sound.kind = media::Track::Sound;
        sound.s.type = QStringLiteral("Audio");
        sound.s.codec = QStringLiteral("aac");
        sound.s.language = QStringLiteral("eng");
        sound.s.channels = 2;
        sound.s.bitRate = 192000;
        sound.s.first = true;
        text.kind = media::Track::Subtitles;
        text.s.type = QStringLiteral("Subtitle");
        text.s.codec = QStringLiteral("subrip");
        text.s.language = QStringLiteral("eng");
        text.s.text = true;
        i.tracks = {picture, sound, text};
        m_media->give(f, i);
    }
}

bool ServerPage::canShowMedia() const
{
    const QList<RemoteEntry> sel = selectedEntries();
    return m_view != View::Trash && sel.size() == 1 && isPlayed(sel.first());
}

void ServerPage::showMediaInfo()
{
    if (!canShowMedia()) {
        tell(QStringLiteral("Choose one film or sound file to see what is in it."), QStringLiteral("warn"));
        return;
    }
    const RemoteEntry e = selectedEntries().first();
    const MediaProbe::File f = mediaFile(e);
    auto* d = new MediaInfoDialog(baseName(e.name), this);
    QPointer<MediaInfoDialog> dlg(d);
    auto look = std::make_shared<std::function<void()>>();
    const std::weak_ptr<std::function<void()>> again = look;
    *look = [this, dlg, f, again] {
        if (!dlg) return;
        const auto anew = [this, dlg, f, again] {
            if (!dlg) return;
            m_media->forget(f);
            dlg->setWaiting();
            m_media->need(f);
            if (const auto run = again.lock(); run && !m_media->pending(f)) (*run)();
        };
        if (const media::Info* i = m_media->known(f)) {
            if (i->ok()) dlg->setInfo(*i);
            else dlg->setProblem(i->why, QStringLiteral("Try Again"), anew);
        } else if (m_conn->isOpen() && !m_media->pending(f)) {
            dlg->setProblem(QStringLiteral("The server didn't say what is in it."), QStringLiteral("Try Again"), anew);
        } else if (!m_conn->isOpen()) {
            dlg->setProblem(QStringLiteral("The server isn't connected any more."));
        }
    };
    connect(m_media, &MediaProbe::arrived, d, [look, f](const QString& path) { if (path == f.path) (*look)(); });
    connect(m_media, &MediaProbe::stopped, d, [this, dlg, look] { if (dlg && dlg->isWaiting()) (*look)(); });
    if (m_media->known(f)) {
        (*look)();
    } else {
        d->setWaiting();
        m_media->need(f);
    }
    if (const core::SshProfile* p = currentProfile(); p && files::kindOf(e) == files::Kind::Video)
        d->setConvert([this, dlg, name = p->name, path = f.path] {
            if (dlg) dlg->close();
            emit convertWanted(name, path);
        }, ReadOnly::why(p->name));
    d->show();
}

// ---------------------------------------------------------------------------------------------------------------
// The new name, typed in the list

void ServerPage::buildRename()
{
    m_rename = new RenameInList(this);
    m_renameKeys = new RenameKeys(nullptr);
    static_cast<QHBoxLayout*>(m_bar->layout())->addWidget(m_renameKeys, 0, Qt::AlignVCenter);
    m_renameKeysOver = new RenameKeys(m_views);

    const auto rowOf = [this](const QString& path) {           // in the list as it is sorted now; invalid: not in it
        if (m_renameRow.isValid() && m_renameRow.data(RemoteModel::PathRole).toString() == path) return QModelIndex(m_renameRow);
        for (int r = 0; r < m_sort->rowCount(); ++r) {
            const QModelIndex i = m_sort->index(r, 0);
            if (i.data(RemoteModel::PathRole).toString() != path || i.data(RemoteModel::IsParentRole).toBool()) continue;
            m_renameRow = i;
            return i;
        }
        return QModelIndex();
    };
    m_rename->placeOf = [this, rowOf](const QString& path) -> RenameInList::Place {
        if (m_view == View::Trash || m_fileView == FileView::Gallery || !(m_conn->isOpen() || m_sample)) return {};
        const QModelIndex i = rowOf(path);
        if (!i.isValid()) return {};
        if (m_fileView == FileView::Details) return {m_table->viewport(), m_table->nameRect(i.row()), false};
        auto* g = static_cast<RemoteGrid*>(currentView());
        if (m_rename->isOpen() && m_rename->path() == path) g->setTyped(i);
        return {g->viewport(), g->nameRect(i), g->shape() == RemoteGrid::Shape::Icons};
    };
    m_rename->problem = [this](const QString& path, const QString& name) { return takenHere(core::parentRemote(path))(name); };
    m_rename->onSave = [this](const QString& path, const QString& name) {
        const QString to = core::joinRemote(core::parentRemote(path), name);
        if (!m_conn->isOpen() || refused()) return;
        const bool started = renameTo({qMakePair(path, to)}, picked(), [this, path, name](bool ok) {
            if (!ok) m_renaming.remove(path);
            else if (auto it = m_renaming.find(path); it != m_renaming.end()) it->from = m_readings + 1;
            if (!ok) m_renameAgain = qMakePair(path, name);    // (what was typed is there again, with the list as it is)
        });
        if (!started) return;
        m_renaming.insert(path, {name, 0});
        // Its new name at once, and what is known of it goes with it; the list is read again when the server has done it.
        for (const RemoteEntry& e : m_model->entries())
            if (pathOf(e) == path) {
                MediaProbe::File f = mediaFile(e);
                if (const media::Info* i = m_media->known(f)) {
                    media::Info moved = *i;
                    moved.path = f.path = to;
                    m_media->give(f, moved);
                }
                break;
            }
        m_model->setName(path, name);
        updateStatusLine();
    };
    m_rename->neighbour = [this, rowOf](const QString& path, bool back) -> QString {
        const QModelIndex i = rowOf(path);
        if (!i.isValid()) return {};
        const QModelIndex next = m_sort->index(i.row() + (back ? -1 : 1), 0);
        return !next.isValid() || next.data(RemoteModel::IsParentRole).toBool() ? QString() : next.data(RemoteModel::PathRole).toString();
    };
    m_rename->onGoOn = [this, rowOf](const QString& path) {
        const QModelIndex i = rowOf(path);
        if (!i.isValid()) return;
        m_table->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        currentView()->scrollTo(i);
        renameInList(path);
    };
    m_rename->onChanged = [this] {
        const bool on = m_rename->isOpen();
        if (!on)
            for (RemoteGrid* g : {m_grid, m_columns->active()}) g->setTyped(QModelIndex());
        m_renameKeys->setVisible(on && m_s.filesCommandRow);
        if (on && m_s.filesCommandRow) m_strip->hide();        // (the keys stand in its place)
        else m_strip->refresh();
        m_renameKeysOver->setVisible(on && !m_s.filesCommandRow);
        m_renameKeysOver->place(0);
        updateButtons();                                       // (the commands for what is chosen make room for the keys)
    };

    // The field stays with its name, whatever moves it.
    m_followTimer.setSingleShot(true);
    m_followTimer.setInterval(0);
    connect(&m_followTimer, &QTimer::timeout, m_rename, &RenameInList::follow);
    const auto follow = [this] { if (m_rename->isOpen()) m_followTimer.start(); };
    for (QAbstractItemView* v : QList<QAbstractItemView*>{m_table, m_grid, m_columns->active()}) {
        connect(v->verticalScrollBar(), &QScrollBar::valueChanged, this, follow);
        connect(v->horizontalScrollBar(), &QScrollBar::valueChanged, this, follow);
        connect(v->verticalScrollBar(), &QScrollBar::rangeChanged, this, follow);
        connect(v->horizontalScrollBar(), &QScrollBar::rangeChanged, this, follow);
    }
    connect(m_table->horizontalHeader(), &QHeaderView::sectionResized, this, follow);
    connect(m_table->horizontalHeader(), &QHeaderView::sectionMoved, this, follow);
    connect(m_sort, &QAbstractItemModel::modelReset, this, follow);
    connect(m_sort, &QAbstractItemModel::layoutChanged, this, follow);
    connect(m_sort, &QAbstractItemModel::rowsInserted, this, follow);
    connect(m_sort, &QAbstractItemModel::rowsRemoved, this, follow);
    connect(this, &ServerPage::listed, this, [this] {
        const auto [path, name] = std::exchange(m_renameAgain, {});
        if (!path.isEmpty() && !m_rename->isOpen() && isVisible()) QTimer::singleShot(0, this, [this, path, name] {
            if (!m_rename->isOpen() && !path.isEmpty()) m_rename->onGoOn(path);
            if (m_rename->isOpen() && m_rename->path() == path) m_rename->field()->setText(name);
        });
    });
}

// A folder read while a new name typed in it was still on its way: the list doesn't go back to the old one for a moment.
void ServerPage::withNewNames(const QString& folder, int reading, QList<RemoteEntry>* entries)
{
    m_renaming.removeIf([&](QHash<QString, NewName>::iterator it) { return it->from > 0 && reading >= it->from; });
    for (auto it = m_renaming.cbegin(); it != m_renaming.cend(); ++it) {
        if (core::parentRemote(it.key()) != folder) continue;
        const QString old = baseName(it.key()), now = it->name;
        if (std::any_of(entries->cbegin(), entries->cend(), [&](const RemoteEntry& e) { return e.name == now; })) continue;
        for (RemoteEntry& e : *entries)
            if (e.name == old) e.name = now;
    }
}

// The field over a name of the list; false: this view has no place for one (Gallery), or it isn't in it.
bool ServerPage::renameInList(const QString& path)
{
    if (m_fileView == FileView::Gallery || !isVisible()) return false;
    const RemoteEntry* e = nullptr;
    for (const RemoteEntry& x : m_model->entries())
        if (pathOf(x) == path) e = &x;
    if (!e) return false;
    m_renameRow = QModelIndex();
    if (const RenameInList::Place at = m_rename->placeOf(path); !at.viewport) return false;
    currentView()->scrollTo(m_renameRow);
    m_rename->start(path, baseName(e->name), !e->isDir);
    return m_rename->isOpen();
}
