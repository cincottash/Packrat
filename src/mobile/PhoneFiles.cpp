#include "PhoneFiles.h"

#include "SavedFiles.h"
#include "core/ConfigFiles.h"
#include "core/Format.h"
#include "core/NaturalOrder.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QStandardPaths>
#include <algorithm>

namespace remote = core::remote;

namespace {

// Its icon: a name in IconImages.cpp.
QString kindOf(const core::RemoteEntry& e)
{
    using core::files::Kind;
    switch (core::files::kindOf(e)) {
    case Kind::Folder: return QStringLiteral("folder");
    case Kind::Video: return QStringLiteral("video");
    case Kind::Picture: return QStringLiteral("image");
    case Kind::Music: return QStringLiteral("audio");
    case Kind::Subtitles: return QStringLiteral("subtitles");
    case Kind::Text: return QStringLiteral("text");
    case Kind::Archive: return QStringLiteral("archive");
    case Kind::Disc: return QStringLiteral("disc");
    case Kind::Other: break;
    }
    return QStringLiteral("file");
}

// Where the small copies of the server's pictures are kept: on a phone in the app's cache, which Android may empty.
QString pictureFolder(const PhoneStore& store)
{
#ifdef Q_OS_ANDROID
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(QStringLiteral("pictures"));
#else
    return QDir(store.folder()).filePath(QStringLiteral("pictures"));
#endif
}

QString items(int n) { return core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items")); }

// What a command of RemoteOps couldn't do: the names in its FAIL lines, and a sentence about them.
QStringList failedOnes(const QString& output)
{
    QStringList l;
    for (const QString& line : output.split(QLatin1Char('\n')))
        if (line.startsWith(QLatin1String("FAIL"))) l << line.section(QLatin1Char('\t'), 1).section(QLatin1Char('/'), -1);
    return l;
}
QString notDone(const QStringList& names, const QString& why)
{
    const QString what = names.size() > 3 ? items(int(names.size())) : names.join(QStringLiteral(", "));
    return QStringLiteral("%1 didn't work%2").arg(what, why.isEmpty() ? QStringLiteral(".") : QStringLiteral(": ") + why);
}

// The name of a file chosen on the phone (Android gives a content:// address, whose name Qt asks Android for).
QString nameOf(const QUrl& u)
{
    if (u.isLocalFile()) return QFileInfo(u.toLocalFile()).fileName();
    const QString s = u.toString();
    const QString n = QFileInfo(s).fileName();
    if (!n.isEmpty() && !n.contains(QLatin1String("://")) && n != s.section(QLatin1Char('/'), -1)) return n.section(QLatin1Char('/'), -1);   // "100% Wolf.mkv" too
    // Android didn't say: the end of the address.
    return QUrl::fromPercentEncoding(u.path().section(QLatin1Char('/'), -1).toUtf8()).section(QLatin1Char('/'), -1).section(QLatin1Char(':'), -1);
}

// "120 of 900 MB"
QString partOf(qint64 part, qint64 all)
{
    const QString whole = core::fmt::size(all), unit = whole.section(QLatin1Char(' '), -1);
    static const QStringList known{QStringLiteral("KB"), QStringLiteral("MB"), QStringLiteral("GB"), QStringLiteral("TB")};
    QString p = part <= 0 ? QStringLiteral("0") : core::fmt::size(part, known.contains(unit) ? unit : QString());
    if (p.endsWith(QLatin1Char(' ') + unit)) p.chop(unit.size() + 1);
    return QStringLiteral("%1 of %2").arg(p, whole);
}

// A file of the phone that goes to the server.
struct Source {
    QString path, name;                                       // path: a file's, or Android's content:// address
    qint64 size = 0, changed = 0;
    bool goesOn = false;                                      // it can be read from its middle (a cloud's file can't)
};
Source sourceOf(const QUrl& u)
{
    Source f;
    f.path = u.isLocalFile() ? u.toLocalFile() : u.toString();
    f.name = nameOf(u);
    if (f.name.isEmpty()) f.name = QStringLiteral("Upload");
    const QFileInfo info(f.path);
    if (info.lastModified().isValid()) f.changed = info.lastModified().toSecsSinceEpoch();
    QFile in(f.path);
    if (in.open(QIODevice::ReadOnly)) {
        f.size = qMax<qint64>(0, in.size());
        f.goesOn = f.size > 1 && !in.isSequential() && in.seek(1);
    }
    return f;
}
// Its name on the server until it's whole: hidden, and another one when the file on the phone was changed.
QString halfName(const Source& f)
{
    const QByteArray mark = QCryptographicHash::hash(QStringLiteral("%1\n%2\n%3").arg(f.name).arg(f.size).arg(f.changed).toUtf8(), QCryptographicHash::Sha256).toHex().left(8);
    QString name = f.name;
    while (name.size() > 1 && name.toUtf8().size() > 220) name.chop(name.at(name.size() - 1).isLowSurrogate() ? 2 : 1);   // a name has 255 bytes at most
    return QStringLiteral(".%1.%2.uploading").arg(name, QString::fromLatin1(mark));
}
// Whether what is on the server is the beginning of this file: its first and its last piece are looked at.
bool isStartOf(core::SshSession& s, const QString& half, qint64 size, const Source& f)
{
    constexpr qint64 kPiece = 128 * 1024;
    QFile in(f.path);
    if (!f.goesOn || size <= 0 || size > f.size || !in.open(QIODevice::ReadOnly)) return false;
    for (const qint64 at : {qint64(0), qMax<qint64>(0, size - kPiece)}) {
        const qint64 n = qMin(kPiece, size - at);
        if (!in.seek(at)) return false;
        const QByteArray here = in.read(n);
        QByteArray there;
        QString error;
        s.read(half, at, [&there, n](const char* bytes, qint64 k) {
            there.append(bytes, qsizetype(qMin(k, n - there.size())));
            return there.size() < n;
        }, &error);
        if (here.size() != n || there != here) return false;
    }
    return true;
}

const QString kThere = QStringLiteral("Something with that name is already there.");

QString whyNot(const QString& name)
{
    if (name.isEmpty()) return QStringLiteral("Type a name.");
    if (name.contains(QLatin1Char('/')) || name == QLatin1String(".") || name == QLatin1String(".."))
        return QStringLiteral("A name can't contain a slash, or be . or ..");
    return {};
}

}  // namespace

PhoneFiles::PhoneFiles(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QAbstractListModel(parent), m_store(store), m_server(server), m_ask(std::move(ask)), m_thumbs(pictureFolder(store))
{
    m_thumbs.setLimits(80, 120);
    connect(&m_thumbs, &Thumbs::arrived, this, &PhoneFiles::pictureArrived);
    connect(&server, &PhoneServer::connected, this, [this] {
        if (m_folder.isEmpty()) return;   // the Files screen wasn't open yet
        startPictures();
        lookForPictures();
        if (!m_error.isEmpty() && !m_loading) refresh();   // it couldn't be read while the connection was broken
    });
    connect(&server, &PhoneServer::changed, this, [this] {
        if (!m_server.isOn()) m_thumbs.stop();
        // No network: a transfer ends now, not when its connection has waited long enough.
        if (m_server.offline() && m_server.state() == PhoneServer::State::Failed && !m_work.isEmpty() && m_side) m_side->cut();
        if (m_waiting && m_server.state() != PhoneServer::State::Connecting) {
            const std::function<void()> begin = std::exchange(m_waiting, nullptr);
            setWork(QString());
            if (m_server.isOn()) begin();
            else setEnded(m_server.offline() || m_server.error().isEmpty() ? notConnected() : m_server.error());
        }
        emit placeTextChanged();
    });
    connect(&server, &PhoneServer::disconnected, this, &PhoneFiles::stopWork);
    connect(&server, &PhoneServer::drivesChanged, this, [this] {
        emit placesChanged();
        if (m_folder == QLatin1String("/")) emit folderChanged();   // its name
    });
    m_weigh.setSingleShot(true);
    m_weigh.setInterval(500);
    connect(&m_weigh, &QTimer::timeout, this, &PhoneFiles::weighChosen);
    // Another server: its own folders.
    connect(&store, &PhoneStore::currentChanged, this, [this] {
        cancelSearch();
        *m_stop = true;   // a transfer with the server before: it ends with its connection (m_side), and says nothing any more
        m_waiting = nullptr;
        setEnded(QString());
        if (!m_work.isEmpty()) setWork(QString());
        ++m_round;
        m_folder.clear();
        m_from.clear();
        m_free = -1;
        m_weights.clear();
        m_stamps.clear();
        m_all.clear();
        m_searchText.clear();
        m_history.clear();
        m_clip.clear();
        m_selected.clear();
        m_loading = false;
        m_error.clear();
        m_side.reset();
        show();
        emit folderChanged();
        emit placesChanged();
        emit clipboardChanged();
        emit selectionChanged();
        emit loadingChanged();
    });
    connect(&store, &PhoneStore::serversChanged, this, &PhoneFiles::placesChanged);
}

PhoneFiles::~PhoneFiles()
{
    *m_stop = true;
    if (m_finding) *m_finding = true;
}

QHash<int, QByteArray> PhoneFiles::roleNames() const
{
    return {{NameRole, "name"},         {InfoRole, "info"},         {IsDirRole, "isDir"}, {PathRole, "path"},       {SelectedRole, "selected"},
            {EditableRole, "editable"}, {KindRole, "kind"},         {PictureRole, "picture"}, {ReadyRole, "ready"}, {TitleRole, "title"}};
}

QVariant PhoneFiles::data(const QModelIndex& index, int role) const
{
    if (index.row() < 0 || index.row() >= m_shown.size()) return {};
    const Item& i = m_shown.at(index.row());
    switch (role) {
    case NameRole: return i.entry.name;
    case InfoRole: {
        QStringList parts;
        if (!i.under.isEmpty()) parts << i.under;
        if (!i.entry.isDir) parts << core::fmt::size(i.entry.size);
        if (i.entry.modified.isValid()) parts << core::fmt::when(i.entry.modified);
        return parts.join(QStringLiteral(", "));
    }
    case IsDirRole: return i.entry.isDir;
    case PathRole: return i.path;
    case SelectedRole: return m_selected.contains(i.path);
    case EditableRole: return !i.entry.isDir && core::config::looksEditable(i.entry.name, i.entry.size);
    case KindRole: return kindOf(i.entry);
    // For "image://thumbs/<corner>/": counted, so a picture that has arrived or changed is asked for again.
    case PictureRole:
        return m_thumbs.has(i.path) ? QStringLiteral("%1/%2").arg(m_stamps.value(i.path)).arg(QLatin1String(i.path.toUtf8().toBase64(QByteArray::Base64UrlEncoding)))
                                    : QString();
    case ReadyRole: return m_thumbs.ready(i.path);
    case TitleRole: {
        QString title;
        return m_tall && i.entry.isDir && core::files::splitYear(i.entry.name, &title, nullptr) ? title : i.entry.name;
    }
    }
    return {};
}

QString PhoneFiles::title() const
{
    if (m_folder.isEmpty()) return QStringLiteral("Files");
    return searching() ? QStringLiteral("Found in %1").arg(folderName(m_folder)) : folderName(m_folder);
}

QString PhoneFiles::folderName(const QString& path) const
{
    if (path != QLatin1String("/")) return path.section(QLatin1Char('/'), -1);
    for (const QVariant& d : m_server.drives())
        if (d.toMap().value(QStringLiteral("path")).toString() == path) return d.toMap().value(QStringLiteral("name")).toString();
    return QStringLiteral("Everything");
}

QString PhoneFiles::placeText() const
{
    if (searching()) return core::fmt::countOf(count(), QStringLiteral("item"), QStringLiteral("items"));
    const QString name = m_server.name();
    return m_free < 0 ? name : QStringLiteral("%1, %2 free").arg(name, core::fmt::size(m_free));
}

QVariantList PhoneFiles::above() const
{
    QVariantList l;
    const QVariantList drives = m_server.drives();
    for (QString p = m_folder; !p.isEmpty() && p != QLatin1String("/");) {
        p = core::parentRemote(p);
        const bool drive = p == QLatin1String("/") || std::any_of(drives.cbegin(), drives.cend(), [&p](const QVariant& d) { return d.toMap().value(QStringLiteral("path")) == p; });
        l << QVariantMap{{QStringLiteral("name"), folderName(p)}, {QStringLiteral("path"), p}, {QStringLiteral("kind"), drive ? QStringLiteral("drive") : QStringLiteral("folder")}};
    }
    return l;
}

bool PhoneFiles::pinned() const { return m_server.profile().pinned.contains(m_folder); }

QVariantList PhoneFiles::places() const
{
    QVariantList l;
    const core::SshProfile p = m_server.profile();
    auto add = [&l](const QString& name, const QString& path, const QString& kind) {
        for (const QVariant& v : l)
            if (v.toMap().value(QStringLiteral("path")) == path) return;
        if (!path.isEmpty()) l << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("path"), path}, {QStringLiteral("kind"), kind}};
    };
    for (const QString& f : p.pinned) add(folderName(f), f, QStringLiteral("folder"));
    add(folderName(p.mediaFolder), p.mediaFolder, QStringLiteral("video"));   // by its own name: it may be a whole drive
    // Every drive the server has now, by itself; the system's own (the folder with everything in it) comes last.
    for (const QVariant& v : m_server.drives()) {
        const QVariantMap d = v.toMap();
        const QString path = d.value(QStringLiteral("path")).toString();
        if (path != QLatin1String("/")) add(d.value(QStringLiteral("name")).toString(), path, QStringLiteral("drive"));
    }
    add(QStringLiteral("Home Folder"), m_server.homeFolder(), QStringLiteral("home"));
    add(folderName(QStringLiteral("/")), QStringLiteral("/"), QStringLiteral("drive"));
    return l;
}

void PhoneFiles::togglePin()
{
    core::SshProfile p = m_server.profile();
    if (p.name.isEmpty() || m_folder.isEmpty()) return;
    const bool was = p.pinned.contains(m_folder);
    if (was) p.pinned.removeAll(m_folder);
    else p.pinned << m_folder;
    m_store.putServer(p, p.name);
    emit placesChanged();
    emit said(was ? QStringLiteral("Taken out of the row at the top.") : QStringLiteral("Pinned to the row at the top."));
}

// ---------------------------------------------------------------------------------------------------------------
// Going around

void PhoneFiles::start()
{
    if (!m_folder.isEmpty()) return refresh();
    const QString media = m_server.profile().mediaFolder;
    const QString first = media.isEmpty() ? m_server.homeFolder() : media;
    load(first.isEmpty() ? QStringLiteral("/") : first, How::Go);   // no home folder: the server has no SFTP, or says why here
}

void PhoneFiles::open(const QString& path) { load(path, How::Go); }
void PhoneFiles::refresh()
{
    if (searching()) return searchBelow();
    load(m_folder, How::Quiet);
}

void PhoneFiles::up()
{
    if (canGoUp()) load(core::parentRemote(m_folder), How::Go);
}

bool PhoneFiles::back()
{
    if (searching() || !m_filter.isEmpty()) {
        endSearch();
        return true;
    }
    if (!m_history.canGoBack()) return false;
    load(m_history.backTarget(), How::Back);
    return true;
}

void PhoneFiles::load(const QString& path, How how)
{
    if (path.isEmpty() || !m_server.isOn()) return;
    struct Listed {
        QList<core::RemoteEntry> entries;
        QString error;
    };
    cancelSearch();
    const int round = ++m_round;
    m_loading = true;
    emit loadingChanged();
    m_server.run<Listed>([path](core::SshSession& s) {
        Listed l;
        s.list(path, &l.entries, &l.error);
        return l;
    }, [this, path, how, round](Listed l) {
        if (round != m_round) return;
        m_loading = false;
        m_error = l.error.isEmpty() ? QString() : QStringLiteral("%1 can't be opened: %2").arg(path, l.error);   // which folder
        if (l.error.isEmpty()) {
            const bool other = path != m_folder;
            if (other) {
                // Up or back: the list then shows the folder it was in.
                m_from = m_folder.startsWith(path == QLatin1String("/") ? path : path + QLatin1Char('/')) ? m_folder : QString();
                if (const qsizetype deeper = m_from.indexOf(QLatin1Char('/'), path == QLatin1String("/") ? 1 : path.size() + 1); deeper > 0)
                    m_from.truncate(deeper);   // (two steps at once: the one of them that's in this folder)
                m_stamps.clear();
                m_history.arrived(m_folder, path, how == How::Back ? core::FolderHistory::Step::Back : core::FolderHistory::Step::Go);
                m_folder = path;
                m_filter.clear();
                m_selected.clear();
                emit filterChanged();
                emit selectionChanged();
            }
            m_searchText.clear();
            m_all.clear();
            for (const core::RemoteEntry& e : l.entries)
                if (e.name != QLatin1String(".") && e.name != QLatin1String("..")) m_all << Item{e, core::joinRemote(path, e.name), {}};
            m_weights.clear();
            if (!m_thumbs.on()) startPictures();
            if (other && m_tall) {
                m_tall = false;
                emit tallChanged();   // said, or rows kept from a folder of films stay in a poster's shape
            }
            lookForPictures();   // what this folder's own list tells is known at once, so the rows start in their right shape
            show();
            emit folderChanged();
            emit placesChanged();
            lookForSpace();
        } else if (path != m_folder && !m_folder.isEmpty()) {
            emit said(QStringLiteral("%1 can't be opened: %2").arg(path.section(QLatin1Char('/'), -1), l.error));
            m_error.clear();
        }
        emit loadingChanged();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Pictures, and what else is told about the folder

void PhoneFiles::startPictures()
{
    if (m_server.isOn()) m_thumbs.start(m_server.connection());
}

void PhoneFiles::lookForPictures()
{
    if (searching()) return;
    QList<core::RemoteEntry> l;
    for (const Item& i : std::as_const(m_all)) l << i.entry;
    m_thumbs.look(m_folder, l);
}

void PhoneFiles::pictureArrived(const QString& path)
{
    ++m_stamps[path];
    const int row = m_rows.value(path, -1);
    if (row < 0) return;
    const core::files::Kind k = core::files::kindOf(m_shown.at(row).entry);
    if (!m_tall && (k == core::files::Kind::Folder || k == core::files::Kind::Video)) {
        m_tall = true;
        emit tallChanged();
        emit dataChanged(index(0), index(int(m_shown.size()) - 1), {TitleRole});
    }
    emit dataChanged(index(row), index(row), {PictureRole, ReadyRole});
}

void PhoneFiles::lookForSpace()
{
    // Not over the first line: the next folder doesn't wait for this.
    SshConnection* c = m_thumbs.line();
    if (!c) return;
    c->run<QString>([folder = m_folder](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(remote::freeSpaceCommand(folder), &out, nullptr, nullptr, &e);
        return QString::fromUtf8(out);
    }, [self = QPointer<PhoneFiles>(this), folder = m_folder](const QString& out) {
        qint64 free = -1, total = 0;
        if (!self || folder != self->m_folder) return;
        if (!remote::parseFreeSpace(out, &free, &total)) free = -1;
        if (free == self->m_free) return;
        self->m_free = free;
        emit self->placeTextChanged();
    });
}

QString PhoneFiles::selectedInfo() const
{
    qint64 bytes = 0;
    int folders = 0, unknown = 0;
    for (const Item& i : chosen()) {
        if (!i.entry.isDir) {
            bytes += i.entry.size;
            continue;
        }
        ++folders;
        const qint64 w = m_weights.value(i.path, -1);
        if (w < 0) ++unknown;
        else bytes += w;
    }
    if (!unknown) return m_selected.isEmpty() ? QString() : core::fmt::size(bytes);
    const QString f = core::fmt::countOf(folders, QStringLiteral("folder"), QStringLiteral("folders"));
    return folders == m_selected.size() ? f : QStringLiteral("%1, %2").arg(f, core::fmt::size(bytes));
}

void PhoneFiles::weighChosen()
{
    SshConnection* c = m_thumbs.line();
    if (!c) return;
    int n = 0;
    for (const Item& i : chosen()) {
        if (!i.entry.isDir || m_weights.contains(i.path)) continue;
        if (++n > 20) return;   // "All" in a folder of hundreds: the server's drives have better things to do
        m_weights.insert(i.path, -1);
        c->run<QString>([path = i.path](core::SshSession& s) {
            QByteArray out;
            QString e;
            s.look(remote::folderSizeCommand(path, 5), &out, nullptr, nullptr, &e);
            return QString::fromUtf8(out);
        }, [self = QPointer<PhoneFiles>(this), path = i.path](const QString& out) {
            qint64 bytes = 0;
            if (!self || !remote::parseFolderSize(out, &bytes)) return;
            self->m_weights.insert(path, bytes);
            if (self->m_selected.contains(path)) emit self->selectionChanged();
        });
    }
}

void PhoneFiles::setGrid(bool on)
{
    if (on == grid()) return;
    m_store.set(QStringLiteral("files_grid"), on);
    emit viewChanged();
}

bool PhoneFiles::stepView(int steps)
{
    // 0: the list, then the pictures from the smallest to the largest.
    const int now = grid() ? kMost - columns() + 1 : 0;
    const int to = qBound(0, now + steps, kMost - kFewest + 1);
    if (to == now) return false;
    m_store.set(QStringLiteral("files_grid"), to > 0);
    if (to > 0) m_store.set(QStringLiteral("files_columns"), kMost - to + 1);
    emit viewChanged();
    return true;
}

void PhoneFiles::show()
{
    QList<Item> shown;
    m_hiddenCount = 0;
    const bool hidden = hiddenFiles();
    for (const Item& i : std::as_const(m_all)) {
        if (!hidden && !searching() && i.entry.name.startsWith(QLatin1Char('.'))) {
            ++m_hiddenCount;
            continue;
        }
        if (!searching() && !m_filter.isEmpty() && !i.entry.name.contains(m_filter, Qt::CaseInsensitive)) continue;
        shown << i;
    }
    const QString by = sortBy();
    std::stable_sort(shown.begin(), shown.end(), [&](const Item& a, const Item& b) {
        if (a.entry.isDir != b.entry.isDir) return a.entry.isDir;
        if (by == QLatin1String("date") && a.entry.modified != b.entry.modified) return a.entry.modified > b.entry.modified;
        if (by == QLatin1String("size") && !a.entry.isDir && a.entry.size != b.entry.size) return a.entry.size > b.entry.size;
        return core::naturalCompare(a.entry.name, b.entry.name) < 0;
    });
    // The same items as before (a look for news): the rows stay, with their pictures and where the list is.
    const bool same = std::ranges::equal(shown, m_shown, {}, &Item::path, &Item::path);
    if (!same) beginResetModel();
    m_shown = shown;
    // What was selected and is gone, isn't selected any more.
    m_rows.clear();
    QSet<QString> there;
    bool tall = false;
    for (int row = 0; row < m_shown.size(); ++row) {
        const Item& i = m_shown.at(row);
        there.insert(i.path);
        m_rows.insert(i.path, row);
        const core::files::Kind k = core::files::kindOf(i.entry);
        tall = tall || ((k == core::files::Kind::Folder || k == core::files::Kind::Video) && m_thumbs.has(i.path));
    }
    const auto before = m_selected.size();
    m_selected.intersect(there);
    // Typing a name to look for doesn't change the shape of what's left.
    const bool shape = tall != m_tall && (tall || m_filter.isEmpty());
    if (shape) m_tall = tall;
    if (!same) endResetModel();
    else if (!m_shown.isEmpty()) emit dataChanged(index(0), index(int(m_shown.size()) - 1));
    if (shape) emit tallChanged();
    emit countChanged();
    emit placeTextChanged();
    if (m_selected.size() != before) emit selectionChanged();
}

void PhoneFiles::setFilter(const QString& f)
{
    if (f == m_filter) return;
    cancelSearch();   // (it was for the text from before)
    m_filter = f;
    emit filterChanged();
    if (!searching()) show();
}

void PhoneFiles::setHiddenFiles(bool on)
{
    m_store.set(QStringLiteral("hidden_files"), on);
    show();
    emit viewChanged();
}

void PhoneFiles::setSortBy(const QString& s)
{
    m_store.set(QStringLiteral("sort"), s);
    show();
    emit viewChanged();
}

void PhoneFiles::searchBelow()
{
    const QString text = m_filter.trimmed().isEmpty() ? m_searchText : m_filter.trimmed();
    if (text.isEmpty() || !m_server.isOn()) return;
    const QString folder = m_folder;
    const bool hidden = hiddenFiles();
    cancelSearch();
    m_finding = std::make_shared<std::atomic_bool>(false);
    const int round = ++m_round;
    constexpr int kLimit = 500;
    m_loading = true;
    emit loadingChanged();
    struct Out {
        QByteArray out;
        QString error;
    };
    m_server.run<Out>([folder, text, hidden, stop = m_finding](core::SshSession& s) {
        Out o;
        QByteArray err;
        int code = 0;
        if (!*stop && s.look(remote::stoppable(remote::searchCommand(folder, text, hidden, kLimit)), &o.out, &err, &code, &o.error, [stop] { return stop->load(); }) && code != 0 && o.out.isEmpty())
            o.error = QStringLiteral("The search didn't work: %1").arg(QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0));
        return o;
    }, [this, folder, text, round](Out o) {
        if (round != m_round) return;
        m_finding.reset();
        m_loading = false;
        emit loadingChanged();
        if (!o.error.isEmpty()) {
            emit said(o.error);
            return;
        }
        m_searchText = text;
        m_all.clear();
        const QList<remote::Found> found = remote::parseSearch(QString::fromUtf8(o.out));
        for (const remote::Found& f : found) {
            core::RemoteEntry e;
            e.name = f.relPath.section(QLatin1Char('/'), -1);
            e.isDir = f.isDir;
            e.isLink = f.isLink;
            e.size = f.size;
            e.modified = f.modified;
            const QString under = f.relPath.contains(QLatin1Char('/')) ? f.relPath.section(QLatin1Char('/'), 0, -2) : QString();
            m_all << Item{e, core::joinRemote(folder, f.relPath), under};
        }
        show();
        emit folderChanged();
        if (found.size() >= kLimit) emit said(QStringLiteral("Only the first %1 are shown.").arg(kLimit));
    });
}

// One still on its way (looking through a big drive takes long): the folder shown stays, and the server can go on with
// the next thing.
void PhoneFiles::cancelSearch()
{
    if (!m_finding) return;
    *m_finding = true;
    m_finding.reset();
    ++m_round;
    m_loading = false;
    emit loadingChanged();
}

void PhoneFiles::endSearch()
{
    cancelSearch();
    const bool was = searching();
    m_searchText.clear();
    m_filter.clear();
    emit filterChanged();
    if (was) {
        m_all.clear();
        show();
        emit folderChanged();
        load(m_folder, How::Quiet);
    } else {
        show();
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Selecting

void PhoneFiles::toggleSelected(int row)
{
    if (row < 0 || row >= m_shown.size()) return;
    const QString p = m_shown.at(row).path;
    if (!m_selected.remove(p)) m_selected.insert(p);
    m_weigh.start();
    emit dataChanged(index(row), index(row), {SelectedRole});
    emit selectionChanged();
}

void PhoneFiles::selectOnly(int row)
{
    m_selected.clear();
    if (row >= 0 && row < m_shown.size()) m_selected.insert(m_shown.at(row).path);
    if (!m_shown.isEmpty()) emit dataChanged(index(0), index(int(m_shown.size()) - 1), {SelectedRole});
    emit selectionChanged();
}

void PhoneFiles::selectAll()
{
    for (const Item& i : std::as_const(m_shown)) m_selected.insert(i.path);
    m_weigh.start();
    if (!m_shown.isEmpty()) emit dataChanged(index(0), index(int(m_shown.size()) - 1), {SelectedRole});
    emit selectionChanged();
}

void PhoneFiles::clearSelection() { selectOnly(-1); }

QList<PhoneFiles::Item> PhoneFiles::chosen() const
{
    QList<Item> l;
    for (const Item& i : m_shown)
        if (m_selected.contains(i.path)) l << i;
    return l;
}

QString PhoneFiles::selectedName() const
{
    const QList<Item> l = chosen();
    return l.size() == 1 ? l.first().entry.name : QString();
}

void PhoneFiles::copyPath()
{
    QStringList paths;
    for (const Item& i : chosen()) paths << i.path;
    if (paths.isEmpty()) paths << m_folder;
    QGuiApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
    // Short: Android 13 and newer show the copied text themselves, in the corner beside this message.
    emit said(paths.size() == 1 ? QStringLiteral("The path was copied.") : QStringLiteral("%1 paths were copied.").arg(paths.size()));
}

// ---------------------------------------------------------------------------------------------------------------
// Doing something with files

void PhoneFiles::setWork(const QString& text, double progress, const QString& info)
{
    m_work = text;
    m_progress = progress;
    m_workInfo = info;
    emit workChanged();
}

void PhoneFiles::setEnded(const QString& why)
{
    if (why == m_ended) return;
    m_ended = why;
    emit endedChanged();
}

QString PhoneFiles::notConnected() const
{
    return m_server.offline() ? QStringLiteral("This phone has no network.") : QStringLiteral("Not connected.");
}

void PhoneFiles::job(const QString& text, const QString& command, const QString& done, std::function<void()> worked)
{
    if (!m_work.isEmpty()) {
        emit said(QStringLiteral("Something is still running. Wait for it, or stop it."));
        return;
    }
    // On the transfers' connection too: a big copy on the server takes long, and the folders go on answering.
    transfer(text, [command](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        QByteArray out, err;
        int code = -1;
        QString error;
        if (!s.exec(remote::stoppable(command), &out, &err, &code, &error, [stop] { return stop->load(); })) return error;
        if (code == 0) return {};
        const QStringList failed = failedOnes(QString::fromUtf8(out));
        QString why = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0);
        if (!why.isEmpty()) why = remote::plainWhy(why);
        return failed.isEmpty() ? (why.isEmpty() ? QStringLiteral("The server gave no reason.") : why) : notDone(failed, why);
    }, done, !worked ? std::function<void()>() : [this, done, worked] {
        worked();
        emit said(done);
        refresh();
    });
}

void PhoneFiles::transfer(const QString& text, std::function<QString(core::SshSession&, std::shared_ptr<std::atomic_bool>)> work, const QString& done,
                          std::function<void()> then, const QString& info)
{
    if (!m_work.isEmpty()) {
        emit said(QStringLiteral("Something is still running. Wait for it, or stop it."));
        return;
    }
    setEnded(QString());
    if (m_server.state() == PhoneServer::State::Connecting) {
        // Android closes the app's connections while its own file chooser is in front: what was chosen waits for the new one.
        setWork(text, -1, QStringLiteral("Connecting…"));
        m_waiting = [this, text, work, done, then, info] { transfer(text, work, done, then, info); };
        return;
    }
    if (!m_server.isOn()) {
        emit said(notConnected());
        return;
    }
    setWork(text, -1, info);
    m_stop = std::make_shared<std::atomic_bool>(false);
    auto stop = m_stop;
    if (!m_side) m_side = std::make_unique<SshConnection>();
    // The same way as the main connection: its address answers now.
    core::SshProfile p = m_server.signInProfile();
    if (m_server.throughTailscale()) p.host.clear();
    const QString hosts = knownHostsFile();
    m_side->run<QString>([work, stop, p, hosts](core::SshSession& s) {
        QString error;
        QByteArray out;
        if (!s.isConnected() || !s.look(QStringLiteral("true"), &out, nullptr, nullptr, &error)) {
            s.disconnect();   // (one that was cut takes no new connection before)
            if (!s.connect(p, QString(), hosts, false, &error)) return error;
        }
        return work(s, stop);
    }, [this, stop, done, then](QString error) {
        const bool underWay = m_progress > 0 || !m_server.isOn();
        setWork(QString());
        if (error.isEmpty() && then) return then();
        // Broken off by itself, maybe with the phone in a pocket: that stays on the screen.
        if (!error.isEmpty() && !*stop && underWay) setEnded(error);
        else emit said(error.isEmpty() ? done : error);
        refresh();
    });
}

void PhoneFiles::stopWork()
{
    if (m_work.isEmpty()) return;
    if (m_waiting) {
        m_waiting = nullptr;
        return setWork(QString());
    }
    *m_stop = true;
    setWork(QStringLiteral("Stopping…"), m_progress, m_workInfo);
}

void PhoneFiles::copy(bool cut)
{
    m_clip.clear();
    m_clipDirs.clear();
    for (const Item& i : chosen()) {
        m_clip << i.path;
        m_clipDirs.insert(i.path, i.entry.isDir);
    }
    m_cut = cut;
    clearSelection();
    emit clipboardChanged();
}

QString PhoneFiles::clipboard() const
{
    if (m_clip.isEmpty()) return {};
    const QString what = m_clip.size() == 1 ? m_clip.first().section(QLatin1Char('/'), -1) : items(int(m_clip.size()));
    return m_cut ? QStringLiteral("Move %1 Here").arg(what) : QStringLiteral("Copy %1 Here").arg(what);
}

void PhoneFiles::forgetClipboard()
{
    m_clip.clear();
    emit clipboardChanged();
}

void PhoneFiles::paste()
{
    if (m_clip.isEmpty() || searching()) return;
    QStringList taken;
    for (const Item& i : std::as_const(m_all)) taken << i.entry.name;
    QList<QPair<QString, QString>> pairs;
    for (const QString& from : std::as_const(m_clip)) {
        const bool here = core::parentRemote(from) == m_folder;
        if (here && m_cut) continue;   // it's here already
        if (m_clipDirs.value(from) && (m_folder + QLatin1Char('/')).startsWith(from + QLatin1Char('/'))) {
            emit said(QStringLiteral("A folder can't go into itself."));
            return;
        }
        QString name = from.section(QLatin1Char('/'), -1);
        if (taken.contains(name)) name = remote::freeName(name, taken, m_clipDirs.value(from), here);
        taken << name;
        pairs << qMakePair(from, core::joinRemote(m_folder, name));
    }
    const bool cut = m_cut;
    if (pairs.isEmpty()) {
        if (cut) forgetClipboard();
        return;
    }
    const QString n = items(int(pairs.size()));
    job(cut ? QStringLiteral("Moving %1…").arg(n) : QStringLiteral("Copying %1…").arg(n),
        cut ? remote::movePairsCommand(pairs) : remote::copyPairsCommand(pairs), cut ? QStringLiteral("Moved %1.").arg(n) : QStringLiteral("Copied %1.").arg(n),
        // What was cut is forgotten once it's moved; else it can be put somewhere again.
        [this, cut, clip = m_clip] { if (cut && m_clip == clip) forgetClipboard(); });
}

void PhoneFiles::duplicate()
{
    QStringList taken;
    for (const Item& i : std::as_const(m_all)) taken << i.entry.name;
    QList<QPair<QString, QString>> pairs;
    for (const Item& i : chosen()) {
        const QString name = remote::freeName(i.entry.name, taken, i.entry.isDir, true);
        taken << name;
        pairs << qMakePair(i.path, core::joinRemote(core::parentRemote(i.path), name));
    }
    clearSelection();
    if (!pairs.isEmpty()) job(QStringLiteral("Copying %1…").arg(items(int(pairs.size()))), remote::copyPairsCommand(pairs), QStringLiteral("Copied."));
}

void PhoneFiles::askName(const Naming& n, const QString& typed, const QString& trouble)
{
    QStringList there;
    if (n.folder == m_folder && !searching())
        for (const Item& i : std::as_const(m_all)) there << i.entry.name;
    m_ask(Question{n.title, n.text, QStringLiteral("text"), typed, {n.yes, QStringLiteral("Cancel")}, false,
                   [there, old = n.old](const QString& now) {
                       const QString name = now.trimmed();
                       if (!old.isEmpty() && name == old) return QString();
                       return there.contains(name) ? kThere : whyNot(name);
                   }, trouble},
          [this, n](int button, const QString& now) {
              const QString name = now.trimmed();
              if (button != 0 || name == n.old) return;
              const QString path = core::joinRemote(n.folder, name);
              m_server.run<QString>([make = n.make, path](core::SshSession& s) { return make(s, path); }, [this, n, name](QString error) {
                  if (!error.isEmpty()) return askName(n, name, error);
                  clearSelection();
                  refresh();
              });
          });
}

void PhoneFiles::rename()
{
    const QList<Item> l = chosen();
    if (l.size() != 1) return;
    const Item i = l.first();
    askName({QStringLiteral("Rename"), {}, QStringLiteral("Rename"), core::parentRemote(i.path), i.entry.name, [from = i.path](core::SshSession& s, const QString& to) {
        QString error;
        core::RemoteEntry there;
        if (to.compare(from, Qt::CaseInsensitive) != 0 && s.stat(to, &there, nullptr)) return kThere;
        return s.rename(from, to, &error) ? QString() : error;
    }}, i.entry.name);
}

void PhoneFiles::trash()
{
    const QList<Item> l = chosen();
    // Off in Settings (the default): there's no Delete on the screen, and nothing else gets through here either.
    if (l.isEmpty() || !m_store.on(QStringLiteral("allow_delete"), false)) return;
    const QString what = l.size() == 1 ? l.first().entry.name : items(int(l.size()));
    QStringList paths;
    for (const Item& i : l) paths << i.path;
    m_ask(Question{QStringLiteral("Move to the Trash?"),
                   QStringLiteral("%1 goes to the server's Trash. The PC app can bring it back (Files, Trash).").arg(what), {}, {},
                   {QStringLiteral("Move to Trash"), QStringLiteral("Cancel")}, true},
          [this, paths](int button, const QString&) {
              if (button != 0) return;
              clearSelection();
              moveToTrash(paths);
          });
}

// Each drive has its own Trash. An item on a drive that has none, and gets none, stays where it is: copying it to another
// drive first is a longer matter, which the PC app asks about.
void PhoneFiles::moveToTrash(const QStringList& paths)
{
    struct Outcome {
        remote::Trashed trashed;
        QStringList failed;
        QString why;
    };
    auto o = std::make_shared<Outcome>();
    transfer(QStringLiteral("Moving to the Trash…"), [paths, o](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        QByteArray out, err;
        int code = -1;
        QString error;
        if (!s.exec(remote::stoppable(remote::trashCommand(paths)), &out, &err, &code, &error, [stop] { return stop->load(); })) return error;
        const QString text = QString::fromUtf8(out);
        o->trashed = remote::parseTrashed(text);
        o->failed = failedOnes(text);
        const QString why = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0);
        o->why = why.isEmpty() ? QString() : remote::plainWhy(why);
        if (code != 0 && code != remote::NoTrash && o->failed.isEmpty()) return o->why.isEmpty() ? QStringLiteral("The server gave no reason.") : o->why;
        return {};
    }, {}, [this, o] {
        refresh();
        const int moved = int(o->trashed.moved.size());
        const QStringList& stayed = o->trashed.stayed;
        const QString there = moved ? QStringLiteral("In the Trash: %1.").arg(items(moved)) : QString();
        const QString failed = o->failed.isEmpty() ? QString() : notDone(o->failed, o->why);
        if (stayed.isEmpty()) {
            emit said(QStringList{failed, there}.join(QLatin1Char(' ')).trimmed());
            return;
        }
        QStringList text{whyItStayed(stayed, o->trashed.why)};
        if (moved || !failed.isEmpty()) text << QStringList{failed, there}.join(QLatin1Char(' ')).trimmed();
        text << (stayed.size() == 1 ? QStringLiteral("The PC app can copy it to another drive's Trash, or delete it for good.")
                                    : QStringLiteral("The PC app can copy them to another drive's Trash, or delete them for good."));
        m_ask(Question{QStringLiteral("No Trash on That Drive"), text.join(QStringLiteral("\n\n")), {}, {}, {QStringLiteral("Close")}}, {});
    });
}

QString PhoneFiles::whyItStayed(const QStringList& paths, const QString& why)
{
    const QString none = why.contains(QLatin1String("No space")) ? QStringLiteral(": the drive is full")
                         : why.contains(QLatin1String("denied")) ? QStringLiteral(": this user may not make folders at its top") : QString();
    if (paths.size() == 1)
        return QStringLiteral("%1 wasn't deleted. Its drive has no Trash, and none could be made there%2.").arg(paths.first().section(QLatin1Char('/'), -1), none);
    return QStringLiteral("%1 weren't deleted. Their drive has no Trash, and none could be made there%2.").arg(items(int(paths.size())), none);
}

void PhoneFiles::properties()
{
    const QList<Item> l = chosen();
    QStringList paths;
    for (const Item& i : l) paths << i.path;
    const bool folder = l.isEmpty() || (l.size() == 1 && l.first().entry.isDir);
    const bool anyFolder = folder || std::any_of(l.cbegin(), l.cend(), [](const Item& i) { return i.entry.isDir; });
    if (paths.isEmpty() && !m_folder.isEmpty()) paths << m_folder;
    if (paths.isEmpty()) return;
    if (paths.size() > 50) paths = paths.mid(0, 50);
    // At once what's known, and the lines that come: the window has its size from the start.
    {
        const auto row = [](const char* a, const QString& b = QStringLiteral("…")) { return QVariantMap{{QStringLiteral("a"), QString::fromLatin1(a)}, {QStringLiteral("b"), b}}; };
        QVariantList rows{row("Where", core::parentRemote(paths.first())), row("Size", QStringLiteral("Counting…")), row("On the Drive")};
        if (anyFolder) rows << row("Inside");
        if (paths.size() == 1) rows << row("Changed") << row("Owner") << row("Permissions");
        rows << row("Free There");
        emit propertiesReady({{QStringLiteral("name"), paths.size() == 1 ? folderName(paths.first()) : items(int(paths.size()))}, {QStringLiteral("rows"), rows},
                              {QStringLiteral("counting"), true}});
    }
    m_server.run<QByteArray>([paths](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(remote::propsCommand(paths), &out, nullptr, nullptr, &e);
        return out;
    }, [this, paths, folder](QByteArray out) {
        const QList<remote::Props> all = remote::parseProps(QString::fromUtf8(out));
        qint64 bytes = 0, disk = 0, files = 0, folders = 0;
        for (const remote::Props& p : all) {
            bytes += p.bytes;
            disk += p.diskBytes;
            files += p.files;
            folders += p.folders;
        }
        QVariantMap m{{QStringLiteral("name"), paths.size() == 1 ? folderName(paths.first()) : items(int(paths.size()))}};
        QVariantList rows;
        auto row = [&rows](const QString& a, const QString& b) {
            if (!b.isEmpty()) rows << QVariantMap{{QStringLiteral("a"), a}, {QStringLiteral("b"), b}};
        };
        if (all.isEmpty()) {
            row(QStringLiteral("Nothing"), QStringLiteral("The server didn't say anything about it."));
        } else {
            const remote::Props& p = all.first();
            row(QStringLiteral("Where"), core::parentRemote(paths.first()));
            row(QStringLiteral("Size"), core::fmt::size(bytes));
            row(QStringLiteral("On the Drive"), core::fmt::size(disk));
            QStringList inside;
            if (files > 0) inside << core::fmt::countOf(files, QStringLiteral("file"), QStringLiteral("files"));
            if (folders > 0) inside << core::fmt::countOf(folders, QStringLiteral("folder"), QStringLiteral("folders"));
            if (inside.isEmpty() && folder) inside << QStringLiteral("Nothing");
            row(QStringLiteral("Inside"), inside.join(QStringLiteral(", ")));
            if (all.size() == 1) {
                if (p.modified.isValid()) row(QStringLiteral("Changed"), core::fmt::moment(p.modified));
                row(QStringLiteral("Owner"), p.group.isEmpty() ? p.owner : QStringLiteral("%1 (group %2)").arg(p.owner, p.group));
                row(QStringLiteral("Permissions"), p.modeText);
                row(QStringLiteral("Link To"), p.linkTarget);
            }
            if (p.freeBytes >= 0) row(QStringLiteral("Free There"), QStringLiteral("%1 of %2").arg(core::fmt::size(p.freeBytes), core::fmt::size(p.diskTotal)));
        }
        m[QStringLiteral("rows")] = rows;
        emit propertiesReady(m);
    });
}

void PhoneFiles::newFolder()
{
    askName({QStringLiteral("New Folder"), {}, QStringLiteral("Create"), m_folder, {}, [](core::SshSession& s, const QString& path) {
        QString error;
        core::RemoteEntry there;
        if (s.stat(path, &there, nullptr)) return kThere;
        return s.makeFolder(path, &error) ? QString() : error;
    }}, {});
}

void PhoneFiles::newFile()
{
    askName({QStringLiteral("New File"), QStringLiteral("An empty text file, to be filled in the editor."), QStringLiteral("Create"), m_folder, {},
             [](core::SshSession& s, const QString& path) {
        // As the shell would make it (the user's own permissions for new files), and never over an existing one.
        QByteArray out, err;
        int code = -1;
        QString error;
        if (!s.exec(QStringLiteral("set -C; : > %1").arg(core::shellQuote(path)), &out, &err, &code, &error)) return error;
        return code == 0 ? QString() : err.contains("xist") || err.contains("overwrite") ? kThere : QString::fromUtf8(err).trimmed();
    }}, {});
}

// ---------------------------------------------------------------------------------------------------------------
// To the server and back

// How far a transfer is: said four times a second, from the transfer's thread.
class PhoneFiles::Meter {
public:
    Meter(QPointer<PhoneFiles> files, std::shared_ptr<std::atomic_bool> stop, qint64 all) : m_files(files), m_stop(std::move(stop)), m_all(all) { m_clock.start(); }
    void start(qint64 done) { m_seen = {{m_clock.elapsed(), done}}; }   // so much was there before: it says nothing about the speed
    void at(const QString& text, qint64 done, bool now = false)
    {
        const qint64 ms = m_clock.elapsed();
        if (!now && m_told >= 0 && ms - m_told < 250) return;
        m_told = ms;
        // The time left from what the last ten seconds brought, counted anew once a second.
        if (m_seen.isEmpty() || ms - m_seen.last().first >= 1000) m_seen << qMakePair(ms, done);
        while (m_seen.size() > 2 && ms - m_seen.first().first > 10000) m_seen.removeFirst();
        if (ms - m_seen.first().first >= 2000 && ms - m_leftSaid >= 1000 && done > m_seen.first().second && done < m_all) {
            m_leftSaid = ms;
            m_left = QStringLiteral(", %1 left").arg(core::fmt::timeLeft(qMax<qint64>(1, (m_all - done) * (ms - m_seen.first().first) / (done - m_seen.first().second) / 1000)));
        }
        const double part = m_all > 0 ? qMin(1.0, double(done) / double(m_all)) : -1;
        const QString info = m_all > 0 ? partOf(qMin(done, m_all), m_all) + (done < m_all ? m_left : QString()) : core::fmt::size(done);
        QMetaObject::invokeMethod(qApp, [files = m_files, stop = m_stop, text, part, info] {
            if (files && !*stop && !files->m_work.isEmpty()) files->setWork(text, part, info);
        }, Qt::QueuedConnection);
    }

private:
    QPointer<PhoneFiles> m_files;
    std::shared_ptr<std::atomic_bool> m_stop;
    qint64 m_all, m_told = -1, m_leftSaid = 0;
    QElapsedTimer m_clock;
    QList<QPair<qint64, qint64>> m_seen;                      // when, how many bytes
    QString m_left;
};

void PhoneFiles::upload(const QList<QUrl>& files)
{
    if (files.isEmpty()) return;
    const QString folder = m_folder;
    QPointer<PhoneFiles> self(this);
    transfer(files.size() == 1 ? QStringLiteral("Uploading %1").arg(nameOf(files.first())) : QStringLiteral("Uploading %1").arg(items(int(files.size()))),
             [files, folder, self](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        QString error;
        QList<core::RemoteEntry> there;
        if (!s.list(folder, &there, &error)) return error;
        QStringList taken;
        for (const core::RemoteEntry& e : std::as_const(there)) taken << e.name;
        QList<Source> sources;
        qint64 all = 0, before = 0;
        for (const QUrl& u : files) {
            sources << sourceOf(u);
            all += sources.last().size;
        }
        Meter meter(self, stop, all);
        for (int n = 0; n < sources.size(); ++n) {
            const Source& f = sources.at(n);
            const QString text = sources.size() == 1 ? QStringLiteral("Uploading %1").arg(f.name)
                                                     : QStringLiteral("Uploading %1, %2 of %3").arg(f.name).arg(n + 1).arg(sources.size());
            // Under a hidden name until it's whole. The half of an earlier try is gone on from, but only when it is the
            // start of this very file.
            const QString half = halfName(f);
            QString part = half;
            qint64 had = 0;
            for (int i = 2; taken.contains(part); ++i) {
                const auto e = std::find_if(there.cbegin(), there.cend(), [&part](const core::RemoteEntry& r) { return r.name == part; });
                if (e != there.cend() && !e->isDir && isStartOf(s, core::joinRemote(folder, part), e->size, f)) {
                    had = e->size;
                    break;
                }
                part = QStringLiteral("%1-%2").arg(half).arg(i);
            }
            const QString path = core::joinRemote(folder, part);
            qint64 arrived = had;
            meter.start(before + had);
            meter.at(text, before + had, true);
            const bool ok = s.upload(f.path, path, [&](qint64 done, qint64) {
                arrived = done;
                meter.at(text, before + done);
                return !*stop;
            }, &error);
            if (!ok) {
                const bool lost = s.lost();
                const QString why = *stop ? QStringLiteral("Stopped.") : lost ? QStringLiteral("The connection was cut.") : error;
                if (!lost && (arrived <= 0 || !f.goesOn)) {   // its own half, which nothing could go on from
                    s.removeFile(path, nullptr);
                    return why;
                }
                if (arrived <= 0) return why;
                if (!f.goesOn) return why + QStringLiteral(" The part that arrived is a hidden file here: %1").arg(part);
                return QStringLiteral("%1 %2%3 are there; sending it again goes on from there.")
                    .arg(why, sources.size() == 1 ? QString() : f.name + QStringLiteral(": "), partOf(arrived, f.size));
            }
            QString name = f.name;
            if (taken.contains(name)) name = remote::freeName(name, taken, false, false);   // never over what's there
            if (!s.rename(path, core::joinRemote(folder, name), &error)) return error;
            taken << name;
            before += f.size;
        }
        return {};
    }, files.size() == 1 ? QStringLiteral("Uploaded.") : QStringLiteral("Uploaded %1.").arg(items(int(files.size()))), {}, QStringLiteral("–"));
}

struct PhoneFiles::Wanted {
    struct File {
        QString path, folder, name;                           // folder: below the phone's own, "" or "Charade (1963)/Extras"
    };
    QList<File> files;
    qint64 bytes = 0;
    QString what;                                             // "Charade (1963)", "2 items"
};

void PhoneFiles::download()
{
    const QList<Item> l = chosen();
    if (l.isEmpty()) return;
    auto w = std::make_shared<Wanted>();
    w->what = l.size() == 1 ? l.first().entry.name : items(int(l.size()));
    clearSelection();
    // First what there is, with everything in the folders: how much it is decides whether it's asked about.
    transfer(QStringLiteral("Looking at %1").arg(w->what), [l, w](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        constexpr int kMostFiles = 5000;
        QList<QPair<QString, QString>> folders;               // on the server, on the phone
        QStringList taken;
        for (const Item& i : l) {
            // Each folder one of its own on the phone: a search finds "Season 1" of many shows, and one of that name may
            // be there from before.
            QString as = i.entry.name;
            const auto there = [&](const QString& n) { return taken.contains(n, Qt::CaseInsensitive) || saved_files::hasFolder(n); };
            for (QStringList tried{as}; i.entry.isDir && there(as); tried << as) as = remote::freeName(i.entry.name, tried, true, false);
            if (i.entry.isDir) taken << as, folders << qMakePair(i.path, as);
            else w->files << Wanted::File{i.path, {}, i.entry.name}, w->bytes += i.entry.size;
        }
        while (!folders.isEmpty()) {
            if (*stop) return QStringLiteral("Stopped.");
            const auto [path, as] = folders.takeFirst();
            QList<core::RemoteEntry> inside;
            QString error;
            if (!s.list(path, &inside, &error)) return QStringLiteral("%1 can't be opened: %2").arg(path, error);
            for (const core::RemoteEntry& e : std::as_const(inside)) {
                if (e.name == QLatin1String(".") || e.name == QLatin1String("..")) continue;
                const QString p = core::joinRemote(path, e.name);
                if (!e.isDir) w->files << Wanted::File{p, as, e.name}, w->bytes += e.size;
                else if (!e.isLink) folders << qMakePair(p, as + QLatin1Char('/') + e.name);   // (a link may lead back up)
            }
            if (w->files.size() > kMostFiles) return QStringLiteral("That's more than %1 files: too many for one download.").arg(core::fmt::count(kMostFiles));
        }
        return {};
    }, {}, [this, w] {
        if (*m_stop) {   // pressed as the looking ended
            emit said(QStringLiteral("Stopped."));
            return;
        }
        if (w->files.isEmpty()) {
            emit said(QStringLiteral("There are no files in it."));
            return;
        }
        const qint64 free = saved_files::freeSpace();
        const QString size = core::fmt::size(w->bytes), room = core::fmt::size(free);
        if (free > 0 && w->bytes > free - 200LL * 1000 * 1000) {
            emit said(QStringLiteral("There's no room for it: %1, and this phone has %2 free.").arg(size, room));
            return;
        }
        if (w->bytes < 1000LL * 1000 * 1000) return fetch(w);
        m_ask(Question{QStringLiteral("Download %1?").arg(size),
                       QStringLiteral("%1, %2. This phone has %3 free.").arg(w->what, core::fmt::countOf(w->files.size(), QStringLiteral("file"), QStringLiteral("files")), room),
                       {}, {}, {QStringLiteral("Download"), QStringLiteral("Cancel")}},
              [this, w](int button, const QString&) {
                  if (button == 0) fetch(w);
              });
    });
}

void PhoneFiles::fetch(std::shared_ptr<Wanted> w)
{
    const QString text = QStringLiteral("Downloading %1").arg(w->what);
    QPointer<PhoneFiles> self(this);
    transfer(text, [w, self, text](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        qint64 done = 0;
        int whole = 0;
        Meter meter(self, stop, w->bytes);
        meter.start(0);
        meter.at(text, 0, true);
        for (const Wanted::File& f : std::as_const(w->files)) {
            QString error, made;
            QFile out;
            if (!saved_files::create(&out, f.folder, f.name, &made, &error)) return error;
            bool ok = s.read(f.path, 0, [&](const char* bytes, qint64 n) {
                if (*stop) return false;
                if (out.write(bytes, n) != n) {
                    error = QStringLiteral("The phone couldn't write it: %1").arg(out.errorString());
                    return false;
                }
                done += n;
                meter.at(text, done);
                return true;
            }, &error);
            if (ok && !out.flush()) {
                error = QStringLiteral("The phone couldn't write it: %1").arg(out.errorString());
                ok = false;
            }
            out.close();
            if (!ok) {
                saved_files::remove(made);   // its half
                const QString kept = whole ? QStringLiteral(" What was whole by then is in the phone's Download folder.") : QString();
                return (*stop ? QStringLiteral("Stopped.") : QStringLiteral("%1: %2").arg(f.name, error)) + kept;
            }
            saved_files::finish(made);
            ++whole;
        }
        return {};
    }, {}, [this, w] { emit said(QStringLiteral("In the phone's Download folder, under Packrat: %1").arg(w->what)); }, QStringLiteral("–"));
}

void PhoneFiles::saveToPhone(const QUrl& to)
{
    const QList<Item> l = chosen();
    if (l.size() != 1 || l.first().entry.isDir || !to.isValid()) return;
    const Item item = l.first();
    clearSelection();
    const QString target = to.isLocalFile() ? to.toLocalFile() : to.toString();
    const qint64 free = saved_files::freeSpace();
    if (free > 0 && item.entry.size > free) {
        emit said(QStringLiteral("There's no room for it: %1, and this phone has %2 free.").arg(core::fmt::size(item.entry.size), core::fmt::size(free)));
        return;
    }
    const QString text = QStringLiteral("Saving %1").arg(item.entry.name);
    QPointer<PhoneFiles> self(this);
    transfer(text, [item, target, self, text](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        QString error;
        core::RemoteEntry info;
        if (!s.stat(item.path, &info, &error)) return error;
        QFile out(target);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QStringLiteral("The phone couldn't write it: %1").arg(out.errorString());
        qint64 done = 0;
        Meter meter(self, stop, info.size);
        meter.start(0);
        meter.at(text, 0, true);
        bool ok = s.read(item.path, 0, [&](const char* bytes, qint64 n) {
            if (*stop) return false;
            if (out.write(bytes, n) != n) {
                error = QStringLiteral("The phone couldn't write it: %1").arg(out.errorString());
                return false;
            }
            done += n;
            meter.at(text, done);
            return true;
        }, &error);
        if (ok && !out.flush()) {
            error = QStringLiteral("The phone couldn't write it: %1").arg(out.errorString());
            ok = false;
        }
        out.close();
        if (ok && done < info.size) {
            error = QStringLiteral("Only a part of it came.");
            ok = false;
        }
        if (ok) return {};
        // Its half goes, so it's never taken for the whole file.
        const QString half = out.remove() ? QString() : QStringLiteral(" A part of it is still there: delete it.");
        return (*stop ? QStringLiteral("Stopped.") : error) + half;
    // The name it really has: Android gives another one when there is a file of that name.
    }, QStringLiteral("Saved on the phone: %1").arg(nameOf(to)), {}, QStringLiteral("–"));
}
