#include "StagingPage.h"

#include "ActivityLog.h"
#include "AppData.h"
#include "Asks.h"
#include "Cards.h"
#include "FileDialogs.h"
#include "FileDrop.h"
#include "HalfFiles.h"
#include "JellyfinPlaces.h"
#include "Jobs.h"
#include "ListTable.h"
#include "Player.h"
#include "SettingsDialog.h"
#include "MatchDialog.h"
#include "MediaInfoDialog.h"
#include "MenuHelp.h"
#include "PageTable.h"
#include "PathCells.h"
#include "PathCombo.h"
#include "PathField.h"
#include "SentFiles.h"
#include "Themes.h"
#include "WayRunner.h"
#include "WayView.h"
#include "WrapRow.h"
#include "core/FileKinds.h"
#include "core/Folders.h"
#include "core/Format.h"
#include "core/Imdb.h"
#include "core/Unfinished.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTabBar>
#include <QTableView>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

using core::MediaMatch;
using core::Release;

namespace {

// The videos and subtitles in what is dropped.
QStringList videosOf(const QStringList& paths)
{
    QStringList out;
    for (const QString& p : paths) {
        const core::files::Kind k = core::files::kindOf(p, QFileInfo(p).isDir());
        if (k == core::files::Kind::Video || k == core::files::Kind::Subtitles) out << p;
    }
    return out;
}


const QString kFolder = QStringLiteral("STAGING FOLDER");
const QString kNaming = QStringLiteral("NAMING");
const QString kImdb = QStringLiteral("IMDB TITLES");
const QString kFiles = QStringLiteral("FILES");
const QString kActivity = QStringLiteral("ACTIVITY");

QString showKey(const QString& title, int year) { return core::ImdbIndex::key(title) + QLatin1Char('|') + QString::number(year); }

QString matchText(const MediaMatch& m)
{
    if (!m.isValid()) return {};
    QString t = m.title;
    if (m.year > 0) t += QStringLiteral(" (%1)").arg(m.year);
    return t;
}

struct ShowFound {
    MediaMatch match;
    QList<core::ImdbTitle> fits;                      // all that have this name, the best first
};
constexpr int kMostFits = 12;

// What a file is: chosen by hand, else found in IMDb's list, else (without the list) as its own name says.
void matchRow(StagingRow& r, const core::ImdbIndex& idx, const QHash<QString, MediaMatch>& byFile, const QHash<QString, MediaMatch>& byShow,
              QHash<QString, ShowFound>& shows)       // shows: one look-up per show
{
    const Release& rel = r.file.release;
    r.match = {};
    r.source = StagingRow::NoMatch;
    r.sure = {};
    const auto rate = [&r, &idx](const QList<core::ImdbTitle>& fits) { r.sure = core::way::sureness(r.file.release, QFileInfo(r.file.path).fileName(), fits, idx.isOpen()); };
    if (byFile.contains(r.file.path)) {
        r.match = byFile.value(r.file.path);
        r.source = StagingRow::ByHand;
    } else if (rel.kind == Release::Episode && !rel.title.isEmpty()) {
        const QString k = showKey(rel.title, rel.year);
        if (byShow.contains(k)) {
            r.match = byShow.value(k);
            r.source = StagingRow::ByHand;
        } else {
            if (!shows.contains(k)) {
                ShowFound s;
                MediaMatch& m = s.match;
                const QList<core::ImdbTitle> found = s.fits = idx.find(rel.title, rel.year, Release::Episode, kMostFits);
                if (!found.isEmpty()) {
                    m = {Release::Episode, found.first().id, found.first().title, found.first().year};
                } else if (!idx.isOpen()) {
                    m = {Release::Episode, QString(), rel.title, rel.year};
                }
                shows.insert(k, s);
            }
            const ShowFound s = shows.value(k);
            r.match = s.match;
            rate(s.fits);
            r.source = r.match.isValid() ? (r.match.imdbId.isEmpty() ? StagingRow::FromName : StagingRow::FromImdb) : StagingRow::NoMatch;
        }
    } else if (!rel.title.isEmpty()) {
        const QList<core::ImdbTitle> found = idx.find(rel.title, rel.year, Release::Movie, kMostFits);
        rate(found);
        if (!found.isEmpty()) {
            r.match = {Release::Movie, found.first().id, found.first().title, found.first().year};
            r.source = StagingRow::FromImdb;
        } else if (!idx.isOpen() && rel.year > 0) {
            r.match = {Release::Movie, QString(), rel.title, rel.year};
            r.source = StagingRow::FromName;
        }
    } else {
        rate({});
    }
    if (r.source == StagingRow::ByHand) r.sure = {true, core::way::Trouble::None, {}};
}

// The worker's part: read the folder (without the Ready folder, if that is inside of it), then match each file.
QList<StagingRow> scanAndMatch(const QString& folder, const QString& ready, const QString& db, const QHash<QString, MediaMatch>& byFile,
                               const QHash<QString, MediaMatch>& byShow, const QSet<QString>& leftOut, const std::atomic_bool* stop)
{
    QList<StagingRow> rows;
    const QList<core::StagedFile> files = core::scanStaging(folder, stop);
    core::ImdbIndex idx(db);
    QHash<QString, ShowFound> shows;
    const QString made = QDir::cleanPath(ready) + QLatin1Char('/');
    for (const core::StagedFile& f : files) {
        if (stop && *stop) return {};
        if (f.path.startsWith(made, Qt::CaseInsensitive)) continue;
        StagingRow r;
        r.file = f;
        r.included = !leftOut.contains(f.path);
        matchRow(r, idx, byFile, byShow, shows);
        rows << r;
    }
    return rows;
}

// A file's folder, with the file chosen in it.
void showInFolder(const QString& path)
{
#ifdef Q_OS_WIN
    QProcess p;
    p.setProgram(QStringLiteral("explorer.exe"));
    p.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(path)));
    if (QFileInfo::exists(path) && p.startDetached()) return;
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}

QString videosAnd(int videos, int subtitles)    // "13 videos and 1 subtitle"
{
    const QString v = core::fmt::countOf(videos, QStringLiteral("video"), QStringLiteral("videos"));
    const QString s = core::fmt::countOf(subtitles, QStringLiteral("subtitle"), QStringLiteral("subtitles"));
    return subtitles == 0 ? v : videos == 0 ? s : QStringLiteral("%1 and %2").arg(v, s);
}

// "Film.mkv.!qB" is Film.mkv once it is complete.
QString wholeName(const QString& path)
{
    const QString whole = core::half::finishedName(path);
    return whole.isEmpty() ? path : whole;
}

QString quoted(const QString& folder) { return QStringLiteral("“%1”").arg(QFileInfo(QDir::cleanPath(folder)).fileName()); }

// What something in the Ready folder was made from: a video by its path, a subtitle by its own and its video's.
QString madeKey(const QString& video, const QString& subtitle) { return video + QLatin1Char('|') + subtitle; }
bool isThere(const core::ReadyItem& i) { const QFileInfo f(i.target); return f.isFile() && f.size() == i.bytes; }
bool otherName(const core::ReadyItem& i) { return !i.before.isEmpty() && QDir::cleanPath(i.before) != QDir::cleanPath(i.target); }

QString placeText(const QString& to)            // "Media Server:/Films/Faust.avi": "/Films/Faust.avi on Media Server"
{
    const qsizetype at = to.indexOf(QLatin1String(":/"));
    return at > 1 ? QStringLiteral("%1 on %2").arg(to.mid(at + 1), to.left(at)) : QDir::toNativeSeparators(to);
}

// Why a half file can't be added: what its torrent says, else what the file itself says.
QString halfText(const QString& path)
{
    if (const auto h = HalfFiles::all().of(path)) return HalfFiles::all().why(*h);
    return core::half::saysSo(path) ? QStringLiteral("Its name says that it is still being downloaded. It can be added once it is finished; Refresh looks again.")
                                    : QStringLiteral("Parts of this file are missing: its download was never finished.");
}

using pagetable::note;

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The table

void StagingModel::setRows(const QList<StagingRow>& rows)
{
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

void StagingModel::changed()
{
    if (!m_rows.isEmpty()) emit dataChanged(index(0, 0), index(int(m_rows.size()) - 1, ColumnCount - 1));
}

void StagingModel::setColors(const QColor& ok, const QColor& err, const QColor& muted, const QColor& warn)
{
    m_ok = ok;
    m_err = err;
    m_muted = muted;
    m_warn = warn;
    changed();
}

int StagingModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(m_rows.size()); }
int StagingModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : ColumnCount; }

QVariant StagingModel::data(const QModelIndex& index, int role) const
{
    const StagingRow* r = at(index.row());
    if (!r) return {};
    const int col = index.column();
    struct Shown { const char *text, *icon; int order; };
    const auto shown = [&]() -> Shown {
        switch (r->state) {
        case StagingRow::Failed: return {"✕ Failed", "close", 0};
        case StagingRow::Clash: return {"✕ Same Name Twice", "close", 1};
        case StagingRow::NeedsMatch: return {"! Needs a Match", "alert", 2};
        case StagingRow::Ready: return {"To Add", "plus", 3};
        case StagingRow::Subtitles: return {"Subtitles to Add", "plus", 4};
        case StagingRow::Half: return {r->cutOff ? "Not Complete" : "Still Downloading", "clock", 9};
        case StagingRow::Rename: return {"To Rename", "rename", 5};
        case StagingRow::AlreadyThere: return {"✓ In Ready Folder", "check", 6};
        case StagingRow::Sent: return {"✓ Sent", "check", 7};
        case StagingRow::LeftOut: return {"Left Out", "minus", 8};
        }
        return {"", "", 10};
    };
    switch (role) {
    case Qt::DisplayRole:
        switch (col) {
        case File: return r->file.relative;
        case Match: {
            QString t = matchText(r->match);
            if (t.isEmpty()) return QString();
            const Release rel = r->match.numbered(r->file.release);
            if (r->match.kind == Release::Episode && rel.season >= 0 && rel.episode >= 0) {
                t += QStringLiteral(" · S%1E%2").arg(rel.season, 2, 10, QLatin1Char('0')).arg(rel.episode, 2, 10, QLatin1Char('0'));
                if (rel.lastEpisode > rel.episode) t += QStringLiteral("-E%1").arg(rel.lastEpisode, 2, 10, QLatin1Char('0'));
            }
            return t;
        }
        case NewName: return QDir::toNativeSeparators(r->target);
        case State: return QString::fromUtf8(shown().text);
        }
        break;
    case pathcells::kIconRole:
        if (col == State) return QString::fromLatin1(shown().icon);
        if (col == Match && r->source == StagingRow::ByHand) return QStringLiteral("rename");   // chosen by hand
        return {};
    case Qt::CheckStateRole:
        if (col == File) return r->included && r->state != StagingRow::Half ? Qt::Checked : Qt::Unchecked;
        break;
    case Qt::ForegroundRole:
        if (col == State) {
            if ((r->state == StagingRow::AlreadyThere || r->state == StagingRow::Sent) && m_ok.isValid()) return m_ok;
            if ((r->state == StagingRow::Clash || r->state == StagingRow::Failed) && m_err.isValid()) return m_err;
            if (r->state == StagingRow::NeedsMatch && m_warn.isValid()) return m_warn;
            if (r->state == StagingRow::LeftOut && m_muted.isValid()) return m_muted;
        }
        if (r->state == StagingRow::Half && m_muted.isValid()) return m_muted;
        if (col == Match && r->source == StagingRow::FromName && m_muted.isValid()) return m_muted;
        if (!r->included && m_muted.isValid()) return m_muted;
        break;
    case Qt::ToolTipRole:
        if (col == File) {
            QString t = QDir::toNativeSeparators(r->file.path) + QStringLiteral("\n") + core::fmt::size(r->file.bytes);
            if (!r->file.subtitles.isEmpty())
                t += QStringLiteral("\n%1").arg(core::fmt::countOf(r->file.subtitles.size(), QStringLiteral("subtitle file"), QStringLiteral("subtitle files")));
            if (r->state == StagingRow::Half) t += QLatin1Char('\n') + halfText(r->file.path);
            return t;
        }
        if (col == Match) {
            const QString kind = r->match.kind == Release::Episode ? QStringLiteral("A show") : r->match.kind == Release::Movie ? QStringLiteral("A movie") : QString();
            const QString id = r->match.imdbId.isEmpty() ? QString() : QStringLiteral(" (IMDb %1)").arg(r->match.imdbId);
            const QString what = kind.isEmpty() ? QString() : kind + id + QStringLiteral(". ");
            switch (r->source) {
            case StagingRow::FromImdb: return what + QStringLiteral("Found on IMDb by the file's name. Double-click to choose another.");
            case StagingRow::FromName: return what + QStringLiteral("Read from the file's name alone, because the IMDb titles aren't downloaded. Double-click to choose another.");
            case StagingRow::ByHand: return what + QStringLiteral("Chosen by hand. Double-click to change it.");
            default: return QStringLiteral("Nothing was found for this name. Double-click to choose the movie or the show.");
            }
        }
        if (col == NewName) return r->target.isEmpty() ? QVariant() : QVariant(QDir::toNativeSeparators(r->target));
        switch (r->state) {
        case StagingRow::Clash: return QStringLiteral("Another file would get the same new name. Leave one of them out or choose another match.");
        case StagingRow::NeedsMatch: return QStringLiteral("Double-click to choose the movie or the show.");
        case StagingRow::Rename: return QStringLiteral("It is in the Ready folder under the name it had before, %1. Adding gives it the new one.").arg(QFileInfo(r->before).fileName());
        case StagingRow::Subtitles: return QStringLiteral("The video is in the Ready folder, but not all of its subtitles.");
        case StagingRow::Failed:
        case StagingRow::Sent: return r->why;
        case StagingRow::Half: return halfText(r->file.path);   // (asked each time: it says how far it is)
        case StagingRow::LeftOut: return r->why.isEmpty() ? QStringLiteral("Tick it to add it after all.") : r->why;
        default: break;
        }
        break;
    case SortRole:
        switch (col) {
        case File: return r->file.relative.toLower();
        case Match:
            return matchText(r->match).toLower() + QStringLiteral(" %1 %2").arg(qMax(0, r->file.release.season), 3, 10, QLatin1Char('0'))
                                                       .arg(qMax(0, r->file.release.episode), 4, 10, QLatin1Char('0'));
        case NewName: return r->target.toLower();
        case State: return shown().order;
        }
        break;
    case StateRole: return int(r->state);
    }
    return {};
}

bool StagingModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (role != Qt::CheckStateRole || index.column() != File || index.row() >= m_rows.size()) return false;
    const bool on = value.toInt() == Qt::Checked;
    if (m_rows[index.row()].included == on) return false;
    m_rows[index.row()].included = on;
    emit includedChanged();
    return true;
}

QVariant StagingModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal) return {};
    if (role == Qt::DisplayRole) {
        switch (section) {
        case File: return QStringLiteral("File");
        case Match: return QStringLiteral("Match");
        case NewName: return QStringLiteral("New Name");
        case State: return QStringLiteral("Status");
        }
    }
    if (role == Qt::TextAlignmentRole) return int(Qt::AlignLeft | Qt::AlignVCenter);
    if (role == Qt::InitialSortOrderRole) return int(Qt::AscendingOrder);   // names A to Z, states as listed
    return {};
}

Qt::ItemFlags StagingModel::flags(const QModelIndex& index) const
{
    Qt::ItemFlags f = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (const StagingRow* r = at(index.row()); index.column() == File && r && r->state != StagingRow::Half) f |= Qt::ItemIsUserCheckable;
    return f;
}

void StagingFilter::refilter()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateFilter();
#endif
}

void StagingFilter::setShow(const QString& show)
{
    m_show = show;
    refilter();
}

void StagingFilter::setText(const QString& text)
{
    m_text = text.trimmed();
    refilter();
}

bool StagingFilter::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    const QModelIndex i = sourceModel()->index(row, 0, parent);
    const int state = i.data(StagingModel::StateRole).toInt();
    static const QHash<QString, QList<int>> shown = {
        {QStringLiteral("needs"), {StagingRow::NeedsMatch}}, {QStringLiteral("ready"), {StagingRow::Ready, StagingRow::Rename, StagingRow::Subtitles, StagingRow::Failed}},
        {QStringLiteral("done"), {StagingRow::AlreadyThere}}, {QStringLiteral("clash"), {StagingRow::Clash}},
        {QStringLiteral("sent"), {StagingRow::Sent}},         {QStringLiteral("out"), {StagingRow::LeftOut}},
        {QStringLiteral("half"), {StagingRow::Half}}};
    if (const auto want = shown.constFind(m_show); want != shown.cend() && !want->contains(state)) return false;
    if (!m_text.isEmpty()) {
        const QString all = i.data().toString() + QLatin1Char(' ') +
                            sourceModel()->index(row, StagingModel::Match, parent).data().toString();
        if (!all.contains(m_text, Qt::CaseInsensitive)) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// The page

StagingPage::StagingPage(Settings& s, QWidget* parent) : Page(parent), m_s(s)
{
    m_imdbDir = QDir(appdata::folder()).filePath(QStringLiteral("imdb"));
    m_net = new QNetworkAccessManager(this);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    m_cards = new Cards(s, key(), this);
    connect(m_cards, &Cards::changed, this, &StagingPage::saveSettingsSoon);
    connect(m_cards, &Cards::toggled, this, [this](const QString& t, bool open) { if (t == kActivity) emit activityToggled(open); });
    loadMemory();

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* columns = new QWidget;
    auto* h = new QHBoxLayout(columns);
    h->setContentsMargins(12, 12, 12, 12);
    h->setSpacing(12);
    h->addWidget(buildLeft(), 0);
    h->addWidget(buildRight(), 1);
    auto* files = new QWidget;
    auto* fv = new QVBoxLayout(files);
    fv->setContentsMargins(0, 0, 0, 0);
    fv->setSpacing(0);
    fv->addWidget(columns, 1);
    fv->addWidget(buildBottom());
    m_way = new WayRunner(s, this);
    m_wayView = new WayView(s, this, m_way);
    m_tabs = new QTabBar;
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->addTab(QStringLiteral("Files"));
    m_tabs->addTab(QString());
    nameTabs();
    auto* top = new QHBoxLayout;
    top->setContentsMargins(12, 10, 12, 0);
    top->addWidget(m_tabs);
    v->addLayout(top);
    m_stack = new QStackedWidget;
    m_stack->addWidget(files);
    m_stack->addWidget(m_wayView);
    v->addWidget(m_stack, 1);
    m_tabs->setCurrentIndex(qBound(0, s.stagingTab, 1));
    m_stack->setCurrentIndex(m_tabs->currentIndex());
    m_stack->currentWidget()->stackUnder(m_stack->widget(m_stack->currentIndex() == FilesTab ? WayTab : FilesTab));   // (the hidden one: the parts of the tab shown are found first)
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        m_stack->setCurrentIndex(i);
        m_s.stagingTab = i;
        saveSettingsSoon();
    });
    connect(m_wayView, &WayView::settingsChanged, this, &StagingPage::saveSettingsSoon);
    connect(m_way, &WayRunner::changed, this, [this] {
        nameTabs();
        emit statusChanged();
        emit badgeChanged();
    });
    buildMenu();
    new FileDrop(this, [this](const QPoint& at, const QStringList& paths) {
        const bool folder = paths.size() == 1 && QFileInfo(paths.first()).isDir();
        if (m_working || m_tabs->currentIndex() != FilesTab) return QRect();
        switch (takerAt(at)) {
        case Taker::Staging: return folder ? fieldAt(m_folderCombo, m_folderBrowse) : QRect();
        case Taker::Ready: return folder ? fieldAt(m_readyEdit, m_readyBrowse) : QRect();
        case Taker::Files: return videosOf(paths).isEmpty() ? QRect() : FileDrop::on(this, m_filesCard);
        case Taker::Nothing: break;
        }
        return QRect();
    }, [this](const QPoint& at, const QStringList& paths) { dropped(at, paths); });

    m_cards->setup(m_leftCol, m_leftScroll->widget(), m_leftScroll, {kFolder, kNaming, kImdb}, &m_s.stagingLeftCards,
                   m_rightCol, m_rightWidget, {kFiles, kActivity}, &m_s.stagingRightCards, {kFiles, kActivity});
    connect(&SentFiles::all(), &SentFiles::changed, this, [this] { if (!m_working) computeTargets(); });
    connect(&HalfFiles::all(), &HalfFiles::changed, this, &StagingPage::halvesChanged);
    applyLook();
    updateImdbCard();
    showFolderTrouble();
    updateButtons();
    QTimer::singleShot(0, this, [this] { refresh(); });
}

StagingPage::~StagingPage()
{
    if (m_stop) *m_stop = true;
}

// What finished on Torrents or Usenet meanwhile is there when the page is opened again.
void StagingPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    if (m_read.isValid() && m_read.elapsed() > 3000 && !busy() && QFileInfo(stagingFolder()).isDir()) read(true);
}

// The cards are the window's shared ones (Cards): a padlock and Hide/Show in the title row, dragged in their column
// or into the other one, the left column's width dragged at its edge.
QFrame* StagingPage::makeCard(const QString& title, QVBoxLayout** body) { return m_cards->make(title, body); }

void StagingPage::setCardOpen(const QString& name, bool open, bool save) { m_cards->setOpen(name, open, save); }

void StagingPage::sayAt(QLabel* line, const QString& text)
{
    line->setText(core::fmt::breakable(text));
    line->setVisible(!text.isEmpty());
}

QWidget* StagingPage::buildLeft()
{
    auto* col = new CardColumn;
    m_leftCol = new CardStack(col);
    m_leftCol->setContentsMargins(0, 0, 0, 0);
    m_leftCol->setSpacing(12);

    // FOLDERS: each with its name above it and, when something is wrong with it, the reason right under it.
    QVBoxLayout* b = nullptr;
    QLabel* cardTitle = nullptr;
    m_leftCol->addWidget(m_foldersCard = m_cards->make(kFolder, &b, &cardTitle));
    if (cardTitle) cardTitle->setText(QStringLiteral("FOLDERS"));
    const auto folder = [&b](const QString& name, QWidget* field, const QString& tip, QLabel** bad) {
        auto* group = new QVBoxLayout;
        group->setSpacing(4);
        auto* label = new QLabel(name);
        label->setBuddy(field);
        group->addWidget(label);
        auto* row = new QHBoxLayout;
        row->setSpacing(8);
        auto* choose = new QPushButton(QStringLiteral("Choose…"));
        choose->setToolTip(tip);
        row->addWidget(field, 1);
        row->addWidget(choose);
        group->addLayout(row);
        *bad = new QLabel;
        (*bad)->setProperty("tone", QStringLiteral("err"));
        (*bad)->setWordWrap(true);
        (*bad)->hide();
        group->addWidget(*bad);
        b->addLayout(group);
        return choose;
    };
    m_folderCombo = new PathCombo(18);
    m_folderCombo->setToolTip(QStringLiteral("The folder the downloads are in. qBittorrent's download folders are listed."));
    QStringList folders = qbittorrentFolders();
    if (!m_s.stagingFolder.isEmpty() && !folders.contains(m_s.stagingFolder, Qt::CaseInsensitive)) folders.prepend(m_s.stagingFolder);
    if (folders.isEmpty()) folders << QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    for (const QString& f : std::as_const(folders)) m_folderCombo->addItem(QDir::toNativeSeparators(f), f);
    const int at = m_s.stagingFolder.isEmpty() ? 0 : m_folderCombo->findData(m_s.stagingFolder);
    m_folderCombo->setCurrentIndex(qMax(0, at));
    QPushButton* browse = m_folderBrowse = folder(QStringLiteral("Staging Folder"), m_folderCombo, QStringLiteral("Choose the folder the downloads are in."), &m_folderBad);
    connect(m_folderCombo, &QComboBox::currentIndexChanged, this, [this] {
        m_s.stagingFolder = m_folderCombo->currentData().toString();
        m_readyEdit->setUsual(QDir::toNativeSeparators(usualReady()));
        saveSettingsSoon();
        showFolderTrouble();
        refresh();
        emit readyChanged();                                   // (without a folder of its own, Ready is beside this one)
    });
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Choose the Staging Folder"), stagingFolder(),
                                                            filedialogs::options(QFileDialog::ShowDirsOnly));
        if (f.isEmpty()) return;
        useFolder(QDir::cleanPath(f));
    });
    b->addSpacing(4);
    m_readyEdit = new PathField(QDir::toNativeSeparators(m_s.readyFolder));
    m_readyEdit->setUsual(QDir::toNativeSeparators(usualReady()));
    m_readyEdit->setToolTip(QStringLiteral("Where the Jellyfin names are made, ready to send to the server. Empty: "
                                           "“Ready for Jellyfin” beside the staging folder."));
    QPushButton* browseReady = m_readyBrowse = folder(QStringLiteral("Ready Folder"), m_readyEdit, QStringLiteral("Choose the folder for the new names."), &m_readyBad);
    connect(m_readyEdit, &QLineEdit::editingFinished, this, [this] {
        const QString typed = m_readyEdit->typed();
        if (const QString own = QDir::toNativeSeparators(typed); !own.isEmpty() && own != m_readyEdit->text()) m_readyEdit->setText(own);
        setReadyFolder(QDir::fromNativeSeparators(typed));
    });
    connect(browseReady, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Choose the Ready Folder"), readyFolder(),
                                                            filedialogs::options(QFileDialog::ShowDirsOnly));
        if (f.isEmpty()) return;
        m_readyEdit->setText(QDir::toNativeSeparators(f));
        setReadyFolder(QDir::cleanPath(f));
    });
    b->addSpacing(4);
    b->addWidget(note(QStringLiteral("The files in the staging folder are never renamed or changed, so they can go on seeding. "
                                     "The new names are made in the Ready folder: hard links on the same drive (no extra "
                                     "space), copies elsewhere.")));

    // NAMING
    m_leftCol->addWidget(makeCard(kNaming, &b));
    b->addWidget(note(QStringLiteral("Jellyfin's standard naming: Movies/Title (Year)/Title (Year).mkv and "
                                     "TV/Show (Year)/Season 01/Show S01E02.mkv.")));
    m_idCheck = new QCheckBox(QStringLiteral("IMDb ID in Folder Names"));
    m_idCheck->setChecked(m_s.imdbInFolders);
    m_idCheck->setToolTip(QStringLiteral("Adds [imdbid-tt…] to each movie's and show's folder name, so Jellyfin matches "
                                         "exactly that IMDb title."));
    m_subsCheck = new QCheckBox(QStringLiteral("Subtitles Too"));
    m_subsCheck->setChecked(m_s.stagingSubtitles);
    m_subsCheck->setToolTip(QStringLiteral("Subtitle files that come with a video get its new name and their language: "
                                           "Title (Year).en.srt."));
    b->addWidget(m_idCheck);
    b->addWidget(m_subsCheck);
    connect(m_idCheck, &QCheckBox::toggled, this, [this](bool on) { m_s.imdbInFolders = on; saveSettingsSoon(); computeTargets(); });
    connect(m_subsCheck, &QCheckBox::toggled, this, [this](bool on) { m_s.stagingSubtitles = on; saveSettingsSoon(); computeTargets(); });

    // IMDB TITLES
    m_leftCol->addWidget(makeCard(kImdb, &b));
    m_imdbStatus = new QLabel;
    m_imdbStatus->setWordWrap(true);
    b->addWidget(m_imdbStatus);
    m_imdbBad = new QLabel;
    m_imdbBad->setProperty("tone", QStringLiteral("err"));
    m_imdbBad->setWordWrap(true);
    m_imdbBad->hide();
    b->addWidget(m_imdbBad);
    m_imdbBtn = new QPushButton;
    connect(m_imdbBtn, &QPushButton::clicked, this, &StagingPage::downloadImdb);
    auto* row3 = new QHBoxLayout;
    row3->addWidget(m_imdbBtn);
    row3->addStretch();
    b->addLayout(row3);
    b->addWidget(note(QStringLiteral("IMDb's free title list, kept on this computer so names are matched without a key or "
                                     "a limit. Information courtesy of IMDb (imdb.com). Used with permission.")));

    m_leftCol->addStretch(1);
    m_leftScroll = new QScrollArea;
    m_leftScroll->setWidget(col);
    m_leftScroll->setWidgetResizable(true);
    m_leftScroll->setFrameShape(QFrame::NoFrame);
    m_leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_leftScroll->setFixedWidth(360);
    return m_leftScroll;
}

QWidget* StagingPage::buildRight()
{
    auto* col = new CardColumn;
    m_rightWidget = col;
    m_rightCol = new CardStack(col);
    m_rightCol->setContentsMargins(0, 0, 0, 0);
    m_rightCol->setSpacing(12);

    QVBoxLayout* b = nullptr;
    m_rightCol->addWidget(m_filesCard = makeCard(kFiles, &b), 4);
    auto* bar = new WrapRow;
    m_showCombo = new QComboBox;
    m_showCombo->addItem(QStringLiteral("Show: All"), QStringLiteral("all"));
    m_showCombo->addItem(QStringLiteral("Show: Needs a Match"), QStringLiteral("needs"));
    m_showCombo->addItem(QStringLiteral("Show: To Add"), QStringLiteral("ready"));
    m_showCombo->addItem(QStringLiteral("Show: In Ready Folder"), QStringLiteral("done"));
    m_showCombo->addItem(QStringLiteral("Show: Same Name Twice"), QStringLiteral("clash"));
    m_showCombo->addItem(QStringLiteral("Show: Sent"), QStringLiteral("sent"));
    m_showCombo->addItem(QStringLiteral("Show: Left Out"), QStringLiteral("out"));
    m_showCombo->addItem(QStringLiteral("Show: Still Downloading"), QStringLiteral("half"));
    m_showCombo->setCurrentIndex(qMax(0, m_showCombo->findData(m_s.stagingShow)));
    bar->addWidget(m_showCombo);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("Search Files and Matches"));
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    bar->addWidget(m_search);
    m_matchBtn = new QPushButton(QStringLiteral("Choose Match…"));
    connect(m_matchBtn, &QPushButton::clicked, this, [this] { chooseMatch(selectedSourceRows()); });
    bar->addWidget(m_matchBtn);
    b->addLayout(bar);

    m_model = new StagingModel(this);
    m_filter = new StagingFilter(this);
    m_filter->setSourceModel(m_model);
    m_filter->setSortRole(StagingModel::SortRole);
    m_filter->setShow(m_s.stagingShow);
    m_table = new ListTable;
    m_table->setModel(m_filter);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->setMinimumHeight(170);
    // A file and its new name show the name itself first, the folder behind it. Every column can be made wider or narrower
    // and moved; New Name takes what's left of the width until its own edge is dragged.
    m_table->setItemDelegateForColumn(StagingModel::File, new pathcells::PathCell(m_table));
    m_table->setItemDelegateForColumn(StagingModel::Match, new pathcells::PathCell(m_table));
    m_table->setItemDelegateForColumn(StagingModel::NewName, new pathcells::PathCell(m_table));
    m_table->setItemDelegateForColumn(StagingModel::State, new pathcells::StateCell(m_table));
    m_table->setColumns({QStringLiteral("staging"), {300, 290, 0, 150}, StagingModel::NewName, 280, 60, StagingModel::File,
                         Qt::AscendingOrder, {180, 280, 0, 0}, {StagingModel::Match}, {{StagingModel::State, QStringLiteral("In Ready Folder WW")}}},
                        &m_s.stagingTableState, &m_s.tablesKeepWidths);
    connect(m_table, &ListTable::columnsChanged, this, &StagingPage::saveSettingsSoon);
    m_table->installEventFilter(this);
    m_table->viewport()->installEventFilter(this);
    b->addWidget(m_table, 1);
    m_emptyText = new pagetable::EmptyText(m_table);
    m_summary = new QLabel;
    m_summary->setObjectName(QStringLiteral("muted"));
    m_summary->setWordWrap(true);
    b->addWidget(m_summary);
    connect(m_showCombo, &QComboBox::currentIndexChanged, this, [this] {
        m_s.stagingShow = m_showCombo->currentData().toString();
        m_filter->setShow(m_s.stagingShow);
        updateSummary();
        saveSettingsSoon();
    });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& t) {
        m_filter->setText(t);
        updateSummary();
    });
    connect(m_filter, &QAbstractItemModel::rowsInserted, this, &StagingPage::updateSummary);   // (the list looks at its filter again a little later)
    connect(m_filter, &QAbstractItemModel::rowsRemoved, this, &StagingPage::updateSummary);
    connect(m_model, &StagingModel::includedChanged, this, [this] {
        for (const StagingRow& r : std::as_const(m_model->rows())) {
            if (r.included) {
                m_leftOut.remove(r.file.path);
                m_aside.remove(r.file.path);
            } else if (!m_aside.contains(r.file.path)) {
                m_leftOut.insert(r.file.path);
            }
        }
        saveMemory();
        computeTargets();
        if (m_scanning) read(m_quiet);                         // (it began with what was left out before)
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, &StagingPage::updateMatchButton);
    connect(m_table, &QWidget::customContextMenuRequested, this, &StagingPage::rowMenu);
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        const int box = m_table->columnViewportPosition(StagingModel::File) + 26;   // (a double click on the check box ticks it twice)
        if (i.column() == StagingModel::File && m_doubleAt.x() < box) return;
        chooseMatch({m_filter->mapToSource(i).row()});
    });

    m_rightCol->addWidget(makeCard(kActivity, &b), 1);
    m_log = new ActivityLog;
    m_log->setMinimumHeight(60);
    b->addWidget(m_log, 1);
    m_rightCol->addStretch(0);
    return col;
}

QWidget* StagingPage::buildBottom()
{
    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(10);
    m_refreshBtn = new QPushButton(QStringLiteral("Refresh"));
    m_refreshBtn->setToolTip(QStringLiteral("Reads the staging folder again."));
    connect(m_refreshBtn, &QPushButton::clicked, this, &StagingPage::refresh);
    h->addWidget(m_refreshBtn);
    m_undoBtn = new QPushButton(QStringLiteral("Undo Last Run"));
    connect(m_undoBtn, &QPushButton::clicked, this, [this] { undoLast(true); });
    h->addWidget(m_undoBtn);
    h->addStretch();
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setFixedWidth(180);
    m_progress->hide();
    h->addWidget(m_progress);
    m_note = new QLabel;
    m_note->setObjectName(QStringLiteral("muted"));
    m_note->setWordWrap(true);   // a file's long name goes on in the next line instead of making the window wider
    m_note->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(m_note, 1);
    m_addBtn = new QPushButton(QStringLiteral("Add to Ready Folder"));
    m_addBtn->setObjectName(QStringLiteral("primary"));
    connect(m_addBtn, &QPushButton::clicked, this, [this] { addToReady(true); });
    m_stopBtn = new QPushButton(QStringLiteral("Stop"));
    connect(m_stopBtn, &QPushButton::clicked, this, [this] {
        if (m_stop) *m_stop = true;
        m_stopBtn->setEnabled(false);
    });
    h->addWidget(m_addBtn);
    h->addWidget(m_stopBtn);
    return bar;
}

void StagingPage::buildMenu()
{
    m_menu = new QMenu(QStringLiteral("&Staging"), this);
    QAction* refresh = m_menu->addAction(QStringLiteral("&Refresh"), this, [this] { onWay() ? m_wayView->refresh() : this->refresh(); });
    refresh->setShortcut(QKeySequence(Qt::Key_F5));
    QAction* add = m_menu->addAction(QStringLiteral("&Add to Ready Folder"), this, [this] { onWay() ? m_wayView->run(WayView::Add) : addToReady(true); });
    add->setShortcut(QKeySequence(QStringLiteral("Ctrl+Return")));
    QAction* undo = m_menu->addAction(QStringLiteral("&Undo Last Run"), this, [this] { onWay() ? m_wayView->undo() : undoLast(true); });
    undo->setShortcut(QKeySequence::Undo);
    m_menu->addSeparator();
    QAction* choose = m_menu->addAction(QStringLiteral("&Choose Match…"), this, [this] { onWay() ? m_wayView->run(WayView::Choose) : chooseMatch(selectedSourceRows()); });
    choose->setShortcut(QKeySequence(QStringLiteral("Ctrl+M")));
    QAction* info = m_menu->addAction(QStringLiteral("Media &Info…"), this, &StagingPage::showMediaInfo);
    info->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    m_menu->addSeparator();
    QAction* openStaging = m_menu->addAction(QStringLiteral("Open &Staging Folder"), this, [this] {
        if (QFileInfo(stagingFolder()).isDir()) QDesktopServices::openUrl(QUrl::fromLocalFile(stagingFolder()));
    });
    QAction* openReady = m_menu->addAction(QStringLiteral("Open Ready &Folder"), this, [this] {
        if (QFileInfo(readyFolder()).isDir()) QDesktopServices::openUrl(QUrl::fromLocalFile(readyFolder()));
    });
    m_menu->addSeparator();
    QAction* imdb = m_menu->addAction(QStringLiteral("Download IMDb &Titles…"), this, &StagingPage::downloadImdb);
    // Greyed-out commands say why (hovered); they work again when the menu closes.
    connect(m_menu, &QMenu::aboutToShow, this, [this, refresh, add, undo, choose, info, openStaging, openReady, imdb] {
        const QString busy = QStringLiteral("Wait for the files being made, or stop them.");
        menus::setAvailable(refresh, m_refreshBtn->isEnabled(), busy);
        if (onWay()) {                                 // for what is chosen in its list
            const QString noAdd = m_wayView->whyNot(WayView::Add), noChoice = m_wayView->whyNot(WayView::Choose);
            menus::setAvailable(add, noAdd.isEmpty() && !m_working, m_working ? busy : noAdd);
            menus::setAvailable(choose, noChoice.isEmpty(), noChoice);
        } else {
            menus::setAvailable(add, m_addBtn->isEnabled(), m_working ? busy : m_addBtn->toolTip());
            menus::setAvailable(choose, m_matchBtn->isEnabled(), m_matchBtn->toolTip());
        }
        menus::setAvailable(info, onWay() ? !m_wayView->onePath().isEmpty() : selectedSourceRows().size() == 1, QStringLiteral("Choose one video in the list first."));
        undo->setText(onWay() ? QStringLiteral("&Undo Leave Out") : QStringLiteral("&Undo Last Run"));
        const QString noUndo = onWay() ? m_wayView->whyNoUndo() : m_undoBtn->isEnabled() ? QString() : m_working ? busy : QStringLiteral("Nothing to undo yet.");
        menus::setAvailable(undo, noUndo.isEmpty(), noUndo);
        const QString staging = stagingFolder();
        menus::setAvailable(openStaging, QFileInfo(staging).isDir(),
                            staging.isEmpty() ? QStringLiteral("No staging folder chosen yet.")
                                              : QStringLiteral("%1 doesn't exist.").arg(QDir::toNativeSeparators(staging)));
        const QString ready = readyFolder();
        menus::setAvailable(openReady, QFileInfo(ready).isDir(),
                            ready.isEmpty() ? QStringLiteral("No staging folder chosen yet.")
                                            : QStringLiteral("%1 doesn't exist yet: Add to Ready Folder makes it.").arg(QDir::toNativeSeparators(ready)));
        imdb->setText(m_imdbBtn->text().startsWith(QLatin1String("Update")) ? QStringLiteral("Update IMDb &Titles…") : QStringLiteral("Download IMDb &Titles…"));
        menus::setAvailable(imdb, !m_imdbBusy, QStringLiteral("IMDb's title list is being downloaded."));
    });
}

void StagingPage::unitsChanged()
{
    Page::unitsChanged();
    updateSummary();
    if (m_wayView->isVisible()) m_wayView->unitsChanged();
}

QString StagingPage::stagingFolder() const
{
    if (!m_s.stagingFolder.isEmpty()) return m_s.stagingFolder;
    return m_folderCombo && m_folderCombo->count() > 0 ? m_folderCombo->itemData(0).toString() : QString();
}

void StagingPage::showFolder(const QString& folder, const QString& mark)
{
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(folder));
    if (clean.isEmpty()) return;
    showTab(FilesTab);
    m_mark = mark.isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(mark));
    useFolder(clean);
}

void StagingPage::useFolder(const QString& clean)
{
    int i = m_folderCombo->findData(clean);
    if (i < 0) {
        m_folderCombo->insertItem(0, QDir::toNativeSeparators(clean), clean);
        i = 0;
    }
    if (m_folderCombo->currentIndex() == i) refresh();
    else m_folderCombo->setCurrentIndex(i);   // reads the folder
}

// ---------------------------------------------------------------------------------------------------------------
// Dropped from the file manager

QRect StagingPage::fieldAt(const QWidget* field, const QWidget* button) const
{
    const QRect r = FileDrop::on(this, field).united(FileDrop::on(this, button));
    return r.isEmpty() ? r : r.adjusted(-6, -6, 6, 6);
}

StagingPage::Taker StagingPage::takerAt(const QPoint& at) const
{
    if (FileDrop::on(this, m_filesCard).contains(at)) return Taker::Files;
    if (!FileDrop::on(this, m_foldersCard).contains(at)) return Taker::Nothing;
    return fieldAt(m_readyEdit, m_readyBrowse).adjusted(0, -20, 0, 0).contains(at) ? Taker::Ready : Taker::Staging;   // (with its name above it)
}

void StagingPage::dropped(const QPoint& at, const QStringList& paths)
{
    const auto no = [this](const QString& why) { tell(why, QStringLiteral("warn")); };
    if (paths.isEmpty()) return;
    if (m_working) return no(QStringLiteral("Wait for the files being made, or stop them."));
    const Taker to = takerAt(at);
    const bool folder = paths.size() == 1 && QFileInfo(paths.first()).isDir();
    const QString clean = QDir::cleanPath(paths.first());
    if (to == Taker::Staging || to == Taker::Ready) {
        if (!folder) return no(QStringLiteral("Drop one folder here. Videos are dropped on the card Files."));
        const QString before = to == Taker::Ready ? m_s.readyFolder : stagingFolder();
        if (to == Taker::Ready) {
            m_readyEdit->setText(QDir::toNativeSeparators(clean));
            setReadyFolder(clean);
        } else {
            useFolder(clean);
        }
        return tell((to == Taker::Ready ? QStringLiteral("The Ready folder is now %1.") : QStringLiteral("The staging folder is now %1.")).arg(core::fmt::breakable(QDir::toNativeSeparators(clean))), QStringLiteral("ok"),
                    before.isEmpty() || QDir::cleanPath(before) == clean ? QString() : QStringLiteral("Undo"), [this, to, before] {
            if (m_working) return;
            if (to != Taker::Ready) return useFolder(before);
            m_readyEdit->setText(QDir::toNativeSeparators(before));
            setReadyFolder(before);
        });
    }
    if (to == Taker::Nothing) return no(QStringLiteral("Drop videos on the card Files, or a folder on the card Folders."));
    if (folder)
        return tell(QStringLiteral("%1 is a folder. As the staging folder, all videos in it are listed here.").arg(core::fmt::breakable(QFileInfo(clean).fileName())), QString(),
                    QStringLiteral("Use as Staging Folder"), [this, clean] { if (!m_working) useFolder(clean); });
    if (const QStringList take = videosOf(paths); !take.isEmpty()) return takeIn(take);
    no(QStringLiteral("Only videos and their subtitles belong here."));
}

void StagingPage::takeIn(const QStringList& files, bool ask)
{
    const QString folder = QDir::cleanPath(stagingFolder());
    if (m_working) return;
    if (stagingFolder().isEmpty() || !QFileInfo(folder).isDir()) return fail(QStringLiteral("Nothing was copied: the staging folder isn't there now."));
    QList<core::ReadyItem> items;
    qint64 bytes = 0;
    for (const QString& f : files) {
        const QFileInfo i(f);
        if (HalfFiles::all().ofLink(f) || core::half::saysSo(f) || core::half::hasGaps(f))   // (its copy would look complete)
            return fail(QStringLiteral("Nothing was copied: %1 isn't completely downloaded yet.").arg(core::fmt::breakable(i.fileName())));
        const QString target = QDir(folder).filePath(i.fileName());
        if (QDir::cleanPath(f).startsWith(folder + QLatin1Char('/'), Qt::CaseInsensitive) || (QFileInfo::exists(target) && core::sameFile(f, target))) continue;
        items << core::ReadyItem{i.absoluteFilePath(), target, i.size(), QString()};
        bytes += i.size();
    }
    const QString shown = core::fmt::breakable(QDir::toNativeSeparators(folder));
    if (items.isEmpty()) return tell(files.size() == 1 ? QStringLiteral("It is in the staging folder already.") : QStringLiteral("They are in the staging folder already."), QStringLiteral("warn"));
    const QStorageInfo drive(folder);
    if (drive.isValid() && drive.rootPath() != QStorageInfo(QFileInfo(items.first().source).absolutePath()).rootPath() && drive.bytesAvailable() < bytes)
        return fail(QStringLiteral("Nothing was copied: %1 are needed, and only %2 are free in %3.").arg(core::fmt::size(bytes), core::fmt::size(drive.bytesAvailable()), shown));
    const QString count = core::fmt::countOf(items.size(), QStringLiteral("file"), QStringLiteral("files"));
    if (ask && !asks::sure(this, {QStringLiteral("Copy %1 (%2) into the staging folder?").arg(count, core::fmt::size(bytes)),
                                  (items.size() == 1 ? QStringLiteral("It goes to %1. The one you dropped stays where it is.") : QStringLiteral("They go to %1. The ones you dropped stay where they are.")).arg(shown),
                                  QStringLiteral("Copy"), false, QStringLiteral("Copy into the Staging Folder")}))
        return;
    if (m_working) return;
    if (m_scanning) {                                  // (read again once they are there)
        *m_stop = true;
        ++m_generation;
        m_scanning = m_quiet = false;
    }
    m_working = m_copying = true;
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_progress->setValue(0);
    m_progress->show();
    m_note->clear();
    updateButtons();
    log(QStringLiteral("Copying %1 to %2…").arg(count, QDir::toNativeSeparators(folder)));
    reportJob(0, QFileInfo(items.first().source).fileName());
    const auto stop = m_stop;
    QPointer<StagingPage> self(this);
    QThread* t = QThread::create([self, items, stop] {
        const core::ReadyResult res = core::makeReady(items, [self, stop](qint64 done, qint64 total, const QString& file) {
            const int permille = total > 0 ? int(done * 1000 / total) : 0;
            QMetaObject::invokeMethod(qApp, [self, permille, file] {
                if (!self) return;
                self->m_progress->setValue(permille);
                self->m_note->setText(core::fmt::breakable(file));
                self->reportJob(permille / 1000.0, file);
            }, Qt::QueuedConnection);
            return !*stop;
        });
        QMetaObject::invokeMethod(qApp, [self, res, n = int(items.size())] { if (self) self->takenIn(res, n); }, Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

// Which of the two it is, is known by m_copying. Without a Pause: the copy has none.
void StagingPage::reportJob(double share, const QString& file)
{
    if (!m_working || m_forWay) return;                // (each file on its way has a job of its own)
    Jobs::Job j;
    j.id = m_copying ? QStringLiteral("staging/copy") : QStringLiteral("staging/ready");
    j.page = key();
    j.icon = m_copying ? QStringLiteral("copy") : QStringLiteral("save");
    j.title = m_copying ? QStringLiteral("Copying into the Staging Folder") : QStringLiteral("Adding to the Ready Folder");
    j.detail = file;
    j.share = share;
    j.stop = [this] { m_stopBtn->click(); };
    j.stopTip = QStringLiteral("Stop after the file being copied. What is made so far stays.");
    Jobs::it()->set(this, j);
}

void StagingPage::reportImdb(double share, const QString& detail)
{
    Jobs::Job j;
    j.id = QStringLiteral("tools/imdb");
    j.page = key();
    j.icon = QStringLiteral("download");
    j.title = QStringLiteral("IMDb Titles");
    j.detail = detail;
    j.share = share;
    j.again = [this] { downloadImdb(); };
    Jobs::it()->set(this, j);
}

void StagingPage::takenIn(const core::ReadyResult& res, int files)
{
    const QString job = QStringLiteral("staging/copy");
    m_working = m_copying = false;
    m_progress->hide();
    m_note->clear();
    const int came = res.linked + res.copied + res.already;
    const auto count = [](int n) { return core::fmt::countOf(n, QStringLiteral("file"), QStringLiteral("files")); };
    if (res.failed > 0) {
        QString why = res.errors.value(0);
        if (res.failed > 1) {
            for (const QString& e : res.errors.mid(0, 10)) log(e);
            why = QStringLiteral("Activity says why.");
        }
        Jobs::it()->failed(job, QStringLiteral("%1 of %2 couldn't be copied. %3").arg(core::fmt::count(res.failed), count(files), res.failed > 1 ? QStringLiteral("Activity on the Staging page says why.") : why));
        fail(QStringLiteral("%1 of %2 couldn't be copied. %3").arg(core::fmt::count(res.failed), count(files), why));
    } else if (res.stopped) {
        Jobs::it()->drop(job);
        const QString text = QStringLiteral("Stopped: %1 of %2 copied into the staging folder.").arg(core::fmt::count(came), count(files));
        log(text);
        tell(text, QStringLiteral("warn"));
    } else {
        Jobs::it()->done(job, count(came));
        const QString text = QStringLiteral("%1 copied into the staging folder.").arg(count(came));
        log(text);
        tell(text, QStringLiteral("ok"));
    }
    updateButtons();
    read(true);
}

QString StagingPage::readyFolder() const { return m_s.readyFolder.isEmpty() ? usualReady() : m_s.readyFolder; }

QString StagingPage::usualReady() const
{
    const QString staging = stagingFolder();
    if (staging.isEmpty()) return {};
    return QDir(QFileInfo(QDir::cleanPath(staging)).absolutePath()).filePath(QStringLiteral("Ready for Jellyfin"));
}

void StagingPage::setReadyFolder(const QString& folder)
{
    if (folder == m_s.readyFolder) return;
    m_s.readyFolder = folder;
    m_failed.clear();
    saveSettingsSoon();
    showFolderTrouble();
    computeTargets();
    emit readyChanged();
}

QString StagingPage::folderTrouble() const
{
    const QString ready = readyFolder();
    if (ready.isEmpty()) return {};
    if (const QString bad = core::folderProblem(ready); !bad.isEmpty()) return bad;
    if (QDir::cleanPath(ready).compare(QDir::cleanPath(stagingFolder()), Qt::CaseInsensitive) == 0)
        return QStringLiteral("That is the staging folder itself. The new names need a folder of their own.");
    return {};
}

void StagingPage::showFolderTrouble()
{
    const QString staging = stagingFolder();
    QString bad = staging.isEmpty() ? QString() : core::folderProblem(staging);
    if (bad.isEmpty() && !QFileInfo(staging).isDir()) bad = QStringLiteral("This folder isn't there now.");
    sayAt(m_folderBad, bad);
    sayAt(m_readyBad, folderTrouble());
}

QStringList StagingPage::qbittorrentFolders()
{
#ifdef Q_OS_WIN
    const QString ini = QDir(qEnvironmentVariable("APPDATA")).filePath(QStringLiteral("qBittorrent/qBittorrent.ini"));
#else
    const QString ini = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath(QStringLiteral("qBittorrent/qBittorrent.ini"));
#endif
    if (!QFileInfo::exists(ini)) return {};
    const QSettings q(ini, QSettings::IniFormat);   // read only: nothing is set, so nothing is written
    QStringList out;
    auto add = [&](const QString& p) {
        const QString c = QDir::cleanPath(QDir::fromNativeSeparators(p.trimmed()));
        if (!c.isEmpty() && QFileInfo(c).isDir() && !out.contains(c, Qt::CaseInsensitive)) out << c;
    };
    add(q.value(QStringLiteral("BitTorrent/Session/DefaultSavePath")).toString());
    add(q.value(QStringLiteral("Preferences/Downloads/SavePath")).toString());   // older versions
    const QVariant history = q.value(QStringLiteral("AddNewTorrentDialog/SavePathHistory"));
    QStringList h = history.toStringList();
    if (h.size() == 1) h = h.first().split(QLatin1Char(','));
    for (const QString& p : std::as_const(h)) add(p);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Reading and matching

void StagingPage::refresh()
{
    if (m_working) return;
    m_failed.clear();
    m_aside.clear();
    read(false);
}

// quiet: by itself, with the list as it is until the new one is there.
void StagingPage::read(bool quiet)
{
    const QString folder = stagingFolder();
    if (m_working) return;
    m_readAgain = false;
    showFolderTrouble();
    if (folder.isEmpty() || !QFileInfo(folder).isDir()) {
        m_model->setRows({});
        log(QStringLiteral("The staging folder %1 doesn't exist.").arg(QDir::toNativeSeparators(folder)));
        updateSummary();
        updateButtons();
        return;
    }
    if (m_stop) *m_stop = true;   // an older scan still running is told to stop
    m_stop = std::make_shared<std::atomic_bool>(false);
    const int generation = ++m_generation;
    m_scanning = true;
    m_quiet = quiet && !m_model->rows().isEmpty();
    updateButtons();
    updateSummary();
    log(QStringLiteral("Reading %1…").arg(QDir::toNativeSeparators(folder)), true);
    const QString db = imdbDb(), ready = readyFolder();
    const auto byFile = m_fileMatches;
    const auto byShow = m_showMatches;
    const auto leftOut = m_leftOut + m_aside;
    const auto stop = m_stop;
    QPointer<StagingPage> self(this);
    QThread* t = QThread::create([self, folder, ready, db, byFile, byShow, leftOut, stop, generation] {
        const QList<StagingRow> rows = scanAndMatch(folder, ready, db, byFile, byShow, leftOut, stop.get());
        if (*stop) return;
        QMetaObject::invokeMethod(qApp, [self, generation, rows] { if (self) self->onScanned(generation, rows); }, Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void StagingPage::onScanned(int generation, const QList<StagingRow>& rows)
{
    if (generation != m_generation) return;
    m_scanning = false;
    m_read.start();
    // The files chosen in the list stay chosen, and the list stays where it was scrolled to.
    QSet<QString> chosen, before, half = std::exchange(m_wereHalf, {});
    for (int i : selectedSourceRows()) chosen.insert(m_model->at(i)->file.path);
    for (const StagingRow& r : std::as_const(m_model->rows())) {
        before.insert(r.file.path);
        if (r.state == StagingRow::Half) half.insert(wholeName(r.file.path));
    }
    const int scroll = m_table->verticalScrollBar()->value();
    m_model->setRows(rows);
    learnMade();
    computeTargets();
    if (!chosen.isEmpty()) {
        QItemSelection again;
        for (int i = 0; i < rows.size(); ++i)
            if (chosen.contains(rows.at(i).file.path))
                if (const QModelIndex at = m_filter->mapFromSource(m_model->index(i, 0)); at.isValid()) again.select(at, at);
        m_table->selectionModel()->select(again, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    m_table->verticalScrollBar()->setValue(scroll);
    int needs = 0, fresh = 0;
    QStringList unknown;                                       // came since the last look, and no title was found for them
    for (const StagingRow& r : std::as_const(m_model->rows())) {
        needs += r.state == StagingRow::NeedsMatch;
        if (before.contains(r.file.path)) continue;
        ++fresh;
        if (r.state == StagingRow::NeedsMatch) unknown << QFileInfo(r.file.path).fileName();
    }
    if (m_quiet && !unknown.isEmpty() && !wayTakesIn())
        Jobs::it()->look(key(), unknown.size() == 1 ? QStringLiteral("1 new video needs a match") : QStringLiteral("%1 new videos need a match").arg(core::fmt::count(unknown.size())),
                         (unknown.size() > 3 ? unknown.mid(0, 2) << QStringLiteral("and %1 more").arg(core::fmt::count(unknown.size() - 2)) : unknown).join(QLatin1Char('\n')));
    if (!m_quiet)
        log(QStringLiteral("%1 in %2%3.")
                .arg(core::fmt::countOf(rows.size(), QStringLiteral("video"), QStringLiteral("videos")), QDir::toNativeSeparators(stagingFolder()))
                .arg(needs == 1 ? QStringLiteral(", 1 needs a match") : needs > 0 ? QStringLiteral(", %1 need a match").arg(core::fmt::count(needs)) : QString()));
    else if (fresh > 0)
        log(QStringLiteral("%1 in %2.").arg(core::fmt::countOf(fresh, QStringLiteral("new video"), QStringLiteral("new videos")), QDir::toNativeSeparators(stagingFolder())));
    // What was still being downloaded at the last look and is complete now: said, whatever page is open.
    QStringList finished;
    for (const StagingRow& r : std::as_const(m_model->rows()))
        if (r.state != StagingRow::Half && r.state != StagingRow::LeftOut && half.contains(wholeName(r.file.path))) finished << QFileInfo(r.file.path).fileName();
    for (const QString& f : std::as_const(finished)) log(QStringLiteral("Downloaded completely: %1.").arg(f));
    if (!finished.isEmpty() && isVisible() && !wayTakesIn())
        tell(finished.size() == 1 ? QStringLiteral("%1 is finished and can be added now.").arg(core::fmt::breakable(finished.first()))
                                  : QStringLiteral("%1 videos are finished and can be added now.").arg(core::fmt::count(finished.size())));
    m_quiet = false;
    selectMarked();
    updateButtons();
    emit refreshed();
}

// The torrent chosen on the Torrents page: its videos are selected, the first of them in view.
void StagingPage::selectMarked()
{
    if (m_mark.isEmpty()) return;
    const QString mark = std::exchange(m_mark, QString());
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
    const auto its = [&](const StagingRow& r) {
        const QString path = QDir::cleanPath(QDir::fromNativeSeparators(r.file.path));
        return path.compare(mark, cs) == 0 || path.startsWith(mark + QLatin1Char('/'), cs);
    };
    QList<StagingRow>& rows = m_model->rows();
    if (std::none_of(rows.cbegin(), rows.cend(), its)) return tell(QStringLiteral("There is no video of this torrent in the folder."), QStringLiteral("warn"));
    // Only its files are ticked, so the blue button adds nothing else.
    for (StagingRow& r : rows) {
        if (!r.included || its(r)) continue;
        r.included = false;
        m_aside.insert(r.file.path);
    }
    if (!m_aside.isEmpty()) {
        computeTargets();
        const bool some = std::any_of(rows.cbegin(), rows.cend(), [&](const StagingRow& r) { return its(r) && r.state != StagingRow::Half; });
        tell(some ? QStringLiteral("Only this torrent's files are ticked.") : QStringLiteral("This torrent isn't finished yet, so nothing is ticked."), QString(), QStringLiteral("Tick the Others Too"), [this] { tickAside(); });
    }
    const auto inView = [&] {
        for (int r = 0; r < m_filter->rowCount(); ++r)
            if (its(rows.at(m_filter->mapToSource(m_filter->index(r, 0)).row()))) return true;
        return false;
    };
    if (!inView()) {                                       // (the list shows others only)
        m_search->clear();
        m_showCombo->setCurrentIndex(0);
    }
    QItemSelection chosen;
    int first = -1;
    for (int r = 0; r < m_filter->rowCount(); ++r) {
        if (!its(rows.at(m_filter->mapToSource(m_filter->index(r, 0)).row()))) continue;
        chosen.select(m_filter->index(r, 0), m_filter->index(r, m_filter->columnCount() - 1));
        if (first < 0) first = r;
    }
    if (first < 0) return;
    m_table->selectionModel()->select(chosen, QItemSelectionModel::ClearAndSelect);
    m_table->selectionModel()->setCurrentIndex(m_filter->index(first, 0), QItemSelectionModel::NoUpdate);
    m_table->scrollTo(m_filter->index(first, 0), QAbstractItemView::PositionAtCenter);
    m_table->setFocus();
}

void StagingPage::goToRow(const QString& path)
{
    showTab(FilesTab);
    for (const bool all : {false, true}) {
        if (all) {                                         // the search or the Show box leaves it out
            m_search->clear();
            m_showCombo->setCurrentIndex(0);
        }
        for (int r = 0; r < m_filter->rowCount(); ++r) {
            if (m_model->at(m_filter->mapToSource(m_filter->index(r, 0)).row())->file.path != path) continue;
            m_table->selectionModel()->setCurrentIndex(m_filter->index(r, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            m_table->scrollTo(m_filter->index(r, 0), QAbstractItemView::PositionAtCenter);
            m_table->setFocus();
            return;
        }
    }
    tell(QStringLiteral("It isn't in the list any more."), QStringLiteral("warn"));
}

void StagingPage::tickAside()
{
    const QSet<QString> aside = std::exchange(m_aside, {});
    QList<int> rows;
    for (int i = 0; i < m_model->rows().size(); ++i)
        if (aside.contains(m_model->rows().at(i).file.path)) rows << i;
    setIncluded(rows, true);
}

// What the app itself made from a file, in the Ready folder of now and still there; empty: nothing.
QString StagingPage::madeFrom(const QString& key) const
{
    const QString made = m_made.value(key);
    if (made.isEmpty() || !made.startsWith(QDir::cleanPath(readyFolder()) + QLatin1Char('/'), Qt::CaseInsensitive)) return {};
    return QFileInfo::exists(made) ? made : QString();
}

// Runs of older versions kept only the names that were made. A hard link says which download it is.
void StagingPage::learnMade()
{
    if (m_learned) return;
    m_learned = true;
    const QStringList known = m_made.values();
    const QSet<QString> have(known.cbegin(), known.cend());
    QHash<qint64, QStringList> bySize;
    for (const QJsonObject& run : std::as_const(m_runs))
        for (const QJsonValue& v : run.value(QLatin1String("created")).toArray()) {
            const QFileInfo f(v.toString());
            if (!have.contains(v.toString()) && f.isFile()) bySize[f.size()] << v.toString();
        }
    if (bySize.isEmpty()) return;
    bool any = false;
    const auto learn = [&](const QString& key, const QString& source) {
        if (m_made.contains(key)) return;
        for (const QString& made : bySize.value(QFileInfo(source).size()))
            if (core::sameFile(source, made)) {
                m_made.insert(key, QDir::cleanPath(made));
                any = true;
                return;
            }
    };
    for (const StagingRow& r : std::as_const(m_model->rows())) {
        learn(r.file.path, r.file.path);
        for (const QString& sub : r.file.subtitles) learn(madeKey(r.file.path, sub), sub);
    }
    if (any) saveMemory();
}

QList<core::ReadyItem> StagingPage::itemsOf(const StagingRow& r) const
{
    QList<core::ReadyItem> items;
    if (r.target.isEmpty()) return items;
    const QString target = QDir(QDir::cleanPath(readyFolder())).filePath(r.target);
    items << core::ReadyItem{r.file.path, target, r.file.bytes, madeFrom(r.file.path)};
    const QFileInfo t(target);
    const QString base = t.absoluteDir().filePath(t.completeBaseName());
    QHash<QString, int> used;
    for (const QString& sub : r.file.subtitles) {
        QString name = core::subtitleName(base, sub, 1);
        const int n = ++used[name];
        if (n > 1) name = core::subtitleName(base, sub, n);
        const QString made = madeFrom(madeKey(r.file.path, sub));
        if (m_s.stagingSubtitles || !made.isEmpty()) items << core::ReadyItem{sub, name, QFileInfo(sub).size(), made};
    }
    return items;
}

// The Torrents page saw a file become complete (its size and its name may be others now), or a new download.
void StagingPage::halvesChanged()
{
    m_readAgain = m_working;
    if (m_working || (!m_read.isValid() && !m_scanning) || !QFileInfo(stagingFolder()).isDir()) return;
    for (const StagingRow& r : std::as_const(m_model->rows()))
        if (r.state == StagingRow::Half) m_wereHalf.insert(wholeName(r.file.path));
    if (!m_scanning) computeTargets();                         // what is half now isn't offered for another moment
    read(m_quiet || !m_scanning);
}

void StagingPage::computeTargets()
{
    QList<StagingRow>& rows = m_model->rows();
    QHash<QString, int> seen;   // target -> how many rows want it
    for (StagingRow& r : rows) {
        const QString whole = core::half::finishedName(QFileInfo(r.file.path).fileName());
        const QString ext = QFileInfo(whole.isEmpty() ? r.file.path : whole).suffix().toLower();
        r.target = core::jellyfinPath(r.match, r.file.release, ext, m_s.imdbInFolders);
        if (r.included && !r.target.isEmpty()) seen[r.target.toLower()]++;
    }
    for (StagingRow& r : rows) {
        r.before.clear();
        r.why.clear();
        const QList<core::ReadyItem> items = itemsOf(r);
        const bool named = !items.isEmpty() && otherName(items.first());                 // its file there has the name before
        const bool there = !items.isEmpty() && isThere(items.first());
        const bool own = there && (!items.first().before.isEmpty() || core::sameFile(r.file.path, items.first().target));
        if (!r.included) {
            r.state = named || own ? StagingRow::AlreadyThere : StagingRow::LeftOut;     // (un-ticked later: it is there all the same)
            if (m_aside.contains(r.file.path)) r.why = QStringLiteral("Set aside while one torrent is looked at. Tick it to add it too; Refresh ticks all of them.");
        } else if (const auto h = HalfFiles::all().of(r.file.path); h || r.file.half) {
            r.state = StagingRow::Half;
            r.cutOff = h ? h->cutOff : !core::half::saysSo(r.file.path);
        } else if (r.target.isEmpty()) {
            r.state = StagingRow::NeedsMatch;
        } else if (seen.value(r.target.toLower()) > 1 && !(own && !named)) {             // (the one that has the name keeps it)
            r.state = StagingRow::Clash;
        } else if (m_failed.contains(r.file.path)) {
            r.state = StagingRow::Failed;
            r.why = m_failed.value(r.file.path);
        } else if (named) {
            r.state = StagingRow::Rename;
            r.before = items.first().before;
        } else if (there) {
            r.state = StagingRow::AlreadyThere;
            for (const core::ReadyItem& i : items.mid(1))
                if (otherName(i) || !isThere(i)) r.state = StagingRow::Subtitles;
        } else if (const SentFiles::One* sent = SentFiles::all().sentAs(r.target, r.file.bytes)) {
            r.state = StagingRow::Sent;
            r.why = QStringLiteral("Sent on %1 to %2.").arg(core::fmt::moment(sent->when), placeText(sent->to));
        } else {
            r.state = StagingRow::Ready;
        }
    }
    m_model->changed();
    updateSummary();
    updateButtons();
}

QString StagingPage::imdbDb() const { return QDir(m_imdbDir).filePath(QStringLiteral("titles.sqlite")); }

void StagingPage::updateImdbCard()
{
    sayAt(m_imdbBad, m_imdbError);
    if (m_imdbBusy) return;
    core::ImdbIndex idx(imdbDb());
    if (idx.isOpen()) {
        m_imdbStatus->setText(QStringLiteral("%1, made %2.")
                                  .arg(core::fmt::countOf(idx.count(), QStringLiteral("title"), QStringLiteral("titles")),
                                       QLocale::system().toString(idx.builtAt().date(), QLocale::ShortFormat)));
        m_imdbBtn->setText(QStringLiteral("Update IMDb Titles"));
    } else {
        m_imdbStatus->setText(QStringLiteral("Not downloaded yet: names are read from the files alone, without IMDb IDs."));
        m_imdbBtn->setText(QStringLiteral("Download IMDb Titles"));
    }
}

void StagingPage::showFile(const QString& path) { showInFolder(path); }

QHash<int, int> StagingPage::counts() const
{
    QHash<int, int> n;
    for (const StagingRow& r : std::as_const(m_model->rows())) ++n[r.state];
    return n;
}

void StagingPage::updateSummary()
{
    const QList<StagingRow>& rows = m_model->rows();
    const QHash<int, int> n = counts();
    const int add = n.value(StagingRow::Ready) + n.value(StagingRow::Failed);
    qint64 bytes = 0;
    for (const StagingRow& r : rows)
        if (r.state == StagingRow::Ready || r.state == StagingRow::Failed) bytes += r.file.bytes;
    QStringList parts;
    parts << core::fmt::countOf(rows.size(), QStringLiteral("video"), QStringLiteral("videos"));
    if (m_filter->rowCount() != rows.size()) parts << QStringLiteral("%1 shown").arg(core::fmt::count(m_filter->rowCount()));
    if (add) parts << QStringLiteral("%1 to add (%2)").arg(core::fmt::count(add), core::fmt::size(bytes));
    const auto part = [&](int state, const QString& text) { if (n.value(state)) parts << text.arg(core::fmt::count(n.value(state))); };
    part(StagingRow::Rename, QStringLiteral("%1 to rename"));
    part(StagingRow::Subtitles, QStringLiteral("%1 with subtitles to add"));
    part(StagingRow::NeedsMatch, n.value(StagingRow::NeedsMatch) == 1 ? QStringLiteral("%1 needs a match") : QStringLiteral("%1 need a match"));
    part(StagingRow::Clash, QStringLiteral("%1 with the same name"));
    part(StagingRow::AlreadyThere, QStringLiteral("%1 in the Ready folder"));
    part(StagingRow::Sent, QStringLiteral("%1 sent"));
    part(StagingRow::LeftOut, QStringLiteral("%1 left out"));
    part(StagingRow::Half, QStringLiteral("%1 still downloading"));
    m_summary->setText(rows.isEmpty() ? QString() : parts.join(QStringLiteral(" · ")));
    QString empty;
    if (m_scanning && rows.isEmpty()) empty = QStringLiteral("Reading the Folder…");
    else if (rows.isEmpty() && !QFileInfo(stagingFolder()).isDir()) empty = QStringLiteral("The Staging Folder Isn't There\nChoose another one in the card Folders.");
    else if (rows.isEmpty()) empty = QStringLiteral("No Videos in the Staging Folder\nFilms and episodes that are downloaded into it show up here.");
    else if (m_filter->rowCount() == 0) empty = QStringLiteral("No Files Match the Filters\nChange Show or the words in Search Files and Matches.");
    m_emptyText->show(empty, !empty.isEmpty());
    emit badgeChanged();
}

void StagingPage::updateButtons()
{
    const QHash<int, int> n = counts();
    const int names = n.value(StagingRow::Rename), add = n.value(StagingRow::Ready) + n.value(StagingRow::Failed) + n.value(StagingRow::Subtitles);
    const QString trouble = folderTrouble();
    const bool reading = m_scanning && !m_quiet;
    m_refreshBtn->setEnabled(!m_working);
    m_addBtn->setEnabled(!m_working && !reading && add + names > 0 && trouble.isEmpty());
    m_addBtn->setText(add > 0 ? QStringLiteral("Add %1 to Ready Folder").arg(core::fmt::count(add + names))
                              : names > 0 ? QStringLiteral("Rename %1 in Ready Folder").arg(core::fmt::count(names)) : QStringLiteral("Add to Ready Folder"));
    m_stopBtn->setEnabled(m_working && m_stop && !*m_stop);
    m_stopBtn->setToolTip(m_copying ? QStringLiteral("Stops copying. What is there so far stays.")
                          : m_working ? QStringLiteral("Stops after the file being copied. What's made so far stays, and Undo Last Run takes it away.")
                                    : QStringLiteral("Nothing is being added now."));
    m_undoBtn->setEnabled(!m_working && !m_runs.isEmpty());
    m_undoBtn->setToolTip(m_runs.isEmpty() ? QStringLiteral("Nothing to undo yet.")
                                           : QStringLiteral("Takes away the files the last run made in the Ready folder."));
    QString why;
    if (reading) why = QStringLiteral("Reading the folder…");
    else if (!trouble.isEmpty() && add + names > 0) why = QStringLiteral("The Ready folder can't be used. %1").arg(trouble);
    else if (!m_working && add + names == 0 && !m_model->rows().isEmpty()) why = nothingText(n);
    if (!m_working) m_note->setText(core::fmt::breakable(why));
    m_addBtn->setToolTip(m_addBtn->isEnabled() ? QStringLiteral("Makes the new names in %1.").arg(QDir::toNativeSeparators(readyFolder()))
                         : m_working           ? QStringLiteral("The files are being added.")
                         : why.isEmpty()       ? QStringLiteral("No videos in the staging folder.")
                                               : why);
    updateMatchButton();
    emit statusChanged();
    emit badgeChanged();
}

// Why there is nothing to add, all of it.
QString StagingPage::nothingText(const QHash<int, int>& n) const
{
    QStringList parts;
    const auto part = [&](int state, const QString& one, const QString& many) {
        if (const int c = n.value(state)) parts << (c == 1 ? one : many.arg(core::fmt::count(c)));
    };
    part(StagingRow::Clash, QStringLiteral("1 would get the name of another"), QStringLiteral("%1 would get the same name as another"));
    part(StagingRow::NeedsMatch, QStringLiteral("1 needs a match"), QStringLiteral("%1 need a match"));
    part(StagingRow::LeftOut, QStringLiteral("1 is left out"), QStringLiteral("%1 are left out"));
    part(StagingRow::Half, QStringLiteral("1 isn't completely downloaded yet"), QStringLiteral("%1 aren't completely downloaded yet"));
    if (!parts.isEmpty()) return QStringLiteral("Nothing to add: %1.").arg(parts.join(QStringLiteral(", ")));
    if (n.value(StagingRow::Sent) && !n.value(StagingRow::AlreadyThere)) return QStringLiteral("Nothing to add: everything was sent.");
    return QStringLiteral("Nothing to add: everything is in the Ready folder.");
}

void StagingPage::updateMatchButton()
{
    const bool chosen = m_table->selectionModel()->hasSelection();
    m_matchBtn->setEnabled(chosen && !m_working);
    m_matchBtn->setToolTip(m_working ? QStringLiteral("Wait for the files being made, or stop them.")
                           : chosen  ? QStringLiteral("Which movie or show the chosen files are. A double-click on a file does the same.")
                                     : QStringLiteral("Choose a file in the list first."));
}

QList<Page::Doing> StagingPage::doing() const
{
    if (!m_working || m_forWay) return m_wayView->doing();
    return {{QStringLiteral("Staging"), m_copying ? QStringLiteral("Copying into the staging folder") : QStringLiteral("Adding to the Ready folder"), m_progress->value() / 1000.0, 0}};
}

bool StagingPage::onWay() const { return m_tabs->currentIndex() == WayTab; }
void StagingPage::showTab(int tab) { m_tabs->setCurrentIndex(qBound(0, tab, m_tabs->count() - 1)); }

void StagingPage::nameTabs()
{
    const core::way::Counts c = m_way->book().counts(m_way->now());
    const int n = c.look + c.onWay;
    const QString text = n > 0 ? QStringLiteral("On the Way to Jellyfin %1").arg(core::fmt::count(n)) : QStringLiteral("On the Way to Jellyfin");
    if (m_tabs->tabText(WayTab) != text) m_tabs->setTabText(WayTab, text);
}

bool StagingPage::wayTakesIn() const { return m_way && m_way->takesIn(); }

QStringList StagingPage::readyNames(const StagingRow& r) const
{
    const QDir ready(QDir::cleanPath(readyFolder()));
    QStringList l;
    for (const core::ReadyItem& i : itemsOf(r)) l << ready.relativeFilePath(QDir::cleanPath(i.target));
    return l;
}

void StagingPage::setLeftOut(const QStringList& paths, bool out) { setIncluded(rowsOf(paths), !out); }

QString StagingPage::badge() const
{
    if (m_way->book().anyByItself()) {                     // then it is what is on its way, and what needs a look
        const core::way::Counts c = m_way->book().counts(m_way->now());
        return c.look + c.onWay > 0 ? core::fmt::count(c.look + c.onWay) : QString();
    }
    int n = 0;
    for (const StagingRow& r : std::as_const(m_model->rows())) n += r.toAdd();
    return n > 0 ? core::fmt::count(n) : QString();
}

QString StagingPage::statusText() const
{
    if (m_working) return m_copying ? QStringLiteral("● Copying") : QStringLiteral("● Adding to Ready Folder");
    if (m_scanning && !m_quiet) return QStringLiteral("● Reading the Folder");
    if (m_imdbBusy) return QStringLiteral("● Getting IMDb Titles");
    if (const QString way = m_wayView->statusText(); !way.isEmpty()) return QStringLiteral("● ") + way;
    return QStringLiteral("● Ready");
}

QString StagingPage::statusTone() const
{
    if (m_working || (m_scanning && !m_quiet) || m_imdbBusy) return QStringLiteral("busy");
    return m_wayView->statusText().isEmpty() ? QStringLiteral("ok") : m_wayView->statusTone();
}

// ---------------------------------------------------------------------------------------------------------------
// Choosing a match

QList<int> StagingPage::selectedSourceRows() const
{
    QList<int> rows;
    for (const QModelIndex& i : m_table->selectionModel()->selectedRows()) rows << m_filter->mapToSource(i).row();
    std::sort(rows.begin(), rows.end());
    return rows;
}

QStringList StagingPage::pathsOf(const QList<int>& sourceRows) const
{
    QStringList paths;
    for (int r : sourceRows)
        if (const StagingRow* row = m_model->at(r)) paths << row->file.path;
    return paths;
}

QList<int> StagingPage::rowsOf(const QStringList& paths) const
{
    const QSet<QString> want(paths.cbegin(), paths.cend());
    QList<int> rows;
    for (int i = 0; i < m_model->rows().size(); ++i)
        if (want.contains(m_model->rows().at(i).file.path)) rows << i;
    return rows;
}

int StagingPage::applyMatch(const QList<int>& sourceRows, const MediaMatch& m, bool wholeShow)
{
    QList<StagingRow>& rows = m_model->rows();
    MediaMatch title = m;                          // the film or show alone, without a file's own numbers
    title.season = title.episode = -1;
    QSet<QString> shows;
    const auto showOf = [](const StagingRow& r) { return r.file.release.kind == Release::Episode ? showKey(r.file.release.title, r.file.release.year) : QString(); };
    if (wholeShow && m.kind == Release::Episode)
        for (int i : sourceRows)
            if (const QString k = showOf(rows.at(i)); !k.isEmpty()) {
                shows.insert(k);
                m_showMatches.insert(k, title);
            }
    int changed = 0;
    for (int i = 0; i < rows.size(); ++i) {
        StagingRow& r = rows[i];
        const bool chosen = sourceRows.contains(i), ofShow = shows.contains(showOf(r));
        if (!chosen && !ofShow) continue;
        MediaMatch now = title;
        const MediaMatch& numbers = chosen && sourceRows.size() == 1 ? m : r.match;      // numbers typed for a file stay with it
        if (m.kind == Release::Episode && numbers.season >= 0) {
            now.season = numbers.season;
            now.episode = numbers.episode;
        }
        if (ofShow && now.season < 0) m_fileMatches.remove(r.file.path);
        else m_fileMatches.insert(r.file.path, now);
        changed += !(r.match.sameTitle(now) && r.match.season == now.season && r.match.episode == now.episode);
        r.match = now;
        r.source = StagingRow::ByHand;
        r.sure = {true, core::way::Trouble::None, {}};
        m_failed.remove(r.file.path);
    }
    saveMemory();
    computeTargets();
    if (m_scanning) read(m_quiet);                 // (it began with the matches before)
    return changed;
}

void StagingPage::setMatchForTests(int row, const MediaMatch& m, bool wholeShow) { applyMatch({row}, m, wholeShow); }

void StagingPage::useAutomaticMatch(const QList<int>& sourceRows)
{
    QList<StagingRow>& rows = m_model->rows();
    QSet<QString> shows;
    QSet<int> which(sourceRows.cbegin(), sourceRows.cend());
    for (int i : sourceRows) {
        const Release& rel = rows.at(i).file.release;
        m_fileMatches.remove(rows.at(i).file.path);
        if (rel.kind == Release::Episode && m_showMatches.remove(showKey(rel.title, rel.year))) shows.insert(showKey(rel.title, rel.year));
    }
    const core::ImdbIndex idx(imdbDb());
    QHash<QString, ShowFound> known;
    int n = 0;
    for (int i = 0; i < rows.size(); ++i) {
        const Release& rel = rows.at(i).file.release;
        if (!which.contains(i) && !(rel.kind == Release::Episode && shows.contains(showKey(rel.title, rel.year)))) continue;
        n += rows.at(i).source == StagingRow::ByHand;
        matchRow(rows[i], idx, m_fileMatches, m_showMatches, known);
    }
    saveMemory();
    computeTargets();
    if (m_scanning) read(m_quiet);
    if (n > 0) log(n == 1 ? QStringLiteral("%1 is matched by its name again.").arg(QFileInfo(rows.at(sourceRows.first()).file.path).fileName())
                          : QStringLiteral("%1 files are matched by their names again.").arg(core::fmt::count(n)));
}

void StagingPage::chooseMatch(const QList<int>& sourceRows)
{
    if (sourceRows.isEmpty() || m_working || !m_model->at(sourceRows.first())) return;
    MatchDialog::Ask a;
    QSet<QString> shows;
    for (int i : sourceRows) {
        a.rows << *m_model->at(i);
        const Release& rel = a.rows.last().file.release;
        if (rel.kind == Release::Episode) shows.insert(showKey(rel.title, rel.year));
    }
    a.db = imdbDb();
    a.imdbInFolders = m_s.imdbInFolders;
    for (const StagingRow& r : std::as_const(m_model->rows())) {
        if (r.file.release.kind != Release::Episode || !shows.contains(showKey(r.file.release.title, r.file.release.year))) continue;
        ++a.ofShow;
        a.spread = a.spread || !r.match.sameTitle(a.rows.first().match);
    }
    const QStringList paths = pathsOf(sourceRows);         // (the folder may be read again while the window is open)
    const auto got = MatchDialog::ask(this, a);
    if (!got) return;
    const QList<int> rows = rowsOf(paths);
    if (rows.isEmpty()) return;
    if (got->automatic) return useAutomaticMatch(rows);
    const int changed = applyMatch(rows, got->match, got->wholeShow);
    if (changed == 0) return;
    const QString what = matchText(got->match);
    log(changed == 1 ? QStringLiteral("%1 is now matched with %2.").arg(QFileInfo(paths.first()).fileName(), what)
                     : QStringLiteral("%1 files are now matched with %2.").arg(core::fmt::count(changed), what));
    if (changed > 1) tell(QStringLiteral("%1 files are now matched with %2.").arg(core::fmt::count(changed), what), QStringLiteral("ok"));
}

void StagingPage::setIncluded(const QList<int>& sourceRows, bool on)
{
    bool any = false;
    for (int r : sourceRows) {
        if (r < 0 || r >= m_model->rows().size() || m_model->rows().at(r).included == on) continue;   // (a half file can be left out for later)
        m_model->rows()[r].included = on;
        any = true;
    }
    if (any) emit m_model->includedChanged();
}

void StagingPage::play(const QString& path)
{
    if (!QFileInfo::exists(path)) return fail(QStringLiteral("The file isn't there any more: click Refresh."));
    const QString vlc = JellyActions::player(), name = JellyActions::playerName();
    const auto elsewhere = [this, vlc, name](const QString& file) {
        if (QProcess::startDetached(vlc, {QDir::toNativeSeparators(file)})) tell(QStringLiteral("It opens in %1.").arg(name));
        else fail(QStringLiteral("%1 couldn't be started.").arg(name));
    };
    if (!m_player || (m_s.playVideosIn == QLatin1String("vlc") && !vlc.isEmpty())) return elsewhere(path);
    if (m_player->goOn(key(), path)) return;                  // (it plays already, in the corner)
    auto* film = new FileFilm(key(), path);
    const auto leave = [player = m_player] {
        if (player) player->close();
    };
    film->actions = {{.id = QStringLiteral("folder"), .text = QStringLiteral("Show in Folder"), .run = [path] { showInFolder(path); }},
                     {.id = QStringLiteral("elsewhere"), .text = QStringLiteral("Play With…"), .tip = QStringLiteral("Plays it in another program."), .fill = [this, path, vlc, name, elsewhere, leave](QMenu* m) {
                          menus::setAvailable(m->addAction(vlc.isEmpty() ? QStringLiteral("VLC") : name, m, [elsewhere, path, leave] {
                              leave();
                              elsewhere(path);
                          }), !vlc.isEmpty(), QStringLiteral("VLC isn't installed on this computer. It's free: videolan.org."));
                          m->addAction(QStringLiteral("The Usual Program for It"), m, [path, leave] {
                              leave();
                              QDesktopServices::openUrl(QUrl::fromLocalFile(path));
                          });
                          m->addSeparator();
                          m->addAction(QStringLiteral("Change the Default…"), this, [this] { emit settingsWanted(SettingsDialog::PlayingPage); });
                      }}};
    m_player->open(film, 0);
    m_player->goBack();
}

void StagingPage::showMediaInfo()
{
    if (onWay()) {
        if (const QString path = m_wayView->onePath(); !path.isEmpty()) MediaInfoDialog::openLocal(path, m_tools, this);
        return;
    }
    const QList<int> rows = selectedSourceRows();
    if (rows.size() == 1) MediaInfoDialog::openLocal(m_model->at(rows.first())->file.path, m_tools, this);
}

void StagingPage::rowMenu(const QPoint& pos)
{
    const QModelIndex at = m_table->indexAt(pos);
    if (at.isValid() && !m_table->selectionModel()->isRowSelected(at.row(), {}))
        m_table->selectionModel()->select(at, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    const QList<int> rows = selectedSourceRows();
    if (rows.isEmpty()) return;
    const bool one = rows.size() == 1;
    const StagingRow* first = m_model->at(rows.first());
    int in = 0, byHand = 0;
    QList<int> add, there;
    for (int r : rows) {
        const StagingRow* row = m_model->at(r);
        in += row->included;
        byHand += row->source == StagingRow::ByHand;
        if (row->toAdd() || row->state == StagingRow::Sent) add << r;
        if (row->state == StagingRow::AlreadyThere || row->state == StagingRow::Subtitles || row->state == StagingRow::Rename ||
            (row->state == StagingRow::Half && !madeFrom(row->file.path).isEmpty())) there << r;
    }
    const QString busy = QStringLiteral("Wait for the files being made, or stop them.");
    QMenu m(this);
    m.setToolTipsVisible(true);
    menus::setAvailable(m.addAction(QStringLiteral("Play"), this, [this, path = first->file.path] { play(path); }), one, QStringLiteral("Choose one video to play it."));
    menus::setAvailable(m.addAction(QStringLiteral("Media Info…"), this, [this] { showMediaInfo(); }), one, QStringLiteral("Choose one video to see what is in it."));
    m.addSeparator();
    QAction* choose = m.addAction(QStringLiteral("Choose Match…"), this, [this, rows] { chooseMatch(rows); });
    m.setDefaultAction(choose);
    menus::setAvailable(choose, !m_working, busy);
    menus::setAvailable(m.addAction(QStringLiteral("Use Automatic Match"), this, [this, rows] { useAutomaticMatch(rows); }), !m_working && byHand > 0,
                        m_working ? busy : one ? QStringLiteral("Its match wasn't chosen by hand.") : QStringLiteral("None of their matches was chosen by hand."));
    m.addSeparator();
    menus::setAvailable(m.addAction(QStringLiteral("Add to Ready Folder"), this, [this, add] { addToReady(true, add); }), !m_working && !add.isEmpty() && folderTrouble().isEmpty(),
                        m_working ? busy : !folderTrouble().isEmpty() ? folderTrouble() : !there.isEmpty() ? QStringLiteral("Already in the Ready folder.")
                        : in > 0 && add.isEmpty() && first->state == StagingRow::Half ? halfText(first->file.path)
                        : in == 0 ? QStringLiteral("Left out: include it first.") : one && first->state == StagingRow::Clash ? QStringLiteral("Another file would get the same name.")
                                                                                        : QStringLiteral("No new name yet: choose a match first."));
    menus::setAvailable(m.addAction(QStringLiteral("Take Out of Ready Folder"), this, [this, there] { takeOut(there); }), !m_working && !there.isEmpty(),
                        m_working ? busy : one ? QStringLiteral("It isn't in the Ready folder.") : QStringLiteral("None of them is in the Ready folder."));
    menus::setAvailable(m.addAction(QStringLiteral("Leave Out"), this, [this, rows] { setIncluded(rows, false); }), in > 0,
                        one ? QStringLiteral("Already left out.") : QStringLiteral("All already left out."));
    menus::setAvailable(m.addAction(QStringLiteral("Include"), this, [this, rows] { setIncluded(rows, true); }), in < rows.size(),
                        one ? QStringLiteral("Already included.") : QStringLiteral("All already included."));
    m.addSeparator();
    const QString path = first->file.path;
    m.addAction(QStringLiteral("Show in Folder"), this, [path] { showInFolder(path); });
    QStringList names;
    for (int r : rows)
        if (!m_model->at(r)->target.isEmpty()) names << QDir::toNativeSeparators(m_model->at(r)->target);
    menus::setAvailable(m.addAction(names.size() > 1 ? QStringLiteral("Copy New Names") : QStringLiteral("Copy New Name"), this,
                                    [names] { QApplication::clipboard()->setText(names.join(QLatin1Char('\n'))); }),
                        !names.isEmpty(), QStringLiteral("No new name yet: choose a match first."));
    const QString id = first->match.imdbId;
    menus::setAvailable(m.addAction(QStringLiteral("Open on IMDb"), this, [id] { QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.imdb.com/title/%1/").arg(id))); }),
                        !id.isEmpty(), QStringLiteral("Its IMDb ID isn't known."));
    menus::giveIcons(&m);
    m.exec(m_table->viewport()->mapToGlobal(pos));
}

// ---------------------------------------------------------------------------------------------------------------
// Making the Ready folder, and undoing it

void StagingPage::addToReady(bool ask, const QList<int>& only)
{
    if (const QString bad = addRows(ask, only, false); !bad.isEmpty()) fail(bad);
}

QString StagingPage::addForWay(const QStringList& paths)
{
    const QList<int> rows = rowsOf(paths);
    return rows.isEmpty() ? QString() : addRows(false, rows, true);
}

QString StagingPage::addRows(bool ask, const QList<int>& only, bool forWay)
{
    if (m_working || (m_scanning && !m_quiet)) return {};
    if (const QString bad = folderTrouble(); !bad.isEmpty()) {
        showFolderTrouble();
        updateButtons();
        return QStringLiteral("Nothing was added. %1").arg(bad);
    }
    if (m_scanning) {                                  // (it was read again by itself: that can wait)
        *m_stop = true;
        ++m_generation;
        m_scanning = m_quiet = false;
    }
    computeTargets();
    const QString ready = QDir::cleanPath(readyFolder());
    const QList<StagingRow>& all = m_model->rows();
    QList<int> rows = only;
    if (rows.isEmpty())
        for (int i = 0; i < all.size(); ++i)
            if (all.at(i).toAdd()) rows << i;
    QList<core::ReadyItem> items;
    QStringList keys;                                  // what each item is made from (madeKey)
    int videos = 0, names = 0, subtitles = 0;
    qint64 bytes = 0;
    for (int n : rows) {
        const StagingRow& r = all.at(n);
        if (r.target.isEmpty() || r.state == StagingRow::Clash || r.state == StagingRow::Half) continue;
        m_failed.remove(r.file.path);
        const QList<core::ReadyItem> own = itemsOf(r);
        for (qsizetype i = 0; i < own.size(); ++i) {
            const core::ReadyItem& it = own.at(i);
            if (isThere(it) && !otherName(it)) continue;
            items << it;
            keys << (i == 0 ? r.file.path : madeKey(r.file.path, it.source));
            if (otherName(it)) {
                names += i == 0;
                continue;
            }
            (i == 0 ? videos : subtitles)++;
            bytes += it.bytes;
        }
    }
    if (items.isEmpty()) return {};
    // The drive it goes to: the names of the downloads' own drive take no room, on another one the files are copied.
    QString there = ready;
    while (!QFileInfo::exists(there) && QFileInfo(there).absolutePath() != there) there = QFileInfo(there).absolutePath();
    const QStorageInfo drive(there);
    const bool copies = drive.isValid() && drive.rootPath() != QStorageInfo(stagingFolder()).rootPath();
    if (copies && bytes > 0 && drive.bytesAvailable() < bytes)
        return QStringLiteral("Nothing was added: it needs %1, and only %2 are free on %3.")
            .arg(core::fmt::size(bytes), core::fmt::size(drive.bytesAvailable()), QDir::toNativeSeparators(drive.rootPath()));
    if (ask) {
        const QString to = quoted(ready);
        QString text;
        if (videos + subtitles == 0 && names == 0) text = QStringLiteral("Give the subtitles in %1 their new names?").arg(to);
        else if (videos + subtitles == 0) text = names == 1 ? QStringLiteral("Give 1 video in %1 its new name?").arg(to)
                                                            : QStringLiteral("Give %1 videos in %2 their new names?").arg(core::fmt::count(names), to);
        else {
            text = QStringLiteral("Add %1 (%2) to %3").arg(videosAnd(videos, subtitles), core::fmt::size(bytes), to);
            if (names > 0) text += names == 1 ? QStringLiteral(" and give 1 that is there its new name") : QStringLiteral(" and give %1 that are there their new names").arg(core::fmt::count(names));
            text += QLatin1Char('?');
        }
        QStringList more;
        if (!QFileInfo(ready).isDir()) more << QStringLiteral("The folder %1 doesn't exist yet and will be made.").arg(QDir::toNativeSeparators(ready));
        if (videos + subtitles > 0)
            more << (copies ? QStringLiteral("It is on another drive than the downloads, so they are copied there. The downloads themselves aren't changed.")
                            : QStringLiteral("The new names take no extra space, and the downloads themselves aren't changed."));
        if (only.isEmpty()) {
            const QHash<int, int> n = counts();
            QStringList left;
            if (const int c = n.value(StagingRow::Clash)) left << (c == 1 ? QStringLiteral("1 that would get the name of another") : QStringLiteral("%1 that would get the same name as another").arg(core::fmt::count(c)));
            if (const int c = n.value(StagingRow::Half)) left << (c == 1 ? QStringLiteral("1 that is still being downloaded") : QStringLiteral("%1 that are still being downloaded").arg(core::fmt::count(c)));
            if (const int c = n.value(StagingRow::NeedsMatch)) left << (c == 1 ? QStringLiteral("1 that needs a match") : QStringLiteral("%1 that need a match").arg(core::fmt::count(c)));
            if (!left.isEmpty()) more << QStringLiteral("Not added: %1.").arg(left.join(QStringLiteral(", ")));
        }
        if (!asks::sure(this, {text, more.join(QLatin1Char('\n')), videos + subtitles == 0 ? QStringLiteral("Rename") : QStringLiteral("Add to Ready Folder"), false,
                               videos + subtitles == 0 ? QStringLiteral("Rename in Ready Folder") : QStringLiteral("Add to Ready Folder")}))
            return {};
        if (m_working || m_scanning) return {};
    }
    m_working = true;
    m_forWay = forWay;
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_progress->setValue(0);
    m_progress->show();
    m_note->clear();
    updateButtons();
    reportJob(0, QFileInfo(items.first().source).fileName());
    log(videos + subtitles > 0 ? QStringLiteral("Adding %1 to %2…").arg(videosAnd(videos, subtitles), QDir::toNativeSeparators(ready))
                               : QStringLiteral("Giving new names in %1…").arg(QDir::toNativeSeparators(ready)));
    const auto stop = m_stop;
    QPointer<StagingPage> self(this);
    QThread* t = QThread::create([self, items, keys, stop] {
        const core::ReadyResult res = core::makeReady(items, [self, stop](qint64 done, qint64 total, const QString& file) {
            const int permille = total > 0 ? int(done * 1000 / total) : 0;
            QMetaObject::invokeMethod(qApp, [self, permille, file] {
                if (!self) return;
                self->m_progress->setValue(permille);
                self->m_note->setText(core::fmt::breakable(file));
                self->reportJob(permille / 1000.0, file);
            }, Qt::QueuedConnection);
            return !*stop;
        });
        QMetaObject::invokeMethod(qApp, [self, res, items, keys] { if (self) self->runDone(res, items, keys); }, Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
    return {};
}

void StagingPage::runDone(const core::ReadyResult& res, const QList<core::ReadyItem>& items, const QStringList& keys)
{
    m_working = false;
    const bool forWay = std::exchange(m_forWay, false);   // then its own tab says what came of it
    m_progress->hide();
    m_note->clear();
    const QSet<QString> made(res.created.cbegin(), res.created.cend());
    QSet<QString> named;
    for (const auto& [from, to] : res.moved) named.insert(to);
    int videos = 0, subtitles = 0, names = 0, failed = 0, wanted = 0;
    QStringList reasons;                               // each one once
    for (qsizetype i = 0; i < items.size(); ++i) {
        const core::ReadyItem& it = items.at(i);
        const bool video = !keys.at(i).contains(QLatin1Char('|'));
        const QString path = keys.at(i).section(QLatin1Char('|'), 0, 0);
        wanted += video;
        if (const QString why = res.why.value(it.source); !why.isEmpty()) {
            const QString said = why.left(1).toUpper() + why.mid(1);
            failed += video;
            m_failed.insert(path, video ? said : QStringLiteral("Its subtitle %1: %2").arg(QFileInfo(it.source).fileName(), why));
            if (!reasons.contains(said)) reasons << said;
            continue;
        }
        if (isThere(it)) m_made.insert(keys.at(i), QDir::cleanPath(it.target));
        videos += video && made.contains(it.target);
        subtitles += !video && made.contains(it.target);
        names += video && named.contains(it.target);
    }
    // Earlier runs know their files under the names they have now.
    for (const auto& [from, to] : res.moved) renameInRuns(from, to);
    if (!res.created.isEmpty() || !res.moved.isEmpty()) {
        QJsonArray moved;
        for (const auto& [from, to] : res.moved) moved.append(QJsonArray{from, to});
        m_runs.append(QJsonObject{{QStringLiteral("when"), QDateTime::currentDateTime().toString(Qt::ISODate)},
                                  {QStringLiteral("created"), QJsonArray::fromStringList(res.created)},
                                  {QStringLiteral("folders"), QJsonArray::fromStringList(res.folders)},
                                  {QStringLiteral("moved"), moved}});
        while (m_runs.size() > 20) m_runs.removeFirst();
    }
    saveMemory();

    const QString to = QDir::toNativeSeparators(readyFolder());
    QStringList parts;
    if (videos + subtitles > 0) parts << QStringLiteral("%1 added").arg(videosAnd(videos, subtitles));
    if (names > 0) parts << QStringLiteral("%1 renamed").arg(videos + subtitles > 0 ? core::fmt::count(names) : core::fmt::countOf(names, QStringLiteral("video"), QStringLiteral("videos")));
    if (parts.isEmpty() && res.failed == 0) parts << (res.stopped ? QStringLiteral("nothing was added") : QStringLiteral("everything was there already"));
    const QString how = res.copied == 0 && res.linked > 0 ? QStringLiteral(" They are links and take no extra space.") : QString();
    if (res.failed > 0) {
        // The reasons first, the sum last: that is what Activity shows at its end.
        if (reasons.size() > 1)
            for (const QString& e : res.errors.mid(0, 10)) log(e);
        if (res.errors.size() > 10 && reasons.size() > 1) log(QStringLiteral("… and %1 more: the Status column has every reason.").arg(res.errors.size() - 10));
        const QString why = reasons.size() == 1 ? QStringLiteral(" %1").arg(reasons.first()) : QStringLiteral(" The Status column says why.");
        if (!forWay) Jobs::it()->failed(QStringLiteral("staging/ready"), QStringLiteral("%1 of %2 couldn't be added.").arg(core::fmt::count(res.failed), core::fmt::countOf(items.size(), QStringLiteral("file"), QStringLiteral("files")))
                                                                + (reasons.size() == 1 ? why : QStringLiteral(" The list on the Staging page says why.")));
        if (!parts.isEmpty()) log(QStringLiteral("Done: %1.").arg(parts.join(QStringLiteral(", "))));
        if (forWay) log(why.trimmed());
        else fail(parts.isEmpty() ? (wanted == 1 && failed == 1 ? QStringLiteral("The video couldn't be added.") : QStringLiteral("None of the %1 could be added.").arg(core::fmt::countOf(items.size(), QStringLiteral("file"), QStringLiteral("files")))) + why
                             : res.failed == 1 ? QStringLiteral("%1 couldn't be added.").arg(core::fmt::breakable(res.errors.value(0).section(QStringLiteral(": "), 0, 0)))
                             : QStringLiteral("%1 of %2 couldn't be added.").arg(core::fmt::count(res.failed), core::fmt::countOf(items.size(), QStringLiteral("file"), QStringLiteral("files"))) + why);
    } else if (res.stopped) {
        Jobs::it()->drop(QStringLiteral("staging/ready"));
        const QString text = QStringLiteral("Stopped: %1. The rest can be added later.").arg(parts.join(QStringLiteral(", ")));
        log(text);
        if (!forWay) tell(text, QStringLiteral("warn"));
    } else {
        const QString text = parts.join(QStringLiteral(", ")) + QLatin1Char('.');
        if (!forWay) Jobs::it()->done(QStringLiteral("staging/ready"), text.left(1).toUpper() + text.mid(1, text.size() - 2));
        log(QStringLiteral("Done: %1%2").arg(text, how));
        if (!forWay) tell(text.left(1).toUpper() + text.mid(1), QStringLiteral("ok"), QStringLiteral("Open Transfer"), [this] { emit pageWanted(QStringLiteral("transfer")); });
    }
    showFolderTrouble();
    if (res.failed == 0 && !res.stopped && !m_aside.isEmpty()) tickAside();   // (that torrent is done: the others are ticked again)
    computeTargets();
    if (m_readAgain) read(true);
    emit readyDone();
    emit readyChanged();
}

void StagingPage::renameInRuns(const QString& from, const QString& to)
{
    for (QJsonObject& run : m_runs) {
        QJsonArray created = run.value(QLatin1String("created")).toArray();
        bool any = false;
        for (qsizetype i = 0; i < created.size(); ++i)
            if (created.at(i).toString().compare(from, Qt::CaseInsensitive) == 0) {
                created[i] = to;
                any = true;
            }
        if (any) run[QStringLiteral("created")] = created;
    }
    for (auto it = m_made.begin(); it != m_made.end(); ++it)
        if (it.value().compare(from, Qt::CaseInsensitive) == 0) it.value() = to;
}

void StagingPage::undoLast(bool ask)
{
    if (m_working || m_runs.isEmpty()) return;
    const QJsonObject run = m_runs.last();
    QStringList created, folders;
    QList<QPair<QString, QString>> moved;
    for (const QJsonValue& v : run.value(QLatin1String("created")).toArray()) created << v.toString();
    for (const QJsonValue& v : run.value(QLatin1String("folders")).toArray()) folders << v.toString();
    for (const QJsonValue& v : run.value(QLatin1String("moved")).toArray()) moved << qMakePair(v.toArray().at(0).toString(), v.toArray().at(1).toString());
    const auto files = [](qsizetype n) { return core::fmt::countOf(n, QStringLiteral("file"), QStringLiteral("files")); };
    const QString text = created.isEmpty() ? QStringLiteral("Give %1 in the Ready folder %2 before back?").arg(files(moved.size()), moved.size() == 1 ? QStringLiteral("its name") : QStringLiteral("their names"))
                         : created.size() == 1 ? QStringLiteral("Take the file of the last run out of the Ready folder?")
                                               : QStringLiteral("Take the %1 of the last run out of the Ready folder?").arg(files(created.size()));
    QString more = QStringLiteral("The files in the staging folder aren't touched.");
    if (!created.isEmpty() && !moved.isEmpty()) more.prepend(QStringLiteral("%1 that got a new name then get the name before back.\n").arg(files(moved.size())));
    if (ask && !asks::sure(this, {text, more, created.isEmpty() ? QStringLiteral("Undo") : QStringLiteral("Take Out"), false, QStringLiteral("Undo Last Run")})) return;
    QStringList errors;
    QHash<QString, QString> sources;                   // what was made -> its download
    for (auto i = m_made.cbegin(); i != m_made.cend(); ++i) sources.insert(i.value(), i.key().section(QLatin1Char('|'), -1));
    const int removed = core::undoReady(created, folders, sources, &errors);
    const int back = core::undoMoves(moved, &errors);
    core::undoReady({}, folders, {}, nullptr);             // (folders that were made for new names are empty only now)
    // What couldn't be undone now can be undone later: the run stays, with the rest of it.
    QStringList rest, still;
    for (const QString& f : std::as_const(created))
        if (QFileInfo::exists(f) && core::isElsewhere(f, sources.value(f))) rest << f;   // (one that is the only one left stays for good)
    QJsonArray movedStill;
    for (const auto& [from, to] : std::as_const(moved))
        if (QFileInfo::exists(to) && !QFileInfo::exists(from)) movedStill.append(QJsonArray{from, to});
    m_runs.removeLast();
    if (!rest.isEmpty() || !movedStill.isEmpty()) {
        for (const QString& d : std::as_const(folders))
            if (QFileInfo::exists(d)) still << d;
        QJsonObject again = run;
        again[QStringLiteral("created")] = QJsonArray::fromStringList(rest);
        again[QStringLiteral("folders")] = QJsonArray::fromStringList(still);
        again[QStringLiteral("moved")] = movedStill;
        m_runs.append(again);
    }
    for (const auto& [from, to] : std::as_const(moved))
        if (!QFileInfo::exists(to)) renameInRuns(to, from);
    const QSet<QString> gone(created.cbegin(), created.cend());
    m_made.removeIf([&gone](const auto& it) { return gone.contains(it.value()) && !QFileInfo::exists(it.value()); });
    saveMemory();
    QStringList parts;
    if (removed > 0 || back == 0) parts << QStringLiteral("%1 taken out of the Ready folder").arg(files(removed));
    if (back > 0) parts << (parts.isEmpty() ? QStringLiteral("%1 got %2 before back").arg(files(back), back == 1 ? QStringLiteral("its name") : QStringLiteral("their names"))
                                            : QStringLiteral("%1 renamed back").arg(core::fmt::count(back)));
    for (const QString& e : std::as_const(errors)) log(e);
    const QString done = parts.join(QStringLiteral(", ")) + QLatin1Char('.');
    log(QStringLiteral("Undone: %1").arg(done));
    if (errors.isEmpty()) tell(QStringLiteral("Undone: %1").arg(done), QStringLiteral("ok"));
    else if (errors.size() == 1) fail(errors.first());
    else {
        // One reason for all of them is said here; the names stand in Activity above it.
        const QString why = errors.first().section(QStringLiteral(": "), 1);
        const bool same = !why.isEmpty() && std::all_of(errors.cbegin(), errors.cend(), [&why](const QString& e) { return e.section(QStringLiteral(": "), 1) == why; });
        fail(QStringLiteral("%1 couldn't be undone: %2").arg(files(errors.size()), same ? why : QStringLiteral("the lines above in Activity say why.")));
    }
    computeTargets();
    emit readyChanged();
}

void StagingPage::takeOut(const QList<int>& sourceRows)
{
    if (m_working) return;
    QStringList files, keys;
    int videos = 0;
    const QString root = QDir::cleanPath(readyFolder());
    for (int n : sourceRows) {
        const StagingRow* r = m_model->at(n);
        if (!r) continue;
        const QList<core::ReadyItem> items = itemsOf(*r);
        for (qsizetype i = 0; i < items.size(); ++i) {
            const core::ReadyItem& it = items.at(i);
            const QString file = !it.before.isEmpty() ? it.before : isThere(it) ? it.target : QString();
            if (file.isEmpty()) continue;
            files << file;
            keys << (i == 0 ? r->file.path : madeKey(r->file.path, it.source));
            videos += i == 0;
        }
    }
    if (files.isEmpty()) return;
    if (!asks::sure(this, {videos == 1 ? QStringLiteral("Take 1 video out of the Ready folder?") : QStringLiteral("Take %1 videos out of the Ready folder?").arg(core::fmt::count(videos)),
                           QStringLiteral("The files in the staging folder aren't touched. They are left out from then on, until they are ticked again."), QStringLiteral("Take Out"), false,
                           QStringLiteral("Take Out of Ready Folder")}))
        return;
    int failed = 0, only = 0;
    QStringList reasons;                                       // each one once
    for (qsizetype i = 0; i < files.size(); ++i) {
        if (!core::isElsewhere(files.at(i), keys.at(i).section(QLatin1Char('|'), -1))) {
            log(QStringLiteral("%1 stays in the Ready folder: its download isn't there any more.").arg(QFileInfo(files.at(i)).fileName()));
            ++only;
            continue;
        }
        if (const QString why = core::removeFile(files.at(i)); !why.isEmpty()) {
            log(QStringLiteral("%1 is still in the Ready folder: %2.").arg(QFileInfo(files.at(i)).fileName(), why));
            if (!reasons.contains(why)) reasons << why;
            ++failed;
            continue;
        }
        m_made.remove(keys.at(i));
        core::removeEmptyFolders(QFileInfo(files.at(i)).absolutePath(), root);
    }
    setIncluded(sourceRows, false);
    saveMemory();
    computeTargets();
    const QString text = QStringLiteral("%1 taken out of the Ready folder.").arg(core::fmt::countOf(files.size() - failed - only, QStringLiteral("file"), QStringLiteral("files")));
    if (only > 0) {
        fail(only == 1 ? QStringLiteral("1 file stays in the Ready folder: its download isn't there any more, so it is the only one left.")
                       : QStringLiteral("%1 files stay in the Ready folder: their downloads aren't there any more, so they are the only ones left.").arg(core::fmt::count(only)));
    } else if (failed > 0) {
        const QString why = reasons.size() == 1 ? reasons.first() : QStringLiteral("the lines above in Activity say why");
        fail(failed == 1 ? QStringLiteral("1 file couldn't be taken out: %1.").arg(why) : QStringLiteral("%1 files couldn't be taken out: %2.").arg(core::fmt::count(failed), why));
    } else {
        log(text);
        tell(text, QStringLiteral("ok"));
    }
    emit readyChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// IMDb's title list

void StagingPage::downloadImdb()
{
    if (m_imdbBusy) return;
    const bool again = QFileInfo::exists(imdbDb());
    if (!asks::sure(this, {again ? QStringLiteral("Download IMDb's title list again?") : QStringLiteral("Download IMDb's title list?"),
                           QStringLiteral("It's a download of about 250 MB, kept as a file of about 60 MB in the app data folder, and takes a minute or two to prepare.%1")
                               .arg(again ? QStringLiteral(" The list from before is used until then.") : QString()),
                           QStringLiteral("Download"), false, QStringLiteral("IMDb Titles")}))
        return;
    QDir().mkpath(m_imdbDir);
    m_imdbBusy = true;
    m_imdbBtn->setEnabled(false);
    m_imdbError.clear();
    sayAt(m_imdbBad, QString());
    emit statusChanged();
    const QList<QPair<QString, QString>> files = {{QString::fromLatin1(core::ImdbIndex::ratingsUrl()), QDir(m_imdbDir).filePath(QStringLiteral("title.ratings.tsv.gz"))},
                                                  {QString::fromLatin1(core::ImdbIndex::basicsUrl()), QDir(m_imdbDir).filePath(QStringLiteral("title.basics.tsv.gz"))}};
    auto next = std::make_shared<std::function<void(int)>>();
    *next = [this, files, next](int i) {
        if (i >= files.size()) {
            buildImdb();
            return;
        }
        auto* out = new QFile(files.at(i).second + QStringLiteral(".part"), this);
        if (!out->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            delete out;
            imdbFailed(QStringLiteral("Couldn't save the list in %1.").arg(QDir::toNativeSeparators(m_imdbDir)));
            return;
        }
        QNetworkRequest req{QUrl(files.at(i).first)};
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply* reply = m_net->get(req);
        connect(reply, &QNetworkReply::readyRead, this, [reply, out] { out->write(reply->readAll()); });
        connect(reply, &QNetworkReply::downloadProgress, this, [this, i, files](qint64 got, qint64 total) {
            reportImdb(total > 0 ? (i * 0.15 + (i ? 0.85 : 0.15) * double(got) / double(total)) * 0.8 : -1,   // (the second one is much bigger)
                       total > 0 ? QStringLiteral("Title list, %1 of %2").arg(core::fmt::size(got), core::fmt::size(total)) : QStringLiteral("Title list, %1").arg(core::fmt::size(got)));
            m_imdbStatus->setText(total > 0 ? QStringLiteral("Downloading %1 (%2 of 2): %3 of %4").arg(QUrl(files.at(i).first).fileName()).arg(i + 1).arg(core::fmt::size(got), core::fmt::size(total))
                                            : QStringLiteral("Downloading %1 (%2 of 2): %3").arg(QUrl(files.at(i).first).fileName()).arg(i + 1).arg(core::fmt::size(got)));
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, out, i, files, next] {
            out->write(reply->readAll());
            out->close();
            const bool ok = reply->error() == QNetworkReply::NoError;
            const QString err = reply->errorString();
            reply->deleteLater();
            const QString part = out->fileName();
            out->deleteLater();
            if (!ok) {
                QFile::remove(part);
                log(QStringLiteral("IMDb's title list: %1").arg(err));
                imdbFailed(QStringLiteral("Couldn't download IMDb's title list. Check the internet connection, then try again."));
                return;
            }
            QFile::remove(files.at(i).second);
            QFile::rename(part, files.at(i).second);
            (*next)(i + 1);
        });
    };
    log(QStringLiteral("Downloading IMDb's title list…"));
    reportImdb(-1, QStringLiteral("Title list"));
    (*next)(0);
}

void StagingPage::imdbFailed(const QString& why)
{
    Jobs::it()->failed(QStringLiteral("tools/imdb"), why, QStringLiteral("IMDb's title list isn't there"));
    m_imdbBusy = false;
    m_imdbBtn->setEnabled(true);
    m_imdbError = why;
    fail(why);
    updateImdbCard();
    emit statusChanged();
}

void StagingPage::buildImdb()
{
    const QString basics = QDir(m_imdbDir).filePath(QStringLiteral("title.basics.tsv.gz"));
    const QString ratings = QDir(m_imdbDir).filePath(QStringLiteral("title.ratings.tsv.gz"));
    const QString db = imdbDb();
    QPointer<StagingPage> self(this);
    m_imdbStatus->setText(QStringLiteral("Preparing the title list…"));
    reportImdb(-1, QStringLiteral("Preparing the title list"));
    QThread* t = QThread::create([self, basics, ratings, db] {
        QString error;
        const bool ok = core::ImdbIndex::build(basics, ratings, db, [self](const QString& text) {
            QMetaObject::invokeMethod(qApp, [self, text] { if (self) self->m_imdbStatus->setText(text); }, Qt::QueuedConnection);
            return !self.isNull();
        }, &error);
        QFile::remove(basics);   // the downloads aren't needed once the list is made
        QFile::remove(ratings);
        QMetaObject::invokeMethod(qApp, [self, ok, error] {
            if (!self) return;
            if (!ok) return self->imdbFailed(QStringLiteral("The IMDb title list couldn't be made: %1").arg(error));
            self->m_imdbBusy = false;
            self->m_imdbBtn->setEnabled(true);
            self->updateImdbCard();
            Jobs::it()->done(QStringLiteral("tools/imdb"), QStringLiteral("Title list, ready to use"));
            self->log(QStringLiteral("IMDb's title list is ready: matching again."));
            self->tell(QStringLiteral("IMDb's title list is ready."), QStringLiteral("ok"));
            emit self->statusChanged();
            self->refresh();
        }, Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

// ---------------------------------------------------------------------------------------------------------------
// Remembered between runs

void StagingPage::loadMemory()
{
    QFile f(QDir(appdata::folder()).filePath(QStringLiteral("staging.json")));
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonObject files = o.value(QLatin1String("files")).toObject();
    for (auto it = files.begin(); it != files.end(); ++it) m_fileMatches.insert(it.key(), MediaMatch::fromJson(it.value().toObject()));
    const QJsonObject shows = o.value(QLatin1String("shows")).toObject();
    for (auto it = shows.begin(); it != shows.end(); ++it) m_showMatches.insert(it.key(), MediaMatch::fromJson(it.value().toObject()));
    for (const QJsonValue& v : o.value(QLatin1String("left_out")).toArray()) m_leftOut.insert(v.toString());
    for (const QJsonValue& v : o.value(QLatin1String("runs")).toArray()) m_runs << v.toObject();
    const QJsonObject made = o.value(QLatin1String("made")).toObject();
    for (auto it = made.begin(); it != made.end(); ++it) m_made.insert(it.key(), it.value().toString());
}

void StagingPage::saveMemory()
{
    QJsonObject files, shows, made;
    for (auto it = m_fileMatches.cbegin(); it != m_fileMatches.cend(); ++it) files[it.key()] = it.value().toJson();
    for (auto it = m_showMatches.cbegin(); it != m_showMatches.cend(); ++it) shows[it.key()] = it.value().toJson();
    for (auto it = m_made.cbegin(); it != m_made.cend(); ++it) made[it.key()] = it.value();
    QJsonArray left, runs;
    for (const QString& p : std::as_const(m_leftOut)) left.append(p);
    for (const QJsonObject& r : std::as_const(m_runs)) runs.append(r);
    const QJsonObject o{{QStringLiteral("files"), files}, {QStringLiteral("shows"), shows}, {QStringLiteral("left_out"), left},
                        {QStringLiteral("runs"), runs},   {QStringLiteral("made"), made}};
    QSaveFile f(QDir(appdata::folder()).filePath(QStringLiteral("staging.json")));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

void StagingPage::saveSettingsSoon() { m_saveTimer.start(); }

// ---------------------------------------------------------------------------------------------------------------
// Page

void StagingPage::applyLook()
{
    const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(m_s.theme);   // (the one pointed at, in a preview)
    m_model->setColors(QColor(t.c(QStringLiteral("ok"))), QColor(t.c(QStringLiteral("err"))), QColor(t.c(QStringLiteral("muted"))),
                       QColor(t.c(QStringLiteral("warn"))));
    m_wayView->applyLook();
}

void StagingPage::setActivityShown(bool shown) { setCardOpen(kActivity, shown); }
bool StagingPage::activityShown() const { return m_cards->isOpen(kActivity); }

void StagingPage::resetView()
{
    m_cards->resetView();   // folds, locks, columns, the left column's width
    m_showCombo->setCurrentIndex(qMax(0, m_showCombo->findData(m_s.stagingShow)));
    m_table->resetColumns();   // widths, order and sort as at the start; New Name fills the list again
    m_wayView->resetView();
    applyLook();
}

bool StagingPage::eventFilter(QObject* watched, QEvent* e)
{
    if (m_table && watched == m_table->viewport() && e->type() == QEvent::MouseButtonDblClick) m_doubleAt = static_cast<QMouseEvent*>(e)->position().toPoint();
    if (e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (watched == m_search && k->key() == Qt::Key_Escape && !m_search->text().isEmpty()) {
            m_search->clear();
            return true;
        }
        if (watched == m_table && k->modifiers() == Qt::NoModifier) {
            const QList<int> rows = selectedSourceRows();
            const bool enter = k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter;
            if (!rows.isEmpty() && enter) {
                chooseMatch(rows);
                return true;
            }
            if (!rows.isEmpty() && k->key() == Qt::Key_Space) {          // ticks all chosen ones; once more: none
                setIncluded(rows, std::any_of(rows.cbegin(), rows.cend(), [this](int r) { return !m_model->rows().at(r).included; }));
                return true;
            }
            if (!rows.isEmpty() && k->key() == Qt::Key_Delete) {
                setIncluded(rows, false);
                return true;
            }
        }
    }
    return Page::eventFilter(watched, e);
}

void StagingPage::focusSearch()
{
    showTab(FilesTab);
    m_search->setFocus();
    m_search->selectAll();
}

void StagingPage::selectAll()
{
    if (m_tabs->currentIndex() == WayTab) m_wayView->selectAll();
    else m_table->selectAll();
}

std::optional<Page::Unfinished> StagingPage::unfinished()
{
    if (!m_working) return m_way->unfinished();
    if (m_copying) return Unfinished{QStringLiteral("Stop copying and quit?"), QStringLiteral("What is in the staging folder so far stays.")};
    return Unfinished{QStringLiteral("Stop adding files and quit?"), QStringLiteral("What is in the Ready folder so far stays. Undo Last Run can take it out the next time.")};
}

void StagingPage::stopForQuit()
{
    if (m_stop) *m_stop = true;
    m_way->stopForQuit();
}

void StagingPage::saveState()
{
    m_table->keepState();
    m_wayView->keepState();
    m_way->save();
    if (m_stop) *m_stop = true;
}

void StagingPage::log(const QString& text, bool detailed)
{
    if (detailed && !m_s.detailedLog) return;
    m_log->add(text, takeTone());
}
