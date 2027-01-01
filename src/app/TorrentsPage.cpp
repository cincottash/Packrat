#include "TorrentsPage.h"

#include "CardSnap.h"
#include "ActivityLog.h"
#include "AppData.h"
#include "Asks.h"
#include "AutoDownloads.h"
#include "AutoLibrary.h"
#include "AutoSample.h"
#include "AutoTab.h"
#include "BuiltinTorrents.h"
#include "Cards.h"
#include "FileDialogs.h"
#include "FileDrop.h"
#include "ShowInFolder.h"
#include "SyncFoldersRun.h"
#include "HalfFiles.h"
#include "Jobs.h"
#include "LimitCombo.h"
#include "MenuHelp.h"
#include "Net.h"
#include "Notice.h"
#include "PageTable.h"
#include "PathCombo.h"
#include "ProgressCell.h"
#include "QbtClient.h"
#include "StagingPage.h"
#include "ListTable.h"
#include "ScrollArea.h"
#include "SteadyText.h"
#include "Themes.h"
#include "TorrentSearcher.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDropEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QSet>
#include <QUrl>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QStorageInfo>
#include <QTabBar>
#include <QThreadPool>
#include <QRandomGenerator>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QStyle>
#include <QTableView>
#include <QTime>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

using core::QbtTorrent;

namespace {
const QString kEngine = QStringLiteral("ENGINE");
const QString kAdd = QStringLiteral("ADD TORRENT");
const QString kList = QStringLiteral("TORRENTS");
const QString kSearch = QStringLiteral("SEARCH");
const QString kActivity = QStringLiteral("ACTIVITY");
const QString kSecret = QStringLiteral("qbittorrent");
constexpr int kPollMs = 2000, kPollHiddenMs = 15000;   // how often the list is asked for, seen or not

const QString kNoList = QStringLiteral("No list yet");   // under it, while no engine is connected
constexpr qint64 kTooLong = 10 * 24 * 3600;   // a time left beyond this says nothing any more

QString group(const QbtTorrent& t)
{
    if (t.isPaused()) return t.isDone() ? QStringLiteral("done") : QStringLiteral("paused");
    if (t.isDone()) return QStringLiteral("seeding");
    return QStringLiteral("downloading");
}

bool failed(const QbtTorrent& t) { return t.state == QLatin1String("error") || t.state == QLatin1String("missingFiles"); }

// Its turn hasn't come, its files are looked at, or its details aren't there yet.
bool waits(const QbtTorrent& t)
{
    const QString& s = t.state;
    return s.startsWith(QLatin1String("queued")) || s.startsWith(QLatin1String("checking")) || s == QLatin1String("metaDL")
           || s == QLatin1String("forcedMetaDL") || s == QLatin1String("moving");
}

// Nobody sends it at the moment: it stands still, and isn't one of those that are downloading.
bool stalled(const QbtTorrent& t) { return t.state == QLatin1String("stalledDL"); }

// Paused, it keeps the speed it had for a while, sinking slowly: not shown, nor counted.
bool moves(const QbtTorrent& t) { return !t.isPaused() && !failed(t); }

// The color of its bar and its status, by the same rules as on the other pages.
QString toneOf(const QbtTorrent& t)
{
    if (failed(t)) return QStringLiteral("err");
    if (t.isDone()) return QStringLiteral("ok");
    return t.isPaused() || waits(t) || stalled(t) ? QStringLiteral("muted") : QStringLiteral("accent");
}

QString statusOf(const QbtTorrent& t)
{
    if (failed(t)) return QStringLiteral("✕ ") + t.stateText();
    return t.isDone() && !waits(t) ? QStringLiteral("✓ ") + t.stateText() : t.stateText();
}

// "0%", "31.4%", "100%": never 100 before it's complete.
QString shareOf(const QbtTorrent& t)
{
    if (t.isDone()) return core::fmt::percent(100);
    const double p = std::floor(qBound(0.0, t.progress, 0.999) * 1000) / 10;
    return core::fmt::percent(p, p > 0 ? 1 : 0);
}

// Seconds left; -1: nothing to say (complete, paused, waiting, nobody sends it).
qint64 leftOf(const QbtTorrent& t) { return t.isDone() || !moves(t) || waits(t) || t.eta < 0 || t.dlSpeed <= 0 ? -1 : t.eta; }

QString peopleOf(const QbtTorrent& t)
{
    return QStringLiteral("%1 and %2 connected").arg(core::fmt::countOf(t.seeds, QStringLiteral("seed"), QStringLiteral("seeds")),
                                                     core::fmt::countOf(t.peers, QStringLiteral("peer"), QStringLiteral("peers")));
}

// "31% of 402 MB · ↓ 2.1 MB/s · ↑ 12 KB/s · ~3 min left"
QString factsOf(const QbtTorrent& t)
{
    QStringList l{t.size > 0 ? QStringLiteral("%1 of %2").arg(shareOf(t), core::fmt::size(t.size)) : t.stateText()};
    if (moves(t) && t.dlSpeed > 0) l << QStringLiteral("↓ %1").arg(core::fmt::speed(double(t.dlSpeed)));
    if (moves(t) && t.upSpeed > 0) l << QStringLiteral("↑ %1").arg(core::fmt::speed(double(t.upSpeed)));
    if (leftOf(t) >= 0 && leftOf(t) <= kTooLong) l << QStringLiteral("%1 left").arg(core::fmt::timeLeft(leftOf(t)));
    return l.join(QStringLiteral(" · "));
}

// "“Night of the Living Dead”", "3 torrents"
QString named(const QList<QbtTorrent>& t)
{
    return t.size() == 1 ? QStringLiteral("“%1”").arg(t.first().name) : core::fmt::countOf(t.size(), QStringLiteral("torrent"), QStringLiteral("torrents"));
}

// A line's words and color ("err", "" plain or, if quiet, muted).
void say(QLabel* l, const QString& text, const QString& tone = {}, bool quiet = false)
{
    l->setText(text);
    l->setObjectName(quiet && tone.isEmpty() ? QStringLiteral("muted") : QString());
    l->setProperty("tone", tone);
    l->style()->unpolish(l);
    l->style()->polish(l);
}

// Rows that are equal in the column sorted by stand from A to Z, whichever way round it is sorted.
class ThenByName : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    bool lessThan(const QModelIndex& a, const QModelIndex& b) const override
    {
        if (QSortFilterProxyModel::lessThan(a, b)) return true;
        if (a.column() == 0 || QSortFilterProxyModel::lessThan(b, a)) return false;
        const int order = QString::localeAwareCompare(a.siblingAtColumn(0).data().toString(), b.siblingAtColumn(0).data().toString());
        return sortOrder() == Qt::DescendingOrder ? order > 0 : order < 0;
    }
};

class TorrentFilter : public ThenByName {
public:
    QString show = QStringLiteral("all");
    QString text;
    using ThenByName::ThenByName;
    void refilter()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        const QModelIndex i = sourceModel()->index(row, 0, parent);
        if (show != QLatin1String("all")) {
            const QString g = i.data(TorrentModel::FilterRole).toString();
            if (show == QLatin1String("done") ? (g != QLatin1String("done") && g != QLatin1String("seeding")) : g != show) return false;
        }
        return text.isEmpty() || i.data().toString().contains(text, Qt::CaseInsensitive);
    }
};

// The magnet links and .torrent files (or links to them) in what is dragged over the page.
QStringList torrentsIn(const QMimeData* m)
{
    QStringList out;
    for (const QUrl& u : m->urls()) {
        if (u.isLocalFile() && u.toLocalFile().endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive)) out << u.toLocalFile();
        else if (u.scheme() == QLatin1String("magnet")) out << u.toString(QUrl::FullyEncoded);
        else if (u.scheme().startsWith(QLatin1String("http")) && u.path().endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive)) out << u.toString();
    }
    if (out.isEmpty() && m->hasText())
        for (const QString& l : m->text().split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            if (l.trimmed().startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive)) out << l.trimmed();
    return out;
}
}  // namespace

// Where .torrent files are dropped (the whole page takes them): a dashed frame around what is in it.
class DropZone : public QWidget {
public:
    using QWidget::QWidget;
    void setHot(bool on)
    {
        if (m_hot == on) return;
        m_hot = on;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor line = progresscell::color(palette(), m_hot ? QStringLiteral("accent") : QStringLiteral("border"));
        QPen pen(line, m_hot ? 1.6 : 1.2, Qt::DashLine, Qt::RoundCap);
        pen.setDashPattern({4, 4});
        p.setPen(pen);
        QColor in = line;
        in.setAlphaF(m_hot ? 0.10f : 0.0f);
        p.setBrush(in);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
    }

private:
    bool m_hot = false;
};

// ---------------------------------------------------------------------------------------------------------------

void TorrentModel::setTorrents(const QList<QbtTorrent>& t)
{
    if (t.isEmpty() || m_list.isEmpty()) {
        if (t.isEmpty() && m_list.isEmpty()) return;
        beginResetModel();
        m_list = t;
        endResetModel();
        return;
    }
    QHash<QString, int> now;
    for (int i = 0; i < t.size(); ++i) now.insert(t.at(i).hash, i);
    for (int i = int(m_list.size()) - 1; i >= 0; --i) {
        if (now.contains(m_list.at(i).hash)) continue;
        beginRemoveRows({}, i, i);
        m_list.removeAt(i);
        endRemoveRows();
    }
    for (QbtTorrent& have : m_list) have = t.at(now.take(have.hash));
    if (!m_list.isEmpty()) emit dataChanged(index(0, 0), index(int(m_list.size()) - 1, ColumnCount - 1));
    if (now.isEmpty()) return;
    QList<int> fresh = now.values();
    std::sort(fresh.begin(), fresh.end());
    beginInsertRows({}, int(m_list.size()), int(m_list.size() + fresh.size()) - 1);
    for (const int i : std::as_const(fresh)) m_list << t.at(i);
    endInsertRows();
}

void TorrentModel::knowSize(const QString& hash, qint64 bytes)
{
    if (!hash.isEmpty() && bytes > 0) m_sizes.insert(hash, bytes);
}

int TorrentModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(m_list.size()); }
int TorrentModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : ColumnCount; }

QVariant TorrentModel::data(const QModelIndex& index, int role) const
{
    const QbtTorrent* t = at(index.row());
    if (!t) return {};
    const int c = index.column();
    switch (role) {
    case Qt::DisplayRole:
        switch (c) {
        case Name: return t->name;
        case Size: return sizeOf(*t) > 0 ? core::fmt::size(sizeOf(*t)) : QStringLiteral("…");   // not known yet
        case Progress: return shareOf(*t);
        case Down: return t->dlSpeed > 0 && moves(*t) ? core::fmt::speed(double(t->dlSpeed)) : QString();
        case Up: return t->upSpeed > 0 && moves(*t) ? core::fmt::speed(double(t->upSpeed)) : QString();
        case Eta: return leftOf(*t) < 0 ? QString() : leftOf(*t) > kTooLong ? QStringLiteral("∞") : core::fmt::timeLeft(leftOf(*t));
        case State: return statusOf(*t);
        case Ratio: return QLocale::system().toString(t->ratio, 'f', 2);
        }
        break;
    case Qt::TextAlignmentRole:
        if (c == Size || c == Down || c == Up || c == Eta || c == Ratio) return int(Qt::AlignRight | Qt::AlignVCenter);
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    case Qt::ToolTipRole: return tipOf(*t, c);
    case Qt::ForegroundRole:
        if (const themes::Theme* now = themes::now(); now && c == State) return QColor(now->c(toneOf(*t)));
        break;
    case progresscell::kShareRole: return c == Progress ? QVariant(t->progress) : QVariant();
    case progresscell::kToneRole: return toneOf(*t);
    case progresscell::kNumberRole: return shareOf(*t);
    case SortRole:
        switch (c) {
        case Name: return t->name.toLower();
        case Size: return sizeOf(*t);
        case Progress: return t->progress;
        case Down: return moves(*t) ? t->dlSpeed : 0;
        case Up: return moves(*t) ? t->upSpeed : 0;
        case Eta: return leftOf(*t) < 0 ? std::numeric_limits<qint64>::max() : leftOf(*t);   // no time: last
        case State: return t->stateText();
        case Ratio: return t->ratio;
        }
        break;
    case ProgressRole: return t->progress;
    case FilterRole: return group(*t);
    }
    return {};
}

QString TorrentModel::tipOf(const QbtTorrent& t, int column) const
{
    const QString& s = t.state;
    switch (column) {
    case Name:                                             // (with what a narrow list has no columns for)
        return QStringLiteral("%1\n%2\nIn %3\n%4").arg(t.name, factsOf(t), QDir::toNativeSeparators(t.savePath),
                                                  t.isDone() ? QStringLiteral("Double-click it to open it in Staging.")
                                                  : t.isPaused() ? QStringLiteral("Double-click it to go on.") : QStringLiteral("Double-click it to pause it."));
    case Size: return sizeOf(t) > 0 ? QString() : QStringLiteral("Its size comes with its details.");
    case Eta: return leftOf(t) > kTooLong ? QStringLiteral("At this speed it would take more than 10 days.") : QString();
    case State: break;
    default: return {};
    }
    if (s == QLatin1String("error")) return QStringLiteral("It stopped because of an error. Activity says which.");
    if (s == QLatin1String("missingFiles")) return QStringLiteral("Its files were moved or deleted.");
    if (t.isPaused()) return t.isDone() ? QStringLiteral("Complete. It isn't shared while it is paused.") : QStringLiteral("Paused at %1. Resume goes on from there.").arg(shareOf(t));
    if (s.startsWith(QLatin1String("queued"))) return QStringLiteral("Its turn comes after the ones before it.");
    if (s.startsWith(QLatin1String("checking"))) return QStringLiteral("Its files on the disk are being compared with the torrent.");
    if (s == QLatin1String("metaDL") || s == QLatin1String("forcedMetaDL")) return QStringLiteral("The names and sizes of its files come from the others first.");
    if (s == QLatin1String("finishing")) return QStringLiteral("The last parts are being written to the disk.");
    if (s == QLatin1String("stalledDL")) return QStringLiteral("Nobody sends it at the moment. It goes on automatically as soon as somebody does.\n%1.").arg(peopleOf(t));
    if (t.isDone()) return QStringLiteral("Complete, and shared with others.\n%1.").arg(peopleOf(t));
    return QStringLiteral("%1.").arg(peopleOf(t));
}

QVariant TorrentModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal) return {};
    if (role == Qt::DisplayRole) {
        static const char* names[] = {"Name", "Size", "Done", "Down", "Up", "Time Left", "Status", "Ratio"};
        return QString::fromLatin1(names[section]);
    }
    if (role == Qt::TextAlignmentRole)
        return int((section == Size || section == Down || section == Up || section == Eta || section == Ratio ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    // The first click on a heading: the largest, furthest along and fastest first, the shortest time left first,
    // names and states A to Z.
    if (role == Qt::InitialSortOrderRole)
        return int(section == Size || section == Progress || section == Down || section == Up || section == Ratio ? Qt::DescendingOrder
                                                                                                                    : Qt::AscendingOrder);
    return {};
}

// ---------------------------------------------------------------------------------------------------------------

TorrentsPage::TorrentsPage(Settings& s, QWidget* parent) : Page(parent), m_s(s)
{
    m_qbt = new QbtClient(this);
    m_lt = new BuiltinTorrents(this);
    m_engine = m_s.torrentEngine == QLatin1String("builtin") ? static_cast<TorrentEngine*>(m_lt) : m_qbt;
    for (TorrentEngine* e : {static_cast<TorrentEngine*>(m_qbt), static_cast<TorrentEngine*>(m_lt)}) {
        connect(e, &TorrentEngine::message, this, [this](const QString& t) { log(t); });
        connect(e, &TorrentEngine::trouble, this, &TorrentsPage::fail);
    }
    connect(m_lt, &BuiltinTorrents::portChanged, this, [this](int port) {   // the saved port couldn't be used
        if (m_loopbackOnly) return;
        m_s.torrentPort = port;
        showPort();
        saveSettingsSoon();
        showStatus(m_lt->statusLine());
    });
    connect(m_lt, &BuiltinTorrents::networkChanged, this, [this] {
        if (m_engine != m_lt || !m_connected) return;
        QString line = m_lt->statusLine();
        if (!m_lt->externalAddress().isEmpty() && !m_lt->waitingForVpn())
            line += QStringLiteral(" Peers see %1.").arg(m_lt->externalAddress());
        showStatus(line);
        emit statusChanged();
    });
    m_cards = new Cards(s, key(), this);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    connect(m_cards, &Cards::changed, this, &TorrentsPage::saveSettingsSoon);
    connect(m_cards, &Cards::toggled, this, [this](const QString& t, bool open) { if (t == kActivity) emit activityToggled(open); });
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, &TorrentsPage::refresh);

    auto* torrents = new QWidget;                            // the first tab
    auto* v = new QVBoxLayout(torrents);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* columns = new QWidget;
    auto* h = new QHBoxLayout(columns);
    gaps::page(h);
    QWidget* left = buildLeft();
    QWidget* right = buildRight();
    h->addWidget(left, 0);
    h->addWidget(right, 1);
    v->addWidget(columns, 1);
    v->addWidget(buildBottom());
    buildMenu();
    m_stack = new QStackedWidget;
    m_stack->addWidget(torrents);
    m_cards->setup(qobject_cast<QVBoxLayout*>(m_leftScroll->widget()->layout()), m_leftScroll->widget(), m_leftScroll, {kEngine, kAdd},
                   &m_s.torrentsLeftCards, qobject_cast<QVBoxLayout*>(right->layout()), right, {kList, kSearch, kActivity},
                   &m_s.torrentsRightCards, {kList, kSearch, kActivity, kAdd});   // (Add Torrent: room to drop files on)
    setAcceptDrops(true);
    buildAutomatic();
    applyLook();
    setEngine(m_s.torrentEngine);
}

// ---------------------------------------------------------------------------------------------------------------
// The second tab: Automatic Downloads

void TorrentsPage::buildAutomatic()
{
    m_auto = new AutoDownloads(m_s, this);
    AutoDownloads::Host h;
    h.engine = [this] { return m_engine; };
    h.notReady = [this]() -> QString {
        if (!m_connected) return m_engine == m_lt ? QStringLiteral("The built-in engine isn't running.") : QStringLiteral("Packrat isn't connected to qBittorrent.");
        return m_engine == m_lt && m_lt->waitingForVpn() ? QStringLiteral("Waits for the VPN: torrents go only through it.") : QString();
    };
    h.folder = [this] { return m_s.torrentSaveTo; };
    h.refresh = [this] { refresh(); };
    h.log = [this](const QString& text, bool bad) {
        if (bad) logBad(text);
        else log(text);
    };
    h.room = [this](const QString& chosen, std::function<void(const AutoDownloads::Room&)> then) {
        const QString folder = chosen.isEmpty() ? m_defaultSave : chosen;
        const auto drive = [](const QString& path) { return path.left(2).toLower(); };
        AutoDownloads::Room room;
        for (const QbtTorrent& t : std::as_const(m_last))
            if (!t.isDone() && !t.isPaused() && drive(t.savePath) == drive(folder)) room.coming += qint64(double(qMax<qint64>(0, t.size)) * (1 - t.progress));
        const QString host = QUrl::fromUserInput(m_s.qbtUrl).host();
        if (m_engine == m_qbt && !QbtClient::isHere(m_s.qbtUrl)) {
            return m_qbt->freeSpace([then, room, host](qint64 free) mutable {   // (it tells the free space only)
                room.free = room.total = free;
                room.place = QStringLiteral("The drive of qBittorrent on %1").arg(host);
                then(room);
            });
        }
        // Beside the window: a drive that sleeps, or one in the network that is away, lets one wait.
        QThreadPool::globalInstance()->start([self = QPointer<TorrentsPage>(this), folder, room, then]() mutable {
            QString there = folder;
            while (!there.isEmpty() && !QFileInfo::exists(there) && QFileInfo(there).path() != there) there = QFileInfo(there).path();
            if (const QStorageInfo info(there); !there.isEmpty() && info.isValid() && info.isReady()) {
                room.free = info.bytesAvailable();
                room.total = info.bytesTotal();
                const QString root = QDir::toNativeSeparators(info.rootPath());
                room.place = QStringLiteral("The drive %1").arg(root.size() == 3 && root.at(1) == QLatin1Char(':') ? root.left(2) : root);
            }
            QMetaObject::invokeMethod(qApp, [self, room, then] { if (self) then(room); });
        });
    };
    m_auto->setHost(h);
    m_autoTab = new AutoTab(m_s, m_auto);
    m_stack->addWidget(m_autoTab);
    m_autoTab->addCommands(m_menu);
    connect(m_autoTab, &AutoTab::changed, this, &TorrentsPage::saveSettingsSoon);
    connect(m_autoTab, &AutoTab::told, this, [this](const QString& text, const QString& tone, const QString& action, const std::function<void()>& run) { tell(text, tone, action, run); });
    connect(m_autoTab, &AutoTab::failed, this, &TorrentsPage::fail);
    connect(m_autoTab, &AutoTab::whenReady, this, &TorrentsPage::whenReady);
    connect(m_auto, &AutoDownloads::showWanted, this, [this] {
        emit Jobs::it()->wanted(key(), QString(), QString());
        showTab(AutomaticTab);
    });
    m_tabs = new QTabBar;
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->addTab(QStringLiteral("Torrents"));
    m_tabs->addTab(QStringLiteral("Automatic Downloads"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* top = new QHBoxLayout;
    top->setContentsMargins(12, 10, 12, 0);
    top->addWidget(m_tabs);
    v->addLayout(top);
    v->addWidget(m_stack, 1);
    const auto turnTo = [this](int i) {
        m_stack->setCurrentIndex(i);
        m_autoTab->raise();                                  // (last among its siblings, seen or not: what looks through the page finds the first tab's things first)
    };
    m_tabs->setCurrentIndex(qBound(0, m_s.torrentsTab, 1));
    turnTo(m_tabs->currentIndex());
    connect(m_tabs, &QTabBar::currentChanged, this, [this, turnTo](int i) {
        turnTo(i);
        m_s.torrentsTab = i;
        saveSettingsSoon();
    });
}

void TorrentsPage::showTab(int tab) { m_tabs->setCurrentIndex(tab); }

void TorrentsPage::startAutomatic(const QString& file, JellyfinClient* jellyfin)
{
    if (!file.isEmpty()) m_auto->library()->setCheckFile(QFileInfo(file).dir().filePath(QStringLiteral("library_check.json")));
    m_auto->library()->setJellyfin(jellyfin);
    m_auto->setFile(file);
    m_auto->start();
}

void TorrentsPage::showAutomaticSample()
{
    m_auto->library()->show(autosample::library());
    m_auto->showSample(autosample::book(QDateTime::currentDateTime()));
    m_auto->start();
    if (m_s.autoRule.isEmpty()) m_autoTab->showRule(autosample::shownRule());
}

// The built-in engine writes every torrent's state before the app goes (a few seconds at most).
TorrentsPage::~TorrentsPage() { m_lt->stop(); }

QWidget* TorrentsPage::buildLeft()
{
    auto* col = new CardColumn;
    auto* lay = new CardStack(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(gaps::kCards);
    QVBoxLayout* b = nullptr;
    lay->addWidget(m_cards->make(kEngine, &b));
    const auto notWider = [b](QWidget* w) {   // in a card in the wide column, the fields don't run across the whole window
        w->setMaximumWidth(520);
        auto* h = new QHBoxLayout;
        h->addWidget(w, 1000);
        h->addStretch(1);
        b->addLayout(h);
    };
    auto* fields = new QWidget;
    m_engineForm = new QFormLayout(fields);   // both engines' fields too, so that all of them line up; the other one's are hidden
    m_engineForm->setContentsMargins(0, 0, 0, 0);
    m_engineForm->setHorizontalSpacing(10);
    m_engineForm->setVerticalSpacing(8);
    m_engineForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_engineCombo = new QComboBox;
    m_engineCombo->addItem(QStringLiteral("qBittorrent Web UI"), QStringLiteral("qbittorrent"));
    m_engineCombo->addItem(QStringLiteral("Built-In Engine"), QStringLiteral("builtin"));
    m_engineCombo->setToolTip(QStringLiteral("qBittorrent Web UI: the torrents of the qBittorrent program on this PC or another one.\n"
                                             "Built-In Engine: the app downloads torrents itself, while it runs."));
    m_engineForm->addRow(QStringLiteral("Engine"), m_engineCombo);
    notWider(fields);
    connect(m_engineCombo, &QComboBox::activated, this, [this] { setEngine(m_engineCombo->currentData().toString()); });

    // qBittorrent's Web UI
    m_url = new QLineEdit(m_s.qbtUrl);
    m_url->setPlaceholderText(QStringLiteral("http://localhost:8080"));
    m_user = new QLineEdit(m_s.qbtUser);
    m_password = new QLineEdit(secrets::load(kSecret));
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setPlaceholderText(QStringLiteral("Web UI Password"));
    m_password->setToolTip(QStringLiteral("Kept in %1.").arg(secrets::where()));
    m_engineForm->addRow(QStringLiteral("Web UI Address"), m_url);
    m_engineForm->addRow(QStringLiteral("User"), m_user);
    m_engineForm->addRow(QStringLiteral("Password"), m_password);
    m_qbtNote = new QLabel(QStringLiteral("qBittorrent shows its torrents to this app through its Web UI. In qBittorrent: "
                                           "Tools, Options, Web UI: tick Web User Interface, and set a user name and password "
                                           "(or tick Bypass Authentication for Clients on Localhost)."));
    m_qbtNote->setObjectName(QStringLiteral("muted"));
    m_qbtNote->setWordWrap(true);
    b->addWidget(m_qbtNote);

    // The built-in engine
    m_port = new QLineEdit;
    m_port->setPlaceholderText(QStringLiteral("Picked at Start"));
    m_port->setMaxLength(5);
    m_port->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]*")), m_port));
    m_port->setToolTip(QStringLiteral("The port other peers reach this PC on. Your router forwards it automatically if it allows that (UPnP). Empty: a free one is picked."));
    m_portNote = new QLabel;
    m_portNote->setWordWrap(true);
    m_downLimit = new LimitCombo(QStringLiteral("Download Limit"), m_s.torrentDownKiB);
    m_downLimit->setToolTip(QStringLiteral("The most all torrents together may download, to leave room for others on the network."));
    m_upLimit = new LimitCombo(QStringLiteral("Upload Limit"), m_s.torrentUpKiB);
    m_upLimit->setToolTip(QStringLiteral("The most all torrents together may upload."));
    m_connection = new QComboBox;
    m_connection->addItem(QStringLiteral("Any Connection"), false);
    m_connection->addItem(QStringLiteral("Only Through the VPN"), true);
    m_connection->setCurrentIndex(m_s.torrentVpnOnly ? 1 : 0);
    m_connection->setToolTip(QStringLiteral("Only Through the VPN: torrents use only the VPN's connection (ExpressVPN, WireGuard, OpenVPN...).\n"
                                            "While the VPN is off they wait, and nothing is sent. Any Connection: with or without a VPN."));
    connect(m_connection, &QComboBox::activated, this, [this] {
        m_s.torrentVpnOnly = m_connection->currentData().toBool();
        applyBuiltinOptions();
        log(m_s.torrentVpnOnly ? QStringLiteral("Torrents: only through the VPN.") : QStringLiteral("Torrents: any connection, with or without the VPN."));
    });
    m_engineForm->addRow(QStringLiteral("Connection"), m_connection);
    m_engineForm->addRow(QStringLiteral("Port"), m_port);
    m_engineForm->addRow(QString(), m_portNote);
    showPort();
    m_engineForm->addRow(QStringLiteral("Download Limit"), m_downLimit);
    m_engineForm->addRow(QStringLiteral("Upload Limit"), m_upLimit);
    m_ltNote = new QLabel(QStringLiteral("Torrents download inside this app while it runs (libtorrent %1), and carry on where they "
                                             "stopped when it starts again. Windows may ask once whether to let the app through its firewall.")
                                  .arg(BuiltinTorrents::libraryVersion()));
    m_ltNote->setObjectName(QStringLiteral("muted"));
    m_ltNote->setWordWrap(true);
    b->addWidget(m_ltNote);
    connect(m_port, &QLineEdit::editingFinished, this, &TorrentsPage::portTyped);
    connect(m_port, &QLineEdit::textEdited, this, [this] { m_engineForm->setRowVisible(m_portNote, false); });   // it was about what stood there before
    for (LimitCombo* limit : {m_downLimit, m_upLimit})
        connect(limit, &LimitCombo::picked, this, [this, limit] {
            const int before = limit == m_downLimit ? m_s.torrentDownKiB : m_s.torrentUpKiB;
            applyBuiltinOptions();
            if (limit->value() == before) return;
            const QString what = limit == m_downLimit ? QStringLiteral("Torrents download") : QStringLiteral("Torrents upload");
            log(limit->value() > 0 ? QStringLiteral("%1 at %2 at most.").arg(what, limit->currentText()) : QStringLiteral("%1 without a limit.").arg(what));
        });

    m_connectBtn = new QPushButton(QStringLiteral("Connect"));
    m_connectBtn->setObjectName(QStringLiteral("primary"));
    notWider(m_connectBtn);
    m_status = new QLabel(QStringLiteral("Not connected."));
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    b->addWidget(m_status);
    connect(&m_start, &QuietStart::ended, this, &TorrentsPage::qbtStarted);
    connect(m_connectBtn, &QPushButton::clicked, this, [this] {
        if (m_start.isWaiting()) m_start.stopWaiting();
        else if (m_connected) disconnectEngine();
        else connectEngine();
    });

    lay->addWidget(m_cards->make(kAdd, &b));
    m_link = new QLineEdit;
    m_link->setPlaceholderText(QStringLiteral("Paste a Magnet Link"));
    m_link->setClearButtonEnabled(true);
    m_link->setToolTip(QStringLiteral("A magnet link, or the address of a .torrent file."));
    auto* addBtn = new QPushButton(QStringLiteral("Add"));
    auto* r = new QHBoxLayout;
    r->setSpacing(8);
    r->addWidget(m_link, 1);
    r->addWidget(addBtn);
    b->addLayout(r);
    m_linkNote = new QLabel;
    m_linkNote->setWordWrap(true);
    m_linkNote->setTextFormat(Qt::PlainText);
    m_linkNote->hide();
    b->addWidget(m_linkNote);
    m_saveTo = new PathCombo(12);
    m_saveTo->setToolTip(QStringLiteral("Where the torrent is saved. qBittorrent's own folders are listed."));
    m_saveTo->addItem(QStringLiteral("Default Folder"), QString());
    for (const QString& f : StagingPage::qbittorrentFolders()) m_saveTo->addItem(QDir::toNativeSeparators(f), f);
    if (!m_s.torrentSaveTo.isEmpty()) {
        if (m_saveTo->findData(m_s.torrentSaveTo) < 0) m_saveTo->addItem(QDir::toNativeSeparators(m_s.torrentSaveTo), m_s.torrentSaveTo);
        m_saveTo->setCurrentIndex(m_saveTo->findData(m_s.torrentSaveTo));
    }
    auto* chooseBtn = new QPushButton(QStringLiteral("Choose…"));
    chooseBtn->setToolTip(QStringLiteral("Saves to another folder."));
    auto* folderBox = new QWidget;   // across the card, as the other pages' folders
    auto* fv = new QVBoxLayout(folderBox);
    fv->setContentsMargins(0, 0, 0, 0);
    fv->setSpacing(6);
    auto* saveLabel = new QLabel(QStringLiteral("Save To"));
    saveLabel->setBuddy(m_saveTo);
    fv->addWidget(saveLabel);
    auto* saveRow = new QHBoxLayout;
    saveRow->setSpacing(8);
    saveRow->addWidget(m_saveTo, 1);
    saveRow->addWidget(chooseBtn);
    fv->addLayout(saveRow);
    b->addWidget(folderBox);
    // The rest of the column: where .torrent files are dropped.
    m_drop = new DropZone;
    auto* dv = new QVBoxLayout(m_drop);
    dv->setContentsMargins(12, 12, 12, 12);
    dv->setSpacing(8);
    auto* dropText = new QLabel(QStringLiteral("Drop .torrent Files Here"));
    dropText->setObjectName(QStringLiteral("muted"));
    dropText->setAlignment(Qt::AlignCenter);
    dropText->setWordWrap(true);
    auto* fileBtn = new QPushButton(QStringLiteral("Add .torrent File…"));
    dv->addStretch(1);
    dv->addWidget(dropText);
    dv->addWidget(fileBtn, 0, Qt::AlignHCenter);
    dv->addStretch(1);
    m_drop->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    b->addSpacing(4);
    b->addWidget(m_drop, 1);
    connect(chooseBtn, &QPushButton::clicked, this, &TorrentsPage::chooseSaveFolder);
    connect(m_saveTo, &QComboBox::activated, this, [this] {
        m_s.torrentSaveTo = m_saveTo->currentData().toString();
        saveSettingsSoon();
    });
    connect(addBtn, &QPushButton::clicked, this, &TorrentsPage::addLink);
    connect(m_link, &QLineEdit::returnPressed, this, &TorrentsPage::addLink);
    connect(m_link, &QLineEdit::textChanged, m_linkNote, &QWidget::hide);   // it was about what stood there before
    connect(fileBtn, &QPushButton::clicked, this, &TorrentsPage::addFile);
    lay->addStretch(1);

    m_leftScroll = new ScrollArea;
    m_leftScroll->setWidget(col);
    m_leftScroll->setWidgetResizable(true);
    m_leftScroll->setFrameShape(QFrame::NoFrame);
    m_leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_leftScroll->setFixedWidth(360);
    return m_leftScroll;
}

QWidget* TorrentsPage::buildRight()
{
    auto* col = new CardColumn;
    auto* lay = new CardStack(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(gaps::kCards);
    QVBoxLayout* b = nullptr;
    lay->addWidget(m_cards->make(kList, &b), 4);
    auto* bar = new WrapRow;
    m_filterCombo = new QComboBox;
    m_filterCombo->addItem(QStringLiteral("Show: All"), QStringLiteral("all"));
    m_filterCombo->addItem(QStringLiteral("Show: Downloading"), QStringLiteral("downloading"));
    m_filterCombo->addItem(QStringLiteral("Show: Finished"), QStringLiteral("done"));
    m_filterCombo->addItem(QStringLiteral("Show: Paused"), QStringLiteral("paused"));
    m_filterCombo->setCurrentIndex(qMax(0, m_filterCombo->findData(m_s.torrentsShow)));
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("Search Torrents"));
    m_search->setClearButtonEnabled(true);
    bar->addWidget(m_filterCombo);
    bar->addWidget(m_search);
    b->addLayout(bar);
    m_model = new TorrentModel(this);
    auto* filter = new TorrentFilter(this);
    m_filter = filter;
    m_filter->setSourceModel(m_model);
    m_filter->setSortRole(TorrentModel::SortRole);
    filter->show = m_filterCombo->currentData().toString();
    m_table = new ListTable;
    m_table->setModel(m_filter);
    m_table->setItemDelegateForColumn(TorrentModel::Progress, new progresscell::Delegate(m_table));
    m_table->setTextElideMode(Qt::ElideMiddle);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->setMinimumHeight(170);
    // Every column can be dragged and moved; Name takes what's left of the width until its own edge is dragged.
    // The list updates every 2 s, but sorts again only while the pointer is off it (rows never move under it).
    m_table->setColumns({QStringLiteral("torrents"), {0, 80, 130, 85, 85, 100, 120, 55}, TorrentModel::Name, 240, 50, TorrentModel::Name, Qt::AscendingOrder, {},
                         {TorrentModel::Ratio, TorrentModel::Up, TorrentModel::Size, TorrentModel::Down, TorrentModel::Eta},
                         {{TorrentModel::Eta, QStringLiteral("~23 h 59 min")}, {TorrentModel::State, QStringLiteral("✓ Seeding (Idle)")}}},
                        &m_s.torrentsTableState, &m_s.tablesKeepWidths);
    connect(m_table, &ListTable::columnsChanged, this, &TorrentsPage::saveSettingsSoon);
    b->addWidget(m_table, 1);
    m_notice = new Notice;
    m_notice->setMinimumHeight(m_table->minimumHeight());   // as high as the list: the cards below stay where they are
    m_notice->hide();
    b->addWidget(m_notice, 1);
    m_emptyText = new pagetable::EmptyText(m_table);
    m_summary = new SteadyLines;   // its line is always there: nothing moves when the first torrent comes
    m_summary->setObjectName(QStringLiteral("muted"));
    m_summary->setParts({kNoList}, {});
    b->addWidget(m_summary);
    connect(m_table, &QAbstractItemView::doubleClicked, this, &TorrentsPage::mainThing);
    m_table->installEventFilter(this);
    connect(m_filterCombo, &QComboBox::currentIndexChanged, this, [this, filter] {
        filter->show = m_filterCombo->currentData().toString();
        filter->refilter();
        m_s.torrentsShow = filter->show;
        saveSettingsSoon();
        updateEmptyText();
    });
    connect(m_search, &QLineEdit::textChanged, this, [this, filter](const QString& t) {
        filter->text = t.trimmed();
        filter->refilter();
        updateEmptyText();
    });
    // Rows filtered in or out (also when the list sorts and filters again after an update): the empty text follows.
    connect(m_filter, &QAbstractItemModel::layoutChanged, this, [this] { updateEmptyText(); });
    connect(m_filter, &QAbstractItemModel::modelReset, this, [this] { updateEmptyText(); });
    connect(m_filter, &QAbstractItemModel::rowsInserted, this, [this] { updateEmptyText(); });
    connect(m_filter, &QAbstractItemModel::rowsRemoved, this, [this] { updateEmptyText(); });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, &TorrentsPage::updateButtons);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex at = m_table->indexAt(pos);
        if (at.isValid() && !m_table->selectionModel()->isRowSelected(at.row(), {}))
            m_table->selectionModel()->select(at, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        if (selectedHashes().isEmpty()) return;
        QMenu m(this);
        m.setToolTipsVisible(true);
        const QString off = m_engine == m_lt ? QStringLiteral("Start the engine first.") : QStringLiteral("Connect to qBittorrent first.");
        menus::setAvailable(m.addAction(QStringLiteral("Pause"), this, [this] { act(QStringLiteral("pause")); }), m_pauseBtn->isEnabled(),
                            m_connected ? QStringLiteral("Already paused.") : off);
        menus::setAvailable(m.addAction(QStringLiteral("Resume"), this, [this] { act(QStringLiteral("resume")); }), m_resumeBtn->isEnabled(),
                            m_connected ? QStringLiteral("Not paused.") : off);
        m.addSeparator();
        menus::setAvailable(m.addAction(QStringLiteral("Open in Staging"), this, [this] { m_stagingBtn->click(); }), m_stagingBtn->isEnabled(),
                            m_connected ? QStringLiteral("Choose one torrent only.") : off);
        const QList<QbtTorrent> these = selectedTorrents();
        const QString place = these.size() == 1 ? these.first().contentPath : QString();
        menus::setAvailable(m.addAction(QStringLiteral("Show in Folder"), this, [place] { showInFolder(place); }), !place.isEmpty() && QFileInfo::exists(place),
                            these.size() > 1 ? QStringLiteral("Choose one torrent only.") : QStringLiteral("Its files aren't on this PC now."));
        m.addAction(these.size() > 1 ? QStringLiteral("Copy Magnet Links") : QStringLiteral("Copy Magnet Link"), this, [these] {
            QStringList l;
            for (const QbtTorrent& t : these) l << QStringLiteral("magnet:?xt=urn:btih:%1&dn=%2").arg(t.hash, QString::fromLatin1(QUrl::toPercentEncoding(t.name)));
            QGuiApplication::clipboard()->setText(l.join(QLatin1Char('\n')));
        });
        m.addSeparator();
        // The Tools menu's own Remove… (its Delete key shown, and changeable with a right-click).
        m.addAction(m_removeAct);
        menus::setAvailable(m_removeAct, m_removeBtn->isEnabled(), off);
        menus::giveIcons(&m);
        m.exec(m_table->viewport()->mapToGlobal(pos));
        menus::setAvailable(m_removeAct, true, QString());
    });

    lay->addWidget(m_cards->make(kSearch, &b), 3);
    buildSearch(b);

    lay->addWidget(m_cards->make(kActivity, &b), 1);
    m_log = new ActivityLog;
    m_log->setMinimumHeight(60);
    b->addWidget(m_log, 1);
    lay->addStretch(0);
    return col;
}

// ---------------------------------------------------------------------------------------------------------------
// Search (qBittorrent's search plugins)

void SearchModel::clear()
{
    beginResetModel();
    m_list.clear();
    endResetModel();
}

void SearchModel::add(const QList<core::search::Result>& r)
{
    if (r.isEmpty()) return;
    beginInsertRows({}, int(m_list.size()), int(m_list.size() + r.size() - 1));
    m_list += r;
    endInsertRows();
}

int SearchModel::sites() const
{
    QSet<QString> s;
    for (const core::search::Result& r : m_list) s << r.site;
    return int(s.size());
}

int SearchModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(m_list.size()); }
int SearchModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : ColumnCount; }

QVariant SearchModel::data(const QModelIndex& index, int role) const
{
    const core::search::Result* r = at(index.row());
    if (!r) return {};
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case Name: return r->name;
        case Size: return r->bytes >= 0 ? core::fmt::size(r->bytes) : QString();
        case Seeds: return r->seeds >= 0 ? QLocale::system().toString(r->seeds) : QString();
        case Leech: return r->leech >= 0 ? QLocale::system().toString(r->leech) : QString();
        case Site: return core::search::siteName(r->site);
        case Published: return r->published.isValid() ? QLocale::system().toString(r->published.date(), QLocale::ShortFormat) : QString();
        }
    }
    if (role == Qt::ToolTipRole && index.column() == Name) return r->name;
    if (role == Qt::TextAlignmentRole)
        return int((index.column() == Size || index.column() == Seeds || index.column() == Leech ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    if (role == SortRole) {
        switch (index.column()) {
        case Name: return r->name.toLower();
        case Size: return r->bytes;
        case Seeds: return r->seeds;
        case Leech: return r->leech;
        case Site: return core::search::siteName(r->site);
        case Published: return r->published;
        }
    }
    return {};
}

QVariant SearchModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal) return {};
    if (role == Qt::DisplayRole) {
        switch (section) {
        case Name: return QStringLiteral("Name");
        case Size: return QStringLiteral("Size");
        case Seeds: return QStringLiteral("Seeds");
        case Leech: return QStringLiteral("Leechers");
        case Site: return QStringLiteral("Site");
        case Published: return QStringLiteral("Published");
        }
    }
    if (role == Qt::TextAlignmentRole)
        return int((section == Size || section == Seeds || section == Leech ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    // The first click: the most seeded, largest and newest first; names and sites A to Z.
    if (role == Qt::InitialSortOrderRole) return int(section == Name || section == Site ? Qt::AscendingOrder : Qt::DescendingOrder);
    return {};
}

void TorrentsPage::buildSearch(QVBoxLayout* b)
{
    m_searcher = new TorrentSearcher(this);
    auto* bar = new WrapRow;
    m_query = new QLineEdit;
    m_query->setPlaceholderText(QStringLiteral("Search Torrent Sites"));
    m_query->setClearButtonEnabled(true);
    m_query->setMinimumWidth(150);
    m_query->setToolTip(QStringLiteral("Searches with qBittorrent's search plugins (through qBittorrent when it's connected, "
                                       "otherwise here with Python). Enter starts it."));
    m_searchBtn = new QPushButton(QStringLiteral("Search"));
    auto* ask = new QWidget;   // the field and its button stay side by side, whatever goes on in a second line
    auto* ah = new QHBoxLayout(ask);
    ah->setContentsMargins(0, 0, 0, 0);
    ah->setSpacing(8);
    ah->addWidget(m_query, 1);
    ah->addWidget(m_searchBtn);
    ask->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_category = new QComboBox;
    for (const QString& c : core::search::categories()) m_category->addItem(core::search::categoryName(c), c);
    m_category->setToolTip(QStringLiteral("What kind of torrents are searched for."));
    m_plugin = new PathCombo(13);   // one width, whatever the plugins are called
    m_plugin->addItem(QStringLiteral("All Plugins"), QStringLiteral("all"));
    m_plugin->setToolTip(QStringLiteral("The search plugins: add or update them in qBittorrent (Search tab, Search plugins…)."));
    auto* where = new QWidget;   // (never one of them alone in a second line)
    auto* wh = new QHBoxLayout(where);
    wh->setContentsMargins(0, 0, 0, 0);
    wh->setSpacing(8);
    wh->addWidget(m_category);
    wh->addWidget(m_plugin);
    where->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    bar->addWidget(ask);
    bar->addWidget(where);
    b->addLayout(bar);
    m_searchModel = new SearchModel(this);
    m_searchSort = new ThenByName(this);
    m_searchSort->setSourceModel(m_searchModel);
    m_searchSort->setSortRole(SearchModel::SortRole);
    m_results = new ListTable;
    m_results->setModel(m_searchSort);
    m_results->setTextElideMode(Qt::ElideMiddle);
    m_results->setContextMenuPolicy(Qt::CustomContextMenu);
    m_results->setMinimumHeight(140);
    m_results->setColumns({QStringLiteral("torrent_search"), {0, 85, 80, 95, 140, 100}, SearchModel::Name, 240, 50, SearchModel::Seeds,
                           Qt::DescendingOrder, {0, 0, 0, 0, 100, 0},
                           {SearchModel::Published, SearchModel::Leech, SearchModel::Site, SearchModel::Size}},
                          &m_s.torrentSearchTableState, &m_s.tablesKeepWidths);
    connect(m_results, &ListTable::columnsChanged, this, &TorrentsPage::saveSettingsSoon);
    b->addWidget(m_results, 1);
    m_noResults = new pagetable::EmptyText(m_results);
    m_searchNote = new SteadyLines;
    m_searchNote->setObjectName(QStringLiteral("muted"));
    b->addWidget(m_searchNote);
    updateSearchText();

    connect(m_query, &QLineEdit::returnPressed, this, [this] { search(m_query->text()); });
    connect(m_searchBtn, &QPushButton::clicked, this, [this] {
        if (m_searcher->running()) stopSearch();
        else search(m_query->text());
    });
    connect(m_query, &QLineEdit::textEdited, this, [this] { if (m_searchNote->property("tone").toString() == QLatin1String("err")) updateSearchText(); });
    connect(m_searcher, &TorrentSearcher::found, this, [this](const QList<core::search::Result>& r) {
        m_searchModel->add(r);
        updateSearchText();
    });
    connect(m_searcher, &TorrentSearcher::finished, this, [this](int total, const QString& problem) {
        m_searchBtn->setText(QStringLiteral("Search"));
        m_searchProblem = problem;
        if (!problem.isEmpty()) logBad(QStringLiteral("The search for “%1” didn't work. %2").arg(m_searched, problem));
        else if (m_searcher->end() == TorrentSearcher::End::Stopped) log(QStringLiteral("The search for “%1” was stopped.").arg(m_searched));
        else log(QStringLiteral("The search for “%1” found %2.").arg(m_searched, total == 0 ? QStringLiteral("nothing") : core::fmt::countOf(total, QStringLiteral("result"), QStringLiteral("results"))));
        updateSearchText();
        m_results->resortNow();
        emit searchFinished(total);
    });
    connect(m_results, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) { addSearchResult(m_searchSort->mapToSource(i).row()); });
    m_results->installEventFilter(this);
    connect(m_results, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex at = m_results->indexAt(pos);
        if (!at.isValid()) return;
        const int row = m_searchSort->mapToSource(at).row();
        const core::search::Result* r = m_searchModel->at(row);
        if (!r) return;
        QMenu m(this);
        m.setToolTipsVisible(true);
        m.addAction(QStringLiteral("Download"), this, [this, row] { addSearchResult(row); });
        m.addSeparator();
        const QString link = r->link, page = r->page;
        m.addAction(QStringLiteral("Copy Link"), this, [this, link] {
            QApplication::clipboard()->setText(link);
            tell(QStringLiteral("Copied the link."), QStringLiteral("ok"));
        });
        menus::setAvailable(m.addAction(QStringLiteral("Open Its Page"), this, [page] { QDesktopServices::openUrl(QUrl(page)); }), !page.isEmpty(),
                            QStringLiteral("The site gave no page for it."));
        menus::giveIcons(&m);
        m.exec(m_results->viewport()->mapToGlobal(pos));
    });
}

void TorrentsPage::fillPlugins()
{
    m_pluginsAsked = true;
    m_searcher->setQbt(m_engine == m_qbt && m_connected ? m_qbt : nullptr);
    QPointer<TorrentsPage> self(this);
    m_searcher->plugins([self](const QList<core::search::Plugin>& list, const QString& error) {
        if (!self) return;
        const QString keep = self->m_plugin->currentData().toString();
        self->m_plugin->clear();
        self->m_plugin->addItem(QStringLiteral("All Plugins"), QStringLiteral("all"));
        for (const core::search::Plugin& p : list)
            if (p.enabled) self->m_plugin->addItem(p.fullName, p.name);
        self->m_plugin->setCurrentIndex(qMax(0, self->m_plugin->findData(keep)));
        if (self->m_searched.isEmpty() || !error.isEmpty()) self->m_searchProblem = error;
        self->updateSearchText();
    });
}

// The line under the results, and what an empty list says in its middle.
void TorrentsPage::updateSearchText()
{
    const int n = m_searchModel->rowCount();
    const auto end = m_searcher->end();
    const QString found = QStringLiteral("%1 from %2").arg(core::fmt::countOf(n, QStringLiteral("result"), QStringLiteral("results")),
                                                           core::fmt::countOf(m_searchModel->sites(), QStringLiteral("site"), QStringLiteral("sites")));
    QString middle, line;
    if (m_searcher->running()) {
        middle = QStringLiteral("Searching for “%1”…").arg(m_searched);
        line = n > 0 ? found + QStringLiteral(" so far…") : m_searcher->viaQbt() ? QStringLiteral("qBittorrent asks its sites…") : QStringLiteral("The search plugins ask their sites…");
    } else if (n > 0) {
        line = (end == TorrentSearcher::End::Stopped ? QStringLiteral("Stopped: ") : end == TorrentSearcher::End::TooLong ? QStringLiteral("Stopped after two minutes: ") : QString())
               + found + QStringLiteral(". Double-click one (or press Enter) to download it.");
    } else if (!m_searchProblem.isEmpty()) {
        // What a plugin itself said is for Activity: it's Python's.
        middle = m_searchProblem.startsWith(QLatin1String("The search plugins had")) ? QStringLiteral("Nothing Found for “%1”\nThe search plugins had a problem. Activity says which.").arg(m_searched)
                                                                                     : m_searchProblem;
    } else if (m_searched.isEmpty()) {
        middle = QStringLiteral("No Search Yet\nType a name above and press Enter. A double-click on a result downloads it.");
    } else if (end == TorrentSearcher::End::Stopped) {
        middle = QStringLiteral("Stopped Before Anything Was Found");
    } else {
        middle = QStringLiteral("Nothing Found for “%1”\nTry fewer words, another category or another plugin.").arg(m_searched);
    }
    m_noResults->show(middle, n == 0);
    say(m_searchNote, line.isEmpty() ? QStringLiteral("No results yet") : line, {}, true);
}

void TorrentsPage::search(const QString& query)
{
    const QString words = query.simplified();
    if (words.isEmpty()) {
        say(m_searchNote, QStringLiteral("Type what to search for first."), QStringLiteral("err"));
        m_query->setFocus();
        return;
    }
    if (m_searcher->running()) m_searcher->stop();
    m_searcher->setQbt(m_engine == m_qbt && m_connected ? m_qbt : nullptr);
    m_searchModel->clear();
    m_searched = words;
    m_searchProblem.clear();
    m_searchBtn->setText(QStringLiteral("Stop"));
    log(QStringLiteral("Searching for “%1” (%2, %3)…").arg(words, m_category->currentText(), m_plugin->currentText()));
    m_searcher->start(words, m_category->currentData().toString(), m_plugin->currentData().toString());
    updateSearchText();   // (a search that can't start has ended already)
}

void TorrentsPage::fillSearch(const QString& words)
{
    showTab(ListTab);
    m_query->setText(words);
    m_query->setFocus();
    m_query->end(false);
    if (!m_searcher->running()) updateSearchText();       // (nothing in red from an earlier search)
}

void TorrentsPage::stopSearch() { m_searcher->stop(); }

void TorrentsPage::showSearchSampleForScreenshot()
{
    // Public-domain and open films, as a search would list them (the numbers are made up).
    m_query->setText(QStringLiteral("night of the living dead 1968"));
    m_category->setCurrentIndex(m_category->findData(QStringLiteral("movies")));
    QList<core::search::Result> r;
    auto add = [&](const QString& name, qint64 mb, int seeds, int leech, const QString& site, int year, int month) {
        core::search::Result x;
        x.name = name;
        x.bytes = mb * 1024 * 1024;
        x.seeds = seeds;
        x.leech = leech;
        x.site = site;
        x.link = QStringLiteral("magnet:?xt=urn:btih:sample");
        x.published = QDateTime(QDate(year, month, 12), QTime(12, 0));
        r << x;
    };
    add(QStringLiteral("Night of the Living Dead (1968) 1080p Remastered"), 1536, 189, 12, QStringLiteral("https://torrents-csv.com"), 2023, 10);
    add(QStringLiteral("Night of the Living Dead 1968 720p BluRay"), 1638, 26, 3, QStringLiteral("https://www.limetorrents.lol"), 2021, 4);
    add(QStringLiteral("Night of the Living Dead (1968) Public Domain"), 790, 32, 1, QStringLiteral("https://solidtorrents.to"), 2019, 8);
    add(QStringLiteral("Night of the Living Dead (1968) Criterion 1080p"), 5939, 27, 4, QStringLiteral("https://torrents-csv.com"), 2024, 2);
    add(QStringLiteral("Night of the Living Dead 1968 Colorized"), 1126, 9, 0, QStringLiteral("https://www.torlock.com"), 2018, 11);
    m_searchModel->clear();
    m_searchModel->add(r);
    m_results->resortNow();
    m_searched = m_query->text();
    updateSearchText();
}

void TorrentsPage::addSearchResult(int row)
{
    if (!m_searchModel->at(row)) return;
    const core::search::Result r = *m_searchModel->at(row);
    whenReady(r.name, [this, r] {
        const core::search::Magnet m = core::search::parseMagnet(r.link);
        if (has(m.hash)) {
            selectTorrent(m.hash);
            tell(QStringLiteral("“%1” is already in the list.").arg(r.name));
            return;
        }
        m_model->knowSize(m.hash, r.bytes);
        m_engine->addSearchResult(r, m_saveTo->currentData().toString(), [this, name = r.name](bool ok, const QString& said) { added(name, ok, said); });
    });
}

// The answer to a link, a file and a search result, in the same words for all three.
void TorrentsPage::added(const QString& name, bool ok, const QString& said)
{
    const QString what = name.isEmpty() ? QStringLiteral("The torrent") : QStringLiteral("“%1”").arg(name);
    if (ok) {
        const QString t = QStringLiteral("Added %1. %2").arg(name.isEmpty() ? QStringLiteral("the torrent") : what, said).trimmed();
        log(t);
        ++m_togetherOk;
        if (m_together < 2) tell(t, QStringLiteral("ok"));
    } else if (said == TorrentEngine::hasItAlready()) {
        log(QStringLiteral("%1 is already in the list.").arg(what));
        tell(QStringLiteral("%1 is already in the list.").arg(what));
    } else {
        fail(QStringLiteral("%1 wasn't added. %2").arg(what, said));
    }
    // Several dropped together have one message.
    if (m_together > 0 && --m_together == 0 && (m_togetherOk > 1 || (m_togetherOk > 0 && m_togetherOthers > 0))) {
        const QString left = m_togetherOthers == 1 ? QStringLiteral(" 1 file isn't a torrent and was left out.") : m_togetherOthers > 1 ? QStringLiteral(" %1 files aren't torrents and were left out.").arg(core::fmt::count(m_togetherOthers)) : QString();
        tell(QStringLiteral("%1 added.").arg(core::fmt::countOf(m_togetherOk, QStringLiteral("torrent"), QStringLiteral("torrents"))) + left, QStringLiteral("ok"));
    }
    refresh();
}

// The engine is stopped, or qBittorrent isn't connected: a question instead of a line somewhere, and what was asked for goes
// on by itself once it runs.
void TorrentsPage::whenReady(const QString& what, std::function<void()> then)
{
    if (m_connected) {
        then();
        return;
    }
    const bool builtin = m_engine == m_lt;
    if (!m_connecting && !m_start.isWaiting()
        && !asks::sure(this, {builtin ? QStringLiteral("Start the built-in engine?") : QStringLiteral("Connect to qBittorrent?"),
                              QStringLiteral("%1 is added as soon as it %2.").arg(what.isEmpty() ? QStringLiteral("The torrent") : QStringLiteral("“%1”").arg(what),
                                                                                  builtin ? QStringLiteral("runs") : QStringLiteral("is connected")),
                              builtin ? QStringLiteral("Start Engine") : QStringLiteral("Connect"), false, QStringLiteral("Torrents")}))
        return;
    m_afterConnect << std::move(then);
    if (!m_connecting && !m_start.isWaiting()) connectEngine();
}

bool TorrentsPage::has(const QString& hash) const
{
    return !hash.isEmpty() && std::any_of(m_last.begin(), m_last.end(), [&](const QbtTorrent& t) { return t.hash == hash; });
}

void TorrentsPage::selectTorrent(const QString& hash)
{
    for (int r = 0; r < m_model->rowCount(); ++r) {
        if (m_model->at(r)->hash != hash) continue;
        const QModelIndex i = m_filter->mapFromSource(m_model->index(r, 0));
        if (!i.isValid()) return;
        m_table->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        m_table->scrollTo(i);
    }
}

// What a double-click or Enter does: a complete one goes on to Staging, one under way pauses or goes on.
void TorrentsPage::mainThing()
{
    const QList<QbtTorrent> sel = selectedTorrents();
    if (sel.size() != 1 || !m_connected) return;
    if (sel.first().isDone()) m_stagingBtn->click();
    else act(sel.first().isPaused() ? QStringLiteral("resume") : QStringLiteral("pause"));
}

QWidget* TorrentsPage::buildBottom()
{
    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(10);
    m_stagingBtn = new QPushButton(QStringLiteral("Open in Staging"));
    m_stagingBtn->setToolTip(QStringLiteral("Shows the chosen torrent's folder on the Staging page, to name it for Jellyfin."));
    h->addWidget(m_stagingBtn);
    h->addStretch();
    m_pauseBtn = new QPushButton(QStringLiteral("Pause"));
    m_resumeBtn = new QPushButton(QStringLiteral("Resume"));
    m_removeBtn = new QPushButton(QStringLiteral("Remove…"));
    h->addWidget(m_pauseBtn);
    h->addWidget(m_resumeBtn);
    h->addWidget(m_removeBtn);
    connect(m_pauseBtn, &QPushButton::clicked, this, [this] { act(QStringLiteral("pause")); });
    connect(m_resumeBtn, &QPushButton::clicked, this, [this] { act(QStringLiteral("resume")); });
    connect(m_removeBtn, &QPushButton::clicked, this, &TorrentsPage::removeSelected);
    connect(m_stagingBtn, &QPushButton::clicked, this, [this] {
        const QList<QbtTorrent> sel = selectedTorrents();
        if (!sel.isEmpty()) emit openInStaging(sel.first().savePath, sel.first().contentPath);
    });
    return bar;
}

void TorrentsPage::buildMenu()
{
    m_menu = new QMenu(QStringLiteral("&Torrents"), this);
    m_menu->addAction(QStringLiteral("&Connect"), this, [this] { m_connectBtn->click(); });   // its text follows the button's
    m_menu->addAction(QStringLiteral("&Refresh"), this, &TorrentsPage::refresh)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&Pause"), this, [this] { act(QStringLiteral("pause")); });
    m_menu->addAction(QStringLiteral("R&esume"), this, [this] { act(QStringLiteral("resume")); });
    m_removeAct = m_menu->addAction(QStringLiteral("Re&move…"), this, &TorrentsPage::removeSelected);
    // Delete removes the chosen torrents while the list has the focus.
    m_removeAct->setShortcut(QKeySequence(Qt::Key_Delete));
    m_removeAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_table->addAction(m_removeAct);
    m_menu->addAction(QStringLiteral("Open in &Staging"), this, [this] { m_stagingBtn->click(); });
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("Add .torrent &File…"), this, &TorrentsPage::addFile);
    // Greyed-out commands say why (hovered); they work again when the menu closes.
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        const QString off = m_engine == m_lt ? QStringLiteral("Start the engine first.") : QStringLiteral("Connect to qBittorrent first.");
        a.at(0)->setText(QLatin1Char('&') + m_connectBtn->text());
        menus::setAvailable(a.at(0), !m_connecting, m_engine == m_lt ? QStringLiteral("The engine is starting.") : QStringLiteral("Connecting now."));
        menus::setAvailable(a.at(1), m_connected, off);
        const QList<QbtTorrent> sel = selectedTorrents();
        const QString none = QStringLiteral("Choose torrents in the list first.");
        menus::setAvailable(a.at(3), m_pauseBtn->isEnabled(), !m_connected ? off : sel.isEmpty() ? none : QStringLiteral("Already paused."));
        menus::setAvailable(a.at(4), m_resumeBtn->isEnabled(), !m_connected ? off : sel.isEmpty() ? none : QStringLiteral("Not paused."));
        menus::setAvailable(m_removeAct, m_removeBtn->isEnabled(), !m_connected ? off : none);
        menus::setAvailable(a.at(6), m_stagingBtn->isEnabled(), !m_connected ? off : QStringLiteral("Choose one torrent first."));
    });
}

void TorrentsPage::unitsChanged()
{
    Page::unitsChanged();
    for (LimitCombo* limit : {m_downLimit, m_upLimit}) limit->unitsChanged();
    m_autoTab->unitsChanged();
    refresh();   // the totals line too (only while connected)
}

QString TorrentsPage::engineKey() const { return m_engine == m_lt ? QStringLiteral("builtin") : QStringLiteral("qbittorrent"); }

QString TorrentsPage::who() const { return m_engine == m_lt ? QStringLiteral("The built-in engine") : QStringLiteral("qBittorrent"); }

void TorrentsPage::setEngine(const QString& key)
{
    TorrentEngine* want = key == QLatin1String("builtin") ? static_cast<TorrentEngine*>(m_lt) : m_qbt;
    if (want != m_engine) {
        m_start.stopWaiting();
        if (m_connected || m_connecting) disconnectEngine();
        m_engine = want;
        m_away = Away::No;
        m_afterConnect.clear();
        log(QStringLiteral("Engine: %1.").arg(want == m_lt ? QStringLiteral("the built-in one") : QStringLiteral("qBittorrent's Web UI")));
    }
    if (m_s.torrentEngine != engineKey()) {
        m_s.torrentEngine = engineKey();
        saveSettingsSoon();
    }
    m_engineCombo->setCurrentIndex(m_engineCombo->findData(engineKey()));
    for (QWidget* field : std::initializer_list<QWidget*>{m_url, m_user, m_password}) m_engineForm->setRowVisible(field, m_engine == m_qbt);
    for (QWidget* field : std::initializer_list<QWidget*>{m_connection, m_port, m_downLimit, m_upLimit}) m_engineForm->setRowVisible(field, m_engine == m_lt);
    m_engineForm->setRowVisible(m_portNote, m_engine == m_lt && !m_portNote->text().isEmpty());
    m_qbtNote->setVisible(m_engine == m_qbt);
    m_ltNote->setVisible(m_engine == m_lt);
    if (m_pluginsAsked && m_searcher->viaQbt() != (m_engine == m_qbt && m_connected)) fillPlugins();
    if (!m_connected && !m_connecting) showStatus(m_engine == m_lt ? QStringLiteral("Stopped.") : QStringLiteral("Not connected."));
    updateButtons();
}

void TorrentsPage::startIfChosen()
{
    m_byItself = true;
    connectEngine();
}

void TorrentsPage::showStatus(const QString& text, bool bad) { say(m_status, text, bad ? QStringLiteral("err") : QString()); }

void TorrentsPage::logBad(const QString& text) { m_log->add(text, QStringLiteral("err")); }

void TorrentsPage::showPort()
{
    m_port->setText(m_s.torrentPort > 0 ? QString::number(m_s.torrentPort) : QString());
    m_portNote->clear();
    m_engineForm->setRowVisible(m_portNote, false);
}

void TorrentsPage::portTyped()
{
    const int port = m_port->text().toInt();
    const bool fine = m_port->text().isEmpty() || (port >= 1024 && port <= 65535);
    say(m_portNote, fine ? QString() : QStringLiteral("A port is a number from 1024 to 65535."), QStringLiteral("err"));
    m_engineForm->setRowVisible(m_portNote, !fine);
    if (!fine || port == m_s.torrentPort) return;
    const bool runs = m_connected && m_engine == m_lt;
    m_s.torrentPort = port > 0 || !runs || m_loopbackOnly ? port : BuiltinTorrents::freePort();
    showPort();
    applyBuiltinOptions();
    if (m_s.torrentPort <= 0) log(QStringLiteral("A free port is picked when the engine starts."));
    else log((runs ? QStringLiteral("The engine is on port %1 now. The torrents go on.") : QStringLiteral("The engine will use port %1.")).arg(m_s.torrentPort));
}

void TorrentsPage::applyBuiltinOptions()
{
    m_s.torrentDownKiB = m_downLimit->value();
    m_s.torrentUpKiB = m_upLimit->value();
    saveSettingsSoon();
    BuiltinOptions o;
    o.stateFolder = m_stateFolder.isEmpty() ? appdata::folder() + QStringLiteral("/torrents") : m_stateFolder;
    // A torrent without a chosen folder goes where qBittorrent puts them, so Staging finds it the same way.
    const QStringList qf = StagingPage::qbittorrentFolders();
    o.defaultSave = qf.isEmpty() ? QString() : qf.first();
    o.port = m_s.torrentPort;
    o.downKiB = m_s.torrentDownKiB;
    o.upKiB = m_s.torrentUpKiB;
    o.vpnOnly = m_s.torrentVpnOnly;
    o.loopbackOnly = m_loopbackOnly;
    m_lt->setOptions(o);
}

void TorrentsPage::connectEngine()
{
    if (m_connecting || m_connected || m_start.isWaiting()) return;
    m_away = Away::No;
    if (m_engine == m_qbt) {
        m_s.qbtUrl = m_url->text().trimmed();
        m_s.qbtUser = m_user->text().trimmed();
        saveSettingsSoon();
        const QString pw = m_password->text();
        if (pw != secrets::load(kSecret)) {
            if (pw.isEmpty()) secrets::remove(kSecret);
            else secrets::save(kSecret, pw);
        }
        m_qbt->setServer(m_s.qbtUrl, m_s.qbtUser, pw);
    } else {
        if (m_s.torrentPort <= 0 && !m_loopbackOnly) {
            // One port, kept from now on, so peers and the router find this PC at the same place every time.
            m_s.torrentPort = BuiltinTorrents::freePort();   // free for TCP and UDP, outside ports Windows keeps
            if (m_s.torrentPort <= 0) m_s.torrentPort = int(QRandomGenerator::global()->bounded(20000, 49152));
            showPort();
        }
        applyBuiltinOptions();
    }
    TorrentEngine* engine = m_engine;
    const bool byItself = std::exchange(m_byItself, false);
    m_connecting = true;
    showStatus(engine == m_lt ? QStringLiteral("Starting…") : QStringLiteral("Connecting…"));
    updateButtons();
    engine->start([this, engine, byItself](bool ok, const QString& error) {
        if (engine != m_engine) return;   // the engine was switched meanwhile
        m_connecting = false;
        const QList<std::function<void()>> then = std::exchange(m_afterConnect, {});
        if (!ok && engine == m_qbt && m_qbt->unreachable()) {
            m_afterConnect = then;                         // (still wanted: it goes on once qBittorrent is connected)
            return qbtAway(error, byItself);
        }
        if (!ok) {
            const QString why = engine == m_lt ? QStringLiteral("The built-in engine didn't start. %1").arg(error) : QStringLiteral("Couldn't connect to qBittorrent. %1").arg(error);
            showStatus(error, !byItself);
            if (byItself) log(why);
            else if (then.isEmpty()) logBad(why);
            else fail(why);   // asked for at another place: said there too
            updateButtons();
            return;
        }
        m_connected = true;
        if (engine == m_lt) {
            showStatus(m_lt->statusLine());
            log(QStringLiteral("The built-in engine started (libtorrent %1).").arg(BuiltinTorrents::libraryVersion()));
        } else {
            showStatus(QStringLiteral("Connected to %1.").arg(m_qbt->name()));
            log(m_status->text());
        }
        engine->defaultSavePath([this](const QString& p) {
            if (p.isEmpty()) return;
            m_defaultSave = QDir::cleanPath(QDir::fromNativeSeparators(p));
            m_saveTo->setItemText(0, QStringLiteral("Default Folder (%1)").arg(QDir::toNativeSeparators(m_defaultSave)));
            m_autoTab->setDefaultFolder(m_defaultSave);
        });
        refresh();
        m_poll.start(isVisible() ? kPollMs : kPollHiddenMs);
        updateButtons();
        if (m_pluginsAsked) fillPlugins();   // qBittorrent's own plugins now (its search runs the searches)
        for (const auto& go : then) go();
    });
}

// Nothing answers at the address: is it started, and where?
void TorrentsPage::qbtAway(const QString& error, bool byItself)
{
    const QuietStart::Program qbt = QuietStart::qBittorrent();
    m_away = !QbtClient::isHere(m_s.qbtUrl) ? Away::Elsewhere : QuietStart::runs(qbt) ? Away::NoWebUi : qbt.path.isEmpty() ? Away::NotInstalled : Away::Off;
    m_awayError = error;
    const bool wanted = !m_afterConnect.isEmpty();
    if (m_away != Away::Off) m_afterConnect.clear();
    showStatus(awayText(), m_away == Away::Elsewhere && !byItself);
    updateButtons();
    if (byItself || (m_notice->isVisible() && !wanted)) return log(awayText());
    // Asked for where the list isn't seen: the same there.
    if (m_away != Away::Off) return fail(awayText());
    tell(wanted ? awayText() + QStringLiteral(" What you added follows as soon as it's connected.") : awayText(), QStringLiteral("warn"), QStringLiteral("Start qBittorrent"), [this] { startQbt(); });
}

QString TorrentsPage::awayText() const
{
    switch (m_away) {
    case Away::Off: return QStringLiteral("qBittorrent isn't started on this PC.");
    case Away::NoWebUi: return QStringLiteral("qBittorrent is running, but its Web UI doesn't answer.");
    case Away::NotInstalled: return QStringLiteral("qBittorrent wasn't found on this PC.");
    case Away::Elsewhere: return QStringLiteral("Couldn't connect to qBittorrent. %1").arg(m_awayError);
    case Away::No: break;
    }
    return {};
}

void TorrentsPage::startQbt()
{
    if (m_start.isWaiting() || m_connecting || m_connected || m_engine != m_qbt) return;
    log(QStringLiteral("Starting qBittorrent…"));
    m_waited = false;
    m_start.start(QuietStart::qBittorrent(), [this](const QuietStart::Answer& answer) { m_qbt->answers(answer); });
    showStatus(QStringLiteral("Starting qBittorrent…"));
    updateButtons();
}

void TorrentsPage::qbtStarted(QuietStart::End end, const QString& why)
{
    using End = QuietStart::End;
    if (end == End::Ready) {
        m_away = Away::No;
        return connectEngine();
    }
    const bool wanted = !m_afterConnect.isEmpty();
    m_afterConnect.clear();
    m_waited = end == End::TooLong;
    m_away = end == End::TooLong ? Away::NoWebUi : end == End::Stopped ? Away::No : Away::Off;
    showStatus(end == End::Stopped ? QStringLiteral("Not connected. qBittorrent goes on in the background.") : awayText());
    if (end == End::NotStarted) fail(QStringLiteral("qBittorrent couldn't be started. %1").arg(why).trimmed());
    else if (end == End::Gone) fail(QStringLiteral("qBittorrent closed again right after its start."));
    else if (end == End::TooLong && wanted) fail(awayText() + QStringLiteral(" Nothing was added."));
    else if (end == End::TooLong) logBad(awayText());
    updateButtons();
}

// The list's place while qBittorrent can't be reached.
void TorrentsPage::showAway()
{
    const bool waits = m_start.isWaiting();
    const bool on = m_engine == m_qbt && !m_connected && !m_connecting && (waits || m_away != Away::No);
    m_table->setVisible(!on);
    m_notice->setVisible(on);
    if (!on) return;
    const Notice::Button again{QStringLiteral("Try Again"), [this] { connectEngine(); }};
    const Notice::Button open{QStringLiteral("Open qBittorrent"), [this] {
        if (!QuietStart::show(QuietStart::qBittorrent())) fail(QStringLiteral("qBittorrent's window couldn't be opened."));
    }, QStringLiteral("Brings up qBittorrent's own window.")};
    const int port = QUrl::fromUserInput(m_s.qbtUrl).port(80);
    const bool quiet = QuietStart::isQuiet(QuietStart::qBittorrent());
    if (waits)
        return m_notice->say(QStringLiteral("Starting qBittorrent…"),
                             (quiet ? QStringLiteral("It starts in the background, which can take up to %1 seconds. Then your torrents show here.")
                                    : QStringLiteral("Its own window opens too. In up to %1 seconds your torrents show here.")).arg(QuietStart::seconds()),
                             {{QStringLiteral("Stop Waiting"), [this] { m_start.stopWaiting(); }, QStringLiteral("qBittorrent goes on starting.")}});
    switch (m_away) {
    case Away::Off:
        return m_notice->say(QStringLiteral("qBittorrent Isn't Started"), QStringLiteral("Your torrents show here while qBittorrent runs on this PC."),
                             {{QStringLiteral("Start qBittorrent"), [this] { startQbt(); },
                               quiet ? QStringLiteral("Starts it in the background, minimized, and connects.") : QStringLiteral("Starts it, with its own window, and connects.")}, again});
    case Away::NoWebUi:
        return m_notice->say(QStringLiteral("qBittorrent's Web UI Doesn't Answer"),
                             (m_waited ? QStringLiteral("qBittorrent was started, but its Web UI didn't answer within %1 seconds.").arg(QuietStart::seconds())
                                       : QStringLiteral("qBittorrent is running, but its Web UI is off or uses another port."))
                                 + QStringLiteral("\n\nIn qBittorrent, open Tools, Options, Web UI, and tick Web User Interface. The port there has to be the one in the Engine card, now %1.").arg(port),
                             {again, open});
    case Away::NotInstalled:
        return m_notice->say(QStringLiteral("qBittorrent Isn't Installed"),
                             QStringLiteral("It wasn't found on this PC. The built-in engine downloads torrents without it: choose it in the Engine card."),
                             {{QStringLiteral("Get qBittorrent"), [] { QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.qbittorrent.org/download"))); }, QStringLiteral("Opens its download page in the browser.")}, again});
    default:
        return m_notice->say(QStringLiteral("Couldn't Connect to qBittorrent"),
                             QStringLiteral("Nothing answers at %1. Check that qBittorrent is running on that computer, and that its Web UI is on (Tools, Options, Web UI).").arg(m_s.qbtUrl), {again});
    }
}

void TorrentsPage::disconnectEngine()
{
    const bool wasBuiltin = m_engine == m_lt && (m_connected || m_connecting);
    m_connected = m_connecting = false;
    m_poll.stop();
    HalfFiles::all().away(engineKey());
    m_engine->stop();
    m_afterConnect.clear();
    m_last.clear();
    reportJobs();
    m_model->setTorrents({});
    m_summary->setParts({kNoList}, {});
    m_saveTo->setItemText(0, QStringLiteral("Default Folder"));
    showStatus(m_engine == m_lt ? QStringLiteral("Stopped.") : QStringLiteral("Not connected."));
    log(wasBuiltin ? QStringLiteral("The built-in engine stopped; its torrents carry on when it starts again.") : QStringLiteral("Disconnected from qBittorrent."));
    updateButtons();
    if (m_pluginsAsked) fillPlugins();   // the plugins run here again
    emit badgeChanged();
}

void TorrentsPage::chooseSaveFolder()
{
    const QString start = m_saveTo->currentData().toString().isEmpty() ? m_defaultSave : m_saveTo->currentData().toString();
    const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Save Torrents To"), start, filedialogs::options(QFileDialog::ShowDirsOnly));
    if (f.isEmpty()) return;
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(f));
    if (m_saveTo->findData(clean) < 0) m_saveTo->addItem(QDir::toNativeSeparators(clean), clean);
    m_saveTo->setCurrentIndex(m_saveTo->findData(clean));
    m_s.torrentSaveTo = clean;
    saveSettingsSoon();
}

void TorrentsPage::refresh()
{
    if (!m_connected) return;
    m_engine->torrents([this](bool ok, const QList<QbtTorrent>& list, const QString& error) {
        if (!m_connected) return;   // stopped meanwhile
        if (!ok) {
            m_connected = false;
            m_poll.stop();
            HalfFiles::all().away(engineKey());
            m_last.clear();
            reportJobs();
            m_model->setTorrents({});
            m_summary->setParts({kNoList}, {});
            const bool gone = m_engine == m_qbt && m_qbt->unreachable();
            showStatus(QStringLiteral("Lost the connection. %1").arg(error), true);
            logBad(m_status->text());
            if (gone) qbtAway(error, true);
            updateButtons();
            emit badgeChanged();
            return;
        }
        // Torrents that finished since the last look (one whose files were only checked again hasn't).
        QList<QbtTorrent> finished;
        for (const QbtTorrent& t : list)
            for (const QbtTorrent& o : std::as_const(m_last))
                if (o.hash == t.hash && !o.isDone() && t.isDone() && !o.state.startsWith(QLatin1String("checking"))) finished << t;
        for (const QbtTorrent& t : std::as_const(finished)) {
            Jobs::Job j;
            j.id = QStringLiteral("torrents/") + t.hash;
            j.page = key();
            j.icon = QStringLiteral("download");
            j.title = t.name;
            if (!Jobs::it()->book().find(j.id) || Jobs::it()->book().find(j.id)->ended()) Jobs::it()->set(this, j);   // (it was too quick to be seen running)
            Jobs::it()->done(j.id, core::fmt::size(t.size), QStringLiteral("%1 has arrived").arg(t.name));
            m_moved.remove(t.hash);
            m_pausedThere.remove(t.hash);
        }
        for (const QbtTorrent& t : std::as_const(finished)) log(QStringLiteral("Finished: “%1”. Open in Staging names it for Jellyfin.").arg(t.name));
        m_last = list;
        reportJobs();
        m_auto->torrentsCame(list);
        HalfFiles::all().look(engineKey(), list);              // Staging and Transfer don't offer what isn't complete
        m_model->setTorrents(list);
        qint64 down = 0, up = 0;
        int runs = 0, still = 0, waiting = 0, paused = 0, bad = 0, complete = 0;
        for (const QbtTorrent& t : list) {
            if (moves(t)) {
                down += t.dlSpeed;
                up += t.upSpeed;
            }
            ++(failed(t) ? bad : t.isDone() ? complete : t.isPaused() ? paused : waits(t) ? waiting : stalled(t) ? still : runs);
        }
        QStringList parts;   // (an empty list says it in its middle)
        QList<int> least;    // what is left out first in a narrow card
        if (!list.isEmpty()) {
            const auto add = [&parts](const QString& t) {
                parts << t;
                return int(parts.size()) - 1;
            };
            const int all = add(core::fmt::countOf(list.size(), QStringLiteral("torrent"), QStringLiteral("torrents")));
            add(QStringLiteral("%1 downloading").arg(core::fmt::count(runs)));
            if (still > 0) add(QStringLiteral("%1 stalled").arg(core::fmt::count(still)));
            if (waiting > 0) least.prepend(add(QStringLiteral("%1 waiting").arg(core::fmt::count(waiting))));
            if (paused > 0) least.prepend(add(QStringLiteral("%1 paused").arg(core::fmt::count(paused))));
            if (complete > 0) least.prepend(add(QStringLiteral("%1 finished").arg(core::fmt::count(complete))));
            if (bad > 0) add(QStringLiteral("%1 with an error").arg(core::fmt::count(bad)));
            add(QStringLiteral("↓ %1").arg(core::fmt::speed(double(down))));
            least.prepend(add(QStringLiteral("↑ %1").arg(core::fmt::speed(double(up)))));
            least << all;
        }
        if (parts.isEmpty()) parts << QStringLiteral("0 torrents");
        m_summary->setParts(parts, least);
        if (finished.size() == 1) {
            const QbtTorrent t = finished.first();
            tell(QStringLiteral("“%1” is finished.").arg(t.name), QStringLiteral("ok"), QStringLiteral("Open in Staging"), [this, t] { emit openInStaging(t.savePath, t.contentPath); });
        } else if (finished.size() > 1) {
            tell(QStringLiteral("%1 torrents are finished.").arg(core::fmt::count(finished.size())), QStringLiteral("ok"));
        }
        updateButtons();
        emit badgeChanged();
        emit refreshed();
    });
}

QStringList TorrentsPage::selectedHashes() const
{
    QStringList h;
    for (const QbtTorrent& t : selectedTorrents()) h << t.hash;
    return h;
}

QList<QbtTorrent> TorrentsPage::selectedTorrents() const
{
    QList<QbtTorrent> out;
    for (const QModelIndex& i : m_table->selectionModel()->selectedRows())
        if (const QbtTorrent* t = m_model->at(m_filter->mapToSource(i).row())) out << *t;
    return out;
}

void TorrentsPage::act(const QString& what)
{
    const bool pause = what == QLatin1String("pause");
    QStringList h;
    QList<QbtTorrent> which;
    for (const QbtTorrent& t : selectedTorrents())
        if (t.isPaused() != pause) {
            h << t.hash;
            which << t;
        }
    if (h.isEmpty() || !m_connected) return;
    auto done = [this, pause, which](bool ok, const QString& error) {
        if (ok) log(QStringLiteral("%1 %2.").arg(pause ? QStringLiteral("Paused") : QStringLiteral("Resumed"), named(which)));
        else fail(QStringLiteral("%1 didn't %2 %3. %4").arg(who(), pause ? QStringLiteral("pause") : QStringLiteral("resume"), named(which), error));
        refresh();
    };
    if (pause) m_engine->pause(h, done);
    else m_engine->resume(h, done);
}

// Is a file (or folder) of one a file of the other, or in its folder?
static bool sameFiles(const QbtTorrent& a, const QbtTorrent& b)
{
    const auto plain = [](const QString& p) { return QDir::cleanPath(QDir::fromNativeSeparators(p)).toCaseFolded(); };
    const QString x = plain(a.contentPath), y = plain(b.contentPath);
    return !a.contentPath.isEmpty() && !b.contentPath.isEmpty() && (x == y || x.startsWith(y + QLatin1Char('/')) || y.startsWith(x + QLatin1Char('/')));
}

QStringList TorrentsPage::sharingFiles(const QbtTorrent& t, const QList<QbtTorrent>& sel, const QList<QbtTorrent>& all)
{
    QStringList l;
    for (const QbtTorrent& o : all)
        if (std::none_of(sel.cbegin(), sel.cend(), [&o](const QbtTorrent& x) { return x.hash == o.hash; }) && sameFiles(t, o)) l << o.name;
    return l;
}

void TorrentsPage::removeSelected()
{
    const QList<QbtTorrent> sel = selectedTorrents();
    if (sel.isEmpty() || !m_connected) return;
    const bool one = sel.size() == 1;
    // What another torrent in the list uses too is never deleted with this one.
    QStringList shared, sharers;
    for (const QbtTorrent& t : sel) {
        const QStringList with = sharingFiles(t, sel, m_last);
        if (!with.isEmpty()) shared << t.hash;
        sharers << with;
    }
    sharers.removeDuplicates();
    const bool noneToDelete = shared.size() == sel.size();
    // (one that is called the same: its name would read as if it were this one)
    const bool sameName = sharers.size() == 1 && std::any_of(sel.begin(), sel.end(), [&sharers](const QbtTorrent& t) { return t.name == sharers.first(); });
    const QString others = sameName ? QStringLiteral("another torrent with the same name uses") : sharers.size() == 1 ? QStringLiteral("“%1” uses").arg(sharers.first()) : QStringLiteral("%1 other torrents in the list use").arg(core::fmt::count(sharers.size()));
    QMessageBox box(QMessageBox::Question, one ? QStringLiteral("Remove Torrent") : QStringLiteral("Remove Torrents"),
                    one ? QStringLiteral("Remove “%1” from the list?").arg(sel.first().name) : QStringLiteral("Remove these %1 torrents from the list?").arg(core::fmt::count(sel.size())),
                    QMessageBox::NoButton, this);
    box.setTextFormat(Qt::PlainText);
    auto* alsoFiles = new QCheckBox(one ? QStringLiteral("Delete Its Files Too") : QStringLiteral("Delete Their Files Too"));
    box.setCheckBox(alsoFiles);
    if (noneToDelete) {
        alsoFiles->setEnabled(false);
        alsoFiles->setToolTip((sameName ? QStringLiteral("A") + others.mid(1) : others) + QStringLiteral(" the same files."));
    }
    QPushButton* yes = box.addButton(QStringLiteral("Remove"), QMessageBox::AcceptRole);
    QPushButton* no = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box.setEscapeButton(no);
    // The built-in engine moves them to the Recycle Bin; qBittorrent does as its own options say. What may be lost for good
    // has a red button that says so. With the files, Enter means Cancel either way.
    using FilesGo = TorrentEngine::FilesGo;
    const bool qbt = m_engine != m_lt;
    const auto goes = std::make_shared<FilesGo>(FilesGo::Unknown);
    const auto textFor = [&](bool files, FilesGo where) {
        if (noneToDelete) return (one ? QStringLiteral("Its files stay: %1 them too.") : QStringLiteral("Their files stay: %1 them too.")).arg(others);
        if (!files) return one ? QStringLiteral("Its files stay where they are.") : QStringLiteral("Their files stay where they are.");
        const QString its = one ? QStringLiteral("its") : QStringLiteral("their");
        QString t = where == FilesGo::ForGood ? QStringLiteral("%1 files are deleted from the disk for good").arg(one ? QStringLiteral("Its") : QStringLiteral("Their"))
                  : where == FilesGo::Unknown ? QStringLiteral("%1 deletes %2 files, or moves them to the Recycle Bin").arg(who(), its)
                  : qbt                       ? QStringLiteral("%1 moves %2 files to the Recycle Bin").arg(who(), its)
                                              : QStringLiteral("%1 files go to %2").arg(one ? QStringLiteral("Its") : QStringLiteral("Their"), syncrun::pcTrash());
        if (!shared.isEmpty()) t += QStringLiteral(", but not those of %1: %2 them too").arg(core::fmt::countOf(shared.size(), QStringLiteral("torrent"), QStringLiteral("torrents")), others);
        return t + QLatin1Char('.');
    };
    const auto follow = [&](bool files) {
        const QString what = textFor(files, *goes);
        // (On the label itself later on: setInformativeText lays the whole window out anew, and the buttons moved away.)
        if (auto* more = box.findChild<QLabel*>(QStringLiteral("qt_msgbox_informativelabel"))) more->setText(what);
        else box.setInformativeText(what);
        const bool forGood = files && *goes != FilesGo::Bin;
        yes->setText(!files ? QStringLiteral("Remove") : forGood ? QStringLiteral("Remove and Delete") : QStringLiteral("Remove With Files"));
        yes->setObjectName(forGood ? QStringLiteral("record") : QString());
        yes->style()->unpolish(yes);
        yes->style()->polish(yes);
        box.setDefaultButton(files ? no : yes);
    };
    follow(true);                                          // the longest one first: the window has its room from the start
    if (auto* more = box.findChild<QLabel*>(QStringLiteral("qt_msgbox_informativelabel"))) {
        // (Qt gives such a window at most 500 pixels: a longer text gets two lines.)
        more->ensurePolished();                            // (its own font comes with that)
        const QFontMetrics fm = more->fontMetrics();
        const QList<FilesGo> all = qbt ? QList{FilesGo::Unknown, FilesGo::ForGood, FilesGo::Bin} : QList{FilesGo::Bin};
        int w = 0, h = 0;
        for (const FilesGo g : all) w = qMax(w, fm.horizontalAdvance(textFor(true, g)));
        w = qMin(w + 2, 400);
        for (const FilesGo g : all) {
            more->setText(textFor(true, g));
            h = qMax(h, more->heightForWidth(w));
        }
        more->setMinimumSize(w, h);
    }
    keepRoomFor(yes, {QStringLiteral("Remove"), QStringLiteral("Remove and Delete"), QStringLiteral("Remove With Files")});   // (while it's red: bold is wider)
    follow(false);
    m_engine->filesGo([goes, ask = QPointer<QMessageBox>(&box), alsoFiles, &follow](FilesGo where) {
        *goes = where;
        if (ask) follow(alsoFiles->isChecked());           // (it can be closed already: then nothing of it is there any more)
    });
    connect(alsoFiles, &QCheckBox::toggled, &box, follow);
    box.exec();
    if (box.clickedButton() != yes) return;
    const bool files = alsoFiles->isChecked();
    QStringList h;
    for (const QbtTorrent& t : sel)
        if (!files || !shared.contains(t.hash)) h << t.hash;
    const auto gone = [this, sel, files, one, qbt, goes](bool ok, const QString& error) {
        if (ok) {
            const QString its = one ? QStringLiteral("Its") : QStringLiteral("Their");
            // (ok with a text: some files couldn't go)
            const QString t = !files                  ? QStringLiteral("Removed %1. %2 files stay.").arg(named(sel), its)
                              : !error.isEmpty()      ? QStringLiteral("Removed %1. %2").arg(named(sel), error)
                              : *goes != FilesGo::Bin ? QStringLiteral("Removed %1 and %2 files.").arg(named(sel), its.toLower())
                              : qbt                   ? QStringLiteral("Removed %1. qBittorrent moved %2 files to the Recycle Bin.").arg(named(sel), its.toLower())
                                                      : QStringLiteral("Removed %1. %2 files are in %3.").arg(named(sel), its, syncrun::pcTrash());
            log(t);
            tell(t, files && !error.isEmpty() ? QStringLiteral("warn") : QStringLiteral("ok"));
        } else {
            fail(QStringLiteral("%1 didn't remove %2. %3").arg(who(), named(sel), error));
        }
        refresh();
    };
    if (!files || shared.isEmpty()) return m_engine->remove(h, files, gone);
    m_engine->remove(shared, false, [self = QPointer<TorrentsPage>(this), h, gone](bool ok, const QString& error) {
        if (self && ok) self->m_engine->remove(h, true, gone);
        else if (self) gone(false, error);
    });
}

void TorrentsPage::addLink()
{
    const QString link = m_link->text().trimmed();
    const auto note = [this](const QString& text, const QString& tone) {
        say(m_linkNote, text, tone, true);
        m_linkNote->show();
        QTimer::singleShot(10000, m_linkNote, [this, text] {    // with nothing in the field there is nothing left to say
            if (m_link->text().trimmed().isEmpty() && m_linkNote->text() == text) m_linkNote->hide();
        });
    };
    if (link.isEmpty()) {
        note(QStringLiteral("Paste a magnet link first, or the address of a .torrent file."), QStringLiteral("err"));
        fixes::focus(m_link);
        return;
    }
    const bool magnet = link.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive);
    if (!magnet && !link.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) {
        note(QStringLiteral("This isn't a magnet link or the address of a .torrent file. A magnet link starts with “magnet:”."), QStringLiteral("err"));
        fixes::focus(m_link);
        return;
    }
    const core::search::Magnet m = core::search::parseMagnet(link);
    if (magnet && m.hash.isEmpty()) {
        note(QStringLiteral("This magnet link is broken: a part of it is missing. Copy it again from its page."), QStringLiteral("err"));
        return;
    }
    const auto already = [this, m, note] {
        selectTorrent(m.hash);
        note(QStringLiteral("%1 is already in the list.").arg(m.name.isEmpty() ? QStringLiteral("This torrent") : QStringLiteral("“%1”").arg(m.name)), QString());
    };
    if (has(m.hash)) {
        already();
        return;
    }
    const QString name = magnet ? m.name : QUrl(link).fileName();
    whenReady(name, [this, link, m, name, note, already] {
        if (has(m.hash)) {
            already();
            return;
        }
        m_model->knowSize(m.hash, m.bytes);
        m_engine->addUrls({link}, m_saveTo->currentData().toString(), [this, link, name, note, already](bool ok, const QString& said) {
            if (ok) {
                if (m_link->text().trimmed() == link) m_link->clear();
                added(name, true, said);
            } else if (said == TorrentEngine::hasItAlready()) {
                already();
            } else {
                note(said, QStringLiteral("err"));
                logBad(QStringLiteral("%1 wasn't added. %2").arg(name.isEmpty() ? QStringLiteral("The torrent") : QStringLiteral("“%1”").arg(name), said));
            }
        });
    });
}

void TorrentsPage::addFile()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Add .torrent File"), QDir::homePath(), QStringLiteral("Torrent Files (*.torrent)"),
                                                            nullptr, filedialogs::options());
    for (const QString& f : files) addTorrentFile(f);
}

void TorrentsPage::addTorrentFile(const QString& file)
{
    const QString name = QFileInfo(file).completeBaseName();
    whenReady(name, [this, file, name] {
        m_engine->addFile(file, m_saveTo->currentData().toString(), [this, name](bool ok, const QString& said) { added(name, ok, said); });
    });
}

void TorrentsPage::dragEnterEvent(QDragEnterEvent* e)
{
    const bool fits = !torrentsIn(e->mimeData()).isEmpty();
    if (!fits && FileDrop::pathsIn(e->mimeData()).isEmpty()) return;
    e->setDropAction(Qt::CopyAction);
    e->accept();                                           // (other files too: dropEvent() says what belongs here)
    m_drop->setHot(fits);
}

void TorrentsPage::dragLeaveEvent(QDragLeaveEvent*) { m_drop->setHot(false); }

void TorrentsPage::dropEvent(QDropEvent* e)
{
    m_drop->setHot(false);
    const QStringList dropped = torrentsIn(e->mimeData());
    if (dropped.isEmpty() && FileDrop::pathsIn(e->mimeData()).isEmpty()) return;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    if (dropped.isEmpty()) return tell(QStringLiteral("Only .torrent files and magnet links can be dropped here. Videos belong on the Staging page."), QStringLiteral("warn"));
    // With other files among them: those are named, before the torrents' own messages come.
    QStringList others;
    for (const QString& p : FileDrop::pathsIn(e->mimeData()))
        if (!dropped.contains(p)) others << QFileInfo(p).fileName();
    if (!others.isEmpty())
        log(others.size() == 1 ? QStringLiteral("%1 isn't a torrent and was left out.").arg(others.first()) : QStringLiteral("%1 files aren't torrents and were left out.").arg(core::fmt::count(others.size())));
    m_together = int(dropped.size());
    m_togetherOk = 0;
    m_togetherOthers = int(others.size());
    if (m_together < 2 && others.isEmpty()) m_together = 0;
    // Afterwards: the program they come from waits until this returns, and a question may come first.
    QTimer::singleShot(0, this, [this, dropped] {
        for (const QString& d : dropped) {
            if (!d.contains(QLatin1String("://")) && !d.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive)) {
                addTorrentFile(d);
                continue;
            }
            m_link->setText(d);
            addLink();
        }
    });
}

void TorrentsPage::updateButtons()
{
    const QList<QbtTorrent> sel = selectedTorrents();
    int paused = 0;
    for (const QbtTorrent& t : sel) paused += t.isPaused();
    const bool builtin = m_engine == m_lt;
    if (builtin) m_connectBtn->setText(m_connected ? QStringLiteral("Stop Engine") : m_connecting ? QStringLiteral("Starting…") : QStringLiteral("Start Engine"));
    else m_connectBtn->setText(m_start.isWaiting() ? QStringLiteral("Stop Waiting") : m_connected ? QStringLiteral("Disconnect") : m_connecting ? QStringLiteral("Connecting…") : QStringLiteral("Connect"));
    m_connectBtn->setEnabled(!m_connecting);
    // Stopping isn't what the page is for: the filled button is for starting.
    const QString look = m_connected ? QString() : QStringLiteral("primary");
    if (m_connectBtn->objectName() != look) {
        m_connectBtn->setObjectName(look);
        m_connectBtn->style()->unpolish(m_connectBtn);
        m_connectBtn->style()->polish(m_connectBtn);
    }
    const QString off = builtin ? QStringLiteral("The built-in engine is stopped.") : QStringLiteral("qBittorrent isn't connected.");
    const QString none = QStringLiteral("Choose a torrent in the list first.");
    const auto can = [&](QPushButton* b, bool on, const QString& does, const QString& whyNot) {
        b->setEnabled(m_connected && on);
        b->setToolTip(b->isEnabled() ? does : !m_connected ? off : whyNot);
    };
    can(m_pauseBtn, paused < sel.size(), QString(), sel.isEmpty() ? none : QStringLiteral("Already paused."));
    can(m_resumeBtn, paused > 0, QString(), sel.isEmpty() ? none : QStringLiteral("Not paused."));
    can(m_removeBtn, !sel.isEmpty(), QString(), none);
    can(m_stagingBtn, sel.size() == 1, QStringLiteral("Shows the chosen torrent's folder on the Staging page, to name it for Jellyfin."), sel.isEmpty() ? none : QStringLiteral("Choose one torrent only."));
    updateEmptyText();
    emit statusChanged();
}

void TorrentsPage::updateEmptyText()
{
    if (!m_emptyText) return;
    showAway();
    const bool builtin = m_engine == m_lt;
    QString text;
    if (m_connecting) text = builtin ? QStringLiteral("Starting the Engine…") : QStringLiteral("Connecting to qBittorrent…");
    else if (!m_connected) text = builtin ? QStringLiteral("The Built-In Engine Is Stopped\nStart Engine shows your torrents and goes on with them.")
                                          : QStringLiteral("Not Connected to qBittorrent\nFill in the Engine card, then click Connect.");
    else if (m_model->rowCount() == 0) text = (builtin ? QStringLiteral("No Torrents Yet") : QStringLiteral("No Torrents in qBittorrent"))
                                              + QStringLiteral("\nPaste a magnet link into Add Torrent, or find one with Search.");
    else if (m_filter->rowCount() == 0) text = QStringLiteral("No Torrents Match the Filters\nChange Show or the words in Search Torrents.");
    m_emptyText->show(text, !text.isEmpty());
}

// Those that come in, not the ones that only seed or stand still. One that stops for a moment stays for a minute, so that the
// list doesn't jump.
void TorrentsPage::reportJobs()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<Jobs::Job> l;
    QSet<QString> there;
    for (const QbtTorrent& t : std::as_const(m_last)) {
        const bool bad = failed(t);
        if (t.isDone() || (!bad && t.isPaused() && !m_pausedThere.contains(t.hash))) continue;
        if (!bad && !t.isPaused() && !waits(t) && !stalled(t)) {
            m_moved.insert(t.hash, now);
            m_pausedThere.remove(t.hash);
        }
        if (!m_moved.contains(t.hash)) continue;
        there.insert(t.hash);
        const QString id = QStringLiteral("torrents/") + t.hash;
        if (bad) {
            Jobs::it()->failed(id, t.state == QLatin1String("missingFiles") ? QStringLiteral("Its files aren't where they were.") : QStringLiteral("%1 stopped it with an error.").arg(who()), QStringLiteral("%1 stopped").arg(t.name));
            m_moved.remove(t.hash);
            continue;
        }
        if (!t.isPaused() && now - m_moved.value(t.hash) > 60000) {
            m_moved.remove(t.hash);
            continue;
        }
        Jobs::Job j;
        j.id = id;
        j.page = key();
        j.icon = QStringLiteral("download");
        j.title = t.name;
        j.state = t.isPaused() ? Jobs::State::Paused : Jobs::State::Running;
        j.share = t.progress;
        QStringList d{QStringLiteral("Torrent")};
        if (!t.isPaused() && (waits(t) || stalled(t))) d << t.stateText().toLower();
        else if (!t.isPaused() && t.dlSpeed > 0) {
            d << core::fmt::speed(double(t.dlSpeed));
            j.left = t.size > 0 ? qint64(double(t.size) * (1 - t.progress) / double(t.dlSpeed)) : t.eta;
        }
        j.detail = d.join(QStringLiteral(", "));
        const auto act = [this, hash = t.hash](bool pause) {
            if (!m_connected) return;
            if (pause) m_pausedThere.insert(hash);
            const auto done = [this, pause](bool ok, const QString& error) {
                if (!ok) fail(QStringLiteral("%1 didn't %2 it. %3").arg(who(), pause ? QStringLiteral("pause") : QStringLiteral("resume"), error));
                refresh();
            };
            if (pause) m_engine->pause({hash}, done);
            else m_engine->resume({hash}, done);
        };
        j.pause = [act] { act(true); };
        j.resume = [act] { act(false); };
        j.show = [this, hash = t.hash] {
            emit Jobs::it()->wanted(key(), QString(), QString());
            showTab(ListTab);
            selectTorrent(hash);
        };
        l << j;
    }
    m_moved.removeIf([&there](const std::pair<const QString&, qint64&>& m) { return !there.contains(m.first); });
    Jobs::it()->all(this, QStringLiteral("torrents/"), l);
}

QList<Page::Doing> TorrentsPage::doing() const
{
    QList<Doing> l;
    if (!m_connected) return l;
    for (const QbtTorrent& t : m_last)
        if (!t.isDone() && !t.isPaused()) l << Doing{QStringLiteral("Torrent"), t.name, t.progress, double(t.dlSpeed)};
    std::stable_sort(l.begin(), l.end(), [](const Doing& a, const Doing& b) { return a.speed > b.speed; });   // the ones that move first
    return l;
}

QString TorrentsPage::badge() const
{
    int runs = 0, active = 0;                              // (the arrow: something comes in)
    for (const QbtTorrent& t : m_last) {
        if (t.isDone() || t.isPaused() || failed(t)) continue;
        ++active;
        runs += !waits(t) && !stalled(t);
    }
    return runs > 0 ? QStringLiteral("↓ %1").arg(core::fmt::count(runs)) : active > 0 ? core::fmt::count(active) : QString();
}

QString TorrentsPage::statusText() const
{
    const bool builtin = m_engine == m_lt;
    if (m_connecting) return builtin ? QStringLiteral("● Starting") : QStringLiteral("● Connecting");
    if (m_start.isWaiting()) return QStringLiteral("● Starting qBittorrent");
    if (!m_connected) return builtin ? QStringLiteral("● Engine Stopped") : QStringLiteral("● Not Connected");
    if (builtin && m_lt->waitingForVpn()) return QStringLiteral("● Waiting for the VPN");
    if (builtin) return m_s.torrentVpnOnly ? QStringLiteral("● Built-In Engine, Through the VPN") : QStringLiteral("● Built-In Engine");
    return QStringLiteral("● %1").arg(m_qbt->name());
}

QString TorrentsPage::statusTone() const
{
    if (m_connected && m_engine == m_lt && m_lt->waitingForVpn()) return QStringLiteral("warn");
    return m_connecting ? QStringLiteral("busy") : m_connected ? QStringLiteral("ok") : QStringLiteral("idle");
}

void TorrentsPage::evenLabels()
{
    QList<QWidget*> labels;
    int w = 0;
    for (int r = 0; r < m_engineForm->rowCount(); ++r) {
        const QLayoutItem* i = m_engineForm->itemAt(r, QFormLayout::LabelRole);
        if (!i || !i->widget()) continue;
        labels << i->widget();
        i->widget()->ensurePolished();
        i->widget()->setMinimumWidth(0);
        w = qMax(w, i->widget()->sizeHint().width());
    }
    for (QWidget* l : std::as_const(labels)) l->setMinimumWidth(w);
}

void TorrentsPage::applyLook()
{
    evenLabels();
    keepRoomFor(m_searchBtn, {QStringLiteral("Search"), QStringLiteral("Stop")});
    m_status->ensurePolished();
    m_status->setMinimumHeight(2 * m_status->fontMetrics().lineSpacing());   // most of what it says fits: the card below stays where it is
    m_table->viewport()->update();
    m_autoTab->applyLook();
}

void TorrentsPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    applyLook();   // (its fonts are there now)
    if (m_connected) {
        refresh();
        m_poll.start(kPollMs);
    }
    if (!m_pluginsAsked) fillPlugins();   // the first time the page is seen (Python isn't started at the app's start)
}

bool TorrentsPage::eventFilter(QObject* watched, QEvent* e)
{
    // Enter does what a double-click does: a search result is downloaded, a torrent opened in Staging, paused or resumed.
    if (e->type() == QEvent::KeyPress && (watched == m_results || watched == m_table)) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            if (watched == m_table) mainThing();
            else if (m_results->currentIndex().isValid()) addSearchResult(m_searchSort->mapToSource(m_results->currentIndex()).row());
            return true;
        }
    }
    return Page::eventFilter(watched, e);
}

void TorrentsPage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    if (m_connected) m_poll.start(kPollHiddenMs);   // now and then, for the count in the sidebar and what has finished
}

void TorrentsPage::setActivityShown(bool shown) { m_cards->setOpen(kActivity, shown); }
bool TorrentsPage::activityShown() const { return m_cards->isOpen(kActivity); }
void TorrentsPage::resetView()
{
    m_cards->resetView();
    m_filterCombo->setCurrentIndex(qMax(0, m_filterCombo->findData(m_s.torrentsShow)));
    m_table->resetColumns();   // widths, order and sort as at the start; Name fills the list again
    m_results->resetColumns();
    m_autoTab->resetView();
}
void TorrentsPage::focusSearch()
{
    if (m_stack->currentIndex() == AutomaticTab) return m_autoTab->focusSearch();
    m_search->setFocus();
    m_search->selectAll();
}
void TorrentsPage::selectAll()
{
    if (m_stack->currentIndex() == AutomaticTab) m_autoTab->selectAll();
    else m_table->selectAll();
}
void TorrentsPage::saveState()
{
    m_table->keepState();
    m_results->keepState();
    m_autoTab->saveState();
}

void TorrentsPage::log(const QString& text, bool detailed)
{
    if (detailed && !m_s.detailedLog) return;
    m_log->add(text, takeTone());
}

void TorrentsPage::saveSettingsSoon() { m_saveTimer.start(); }
