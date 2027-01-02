#include "PhoneFiles.h"

#include "core/MediaFolders.h"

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
QString whatIn(const UnfinishedUpload& u) { return u.files.size() == 1 ? u.files.first().name : items(int(u.files.size())); }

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
    QString trouble;                                          // why it can't be read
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
    } else {
        f.trouble = in.errorString();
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
        goOnUploading();
        if (m_folder.isEmpty()) return;   // the Files screen wasn't open yet
        startPictures();
        lookForPictures();
        if (!m_error.isEmpty() && !m_loading) refresh();   // it couldn't be read while the connection was broken
    });
    connect(&server, &PhoneServer::changed, this, [this] {
        if (!m_server.isOn()) m_thumbs.stop();
        lockTurned();
        connectionChanged();
        emit placeTextChanged();
    });
    m_next.setSingleShot(true);
    connect(&m_next, &QTimer::timeout, this, [this] {
        if (m_now && m_resting && m_server.isOn() && !m_server.offline()) run();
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
        // A transfer with the server before: it ends with its connection (m_side), and says nothing any more. An upload goes
        // on when that server is used again.
        *m_stop = true;
        if (m_now && m_resting && m_now->left) m_now->left();
        m_now = nullptr;
        m_resting = m_wasOn = false;
        m_next.stop();
        m_server.keepTrying(false);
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
    if (m_now && m_resting && m_now->left) m_now->left();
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
    for (const core::MediaFolder& m : p.media()) add(core::mediafolders::title(m.path, p.mediaPaths()), m.path, QStringLiteral("video"));   // by its own name: it may be a whole drive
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
        const bool noMedia = l.error == QLatin1String("No such file or folder.") && m_server.profile().mediaPaths().contains(path);
        if (noMedia) m_error = QStringLiteral("The media folder %1 isn't on the server. Another one can be set under Servers, Edit.").arg(path);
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
            emit said(noMedia ? m_error : QStringLiteral("%1 can't be opened: %2").arg(path.section(QLatin1Char('/'), -1), l.error));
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

bool PhoneFiles::isPicture(const QString& name) const { return core::files::isPicture(name); }

QStringList PhoneFiles::pictures() const
{
    QStringList l;
    for (const Item& i : std::as_const(m_shown))
        if (!i.entry.isDir && isPicture(i.entry.name)) l << i.path;
    return l;
}

qint64 PhoneFiles::sizeOf(const QString& path) const
{
    const int row = rowOf(path);
    return row < 0 || row >= m_shown.size() ? -1 : m_shown.at(row).entry.size;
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
    m_waiting.clear();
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
    change(text, [command](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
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

void PhoneFiles::change(const QString& text, std::function<QString(core::SshSession&, std::shared_ptr<std::atomic_bool>)> work, const QString& done,
                        std::function<void()> then)
{
    if (!m_server.mayChange()) return;
    auto t = std::make_shared<Transfer>();
    t->changes = true;
    t->text = text;
    t->done = done;
    t->work = [work](core::SshSession& s, Transfer& t) { return work(s, t.stop); };
    t->then = std::move(then);
    begin(t);
}

void PhoneFiles::begin(Work t)
{
    auto notBegun = qScopeGuard([&t] { if (t->over) t->over(); });
    if (!m_work.isEmpty()) {
        emit said(QStringLiteral("Something is still running. Wait for it, or stop it."));
        return;
    }
    setEnded(QString());
    // Android closes the app's connections while its own file chooser is in front: what was chosen waits for the new one.
    const bool waits = m_server.state() == PhoneServer::State::Connecting || (t->goesOn && !m_server.isOn() && m_server.tryingAgain());
    if (!m_server.isOn() && !waits) {
        emit said(notConnected());
        return;
    }
    m_now = t;
    m_stop = t->stop;
    m_soFar.clear();
    m_about.clear();
    setWork(t->text, -1, t->info);
    notBegun.dismiss();
    if (waits) rest();
    else run();
}

void PhoneFiles::run()
{
    const Work t = m_now;
    m_resting = false;
    m_next.stop();
    t->begun = true;
    t->movedBefore = t->moved;
    if (m_waiting.isEmpty()) setWork(m_work, m_progress, t->info);   // (after a break it's still said to wait until there is a connection)
    if (!m_side) m_side = std::make_unique<SshConnection>();
    // The same way as the main connection: its address answers now.
    core::SshProfile p = m_server.signInProfile();
    if (m_server.throughTailscale()) p.host.clear();
    const QString hosts = knownHostsFile();
    struct End {
        QString error;
        bool cut, connected = true;
    };
    QPointer<PhoneFiles> self(this);
    m_side->run<End>([t, p, hosts, self](core::SshSession& s) {
        QString error;
        QByteArray out;
        if (!s.isConnected() || s.lost() || !s.look(QStringLiteral("true"), &out, nullptr, nullptr, &error)) {
            s.disconnect();   // (one that was cut takes no new connection before)
            auto key = core::SshSession::HostKey::Known;
            if (!s.connect(p, QString(), hosts, false, &error, &key)) return End{error, !s.refused() && key == core::SshSession::HostKey::Known, false};
        }
        QMetaObject::invokeMethod(qApp, [self, t] {
            if (self && self->m_now == t && !self->m_waiting.isEmpty()) self->setWork(self->m_work, self->m_progress, self->m_soFar.isEmpty() ? t->info : self->m_soFar);
        }, Qt::QueuedConnection);
        error = t->work(s, *t);
        return End{error, !error.isEmpty() && s.lost()};
    }, [this, t](End e) {
        if (t != m_now) return;   // another server is in use by now
        if (*t->stop && !e.connected) {   // stopped while it was being connected again: `work` didn't run to say so
            m_resting = true;
            return finish(QStringLiteral("Stopped."));
        }
        // Without a network a file in a cloud can't be read either: what is wrong shows when there is one again.
        if (!e.error.isEmpty() && t->goesOn && !*t->stop && (e.cut || m_server.offline())) rest();
        else finish(e.error);
    });
}

void PhoneFiles::rest()
{
    constexpr int kPauses[] = {1000, 2000, 5000, 10000, 20000, 30000};
    const Work t = m_now;
    m_resting = true;
    if (t->moved != t->movedBefore) t->tries = 0;
    showWait();
    if (!t->goesOn) return;
    m_server.keepTrying(true);
    if (!m_server.isOn()) return connectionChanged();   // (the server may have refused it meanwhile)
    // Only this connection broke, or it's the first to notice: the other one is looked at.
    m_next.start(kPauses[qMin(t->tries++, int(std::size(kPauses)) - 1)]);
    m_server.look();
}

void PhoneFiles::showWait()
{
    const QString wait = m_server.offline() ? QStringLiteral("Waiting for the network…") : m_now->begun ? QStringLiteral("Waiting for the connection…") : QString();
    const QString info = wait.isEmpty() ? QStringLiteral("Connecting…")
                       : m_soFar.isEmpty() ? m_about : m_about.isEmpty() ? m_soFar : m_soFar + QStringLiteral(", ") + m_about;
    if (wait == m_waiting && info == m_workInfo) return;
    m_waiting = wait;
    m_workInfo = info;
    emit workChanged();
}

// The server's connection, or the phone's network, came or went.
void PhoneFiles::connectionChanged()
{
    const bool on = m_server.isOn(), offline = m_server.offline();
    const bool nowOn = on && !std::exchange(m_wasOn, on), backAgain = !offline && std::exchange(m_wasOffline, offline);
    const Work t = m_now;
    if (!t) {
        if (nowOn && m_side) m_side->cut();   // it broke as well, most likely: the next transfer doesn't try it for half a minute first
        return;
    }
    if (!m_resting) {
        if (offline && t->goesOn && !*t->stop) showWait();   // (said at once; if the network was gone for a moment only, it just goes on)
        // No network: it's cut now, not when its connection has waited long enough.
        if (offline && m_server.state() == PhoneServer::State::Failed && m_side) return m_side->cut();
        // The server had to be connected anew. If nothing gets through here either, this one is as dead.
        if (nowOn && t->goesOn)
            QTimer::singleShot(4000, this, [this, t, moved = t->moved.load()] {
                if (t == m_now && !m_resting && t->moved == moved && m_side) m_side->cut();
            });
        return;
    }
    if (on) {
        if (offline) return showWait();
        if (nowOn || backAgain) t->tries = 0;
        if (nowOn || backAgain || !m_next.isActive()) return run();
    } else if (m_server.state() != PhoneServer::State::Connecting && !(t->goesOn && m_server.tryingAgain())) {
        return finish(m_server.offline() || m_server.error().isEmpty() ? notConnected() : m_server.error());
    }
    showWait();
}

void PhoneFiles::finish(const QString& error)
{
    const Work t = std::exchange(m_now, nullptr);
    const bool underWay = m_progress > 0 || t->moved > 0 || !m_server.isOn();
    const QString left = std::exchange(m_resting, false) && t->left ? t->left() : QString();
    m_next.stop();
    m_server.keepTrying(false);
    setWork(QString());
    if (t->over) t->over();
    if (error.isEmpty() && t->then) {
        t->then();
        return goOnUploading();
    }
    const QString why = left.isEmpty() ? error : error + QLatin1Char(' ') + left;
    // Broken off by itself, maybe with the phone in a pocket: that stays on the screen.
    if (!error.isEmpty() && !*t->stop && underWay) setEnded(why);
    else emit said(error.isEmpty() ? t->done : why);
    refresh();
    goOnUploading();
}

void PhoneFiles::stopWork()
{
    const Work t = m_now;
    if (!t || *t->stop) return;
    *t->stop = true;
    if (m_resting) {
        if (t->begun) return finish(QStringLiteral("Stopped."));
        // Nothing of it was sent yet
        m_now = nullptr;
        m_resting = false;
        m_next.stop();
        m_server.keepTrying(false);
        setWork(QString());
        if (t->over) t->over();
        return;
    }
    setWork(QStringLiteral("Stopping…"), m_progress, m_soFar);
    // A connection that hangs doesn't hold it up. (What the server does by itself is stopped there, and takes its time.)
    if (t->goesOn)
        QTimer::singleShot(3000, this, [this, t] {
            if (t == m_now && m_side) m_side->cut();
        });
}

void PhoneFiles::copy(bool cut)
{
    if (!m_server.mayChange()) return;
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

// The whole server, the user's own home and the system's folders: never moved, renamed or put in the Trash, as on the PC.
bool PhoneFiles::staysPut(const QStringList& paths, const QString& verb)
{
    for (const QString& p : paths) {
        const QString why = remote::staysPut(p, m_server.homeFolder());
        if (why.isEmpty()) continue;
        emit said(QStringLiteral("%1 can't be %2 here. %3").arg(p.section(QLatin1Char('/'), -1).isEmpty() ? p : p.section(QLatin1Char('/'), -1), verb, why));
        return true;
    }
    return false;
}

void PhoneFiles::paste()
{
    if (m_clip.isEmpty() || searching() || !m_server.mayChange() || (m_cut && staysPut(m_clip, QStringLiteral("moved")))) return;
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
    if (!m_server.mayChange()) return;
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
    if (!m_server.mayChange()) return;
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
    if (staysPut({i.path}, QStringLiteral("renamed"))) return;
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
    if (l.isEmpty() || !m_store.on(QStringLiteral("allow_delete"), false) || !m_server.mayChange()) return;
    const QString what = l.size() == 1 ? l.first().entry.name : items(int(l.size()));
    QStringList paths;
    for (const Item& i : l) paths << i.path;
    if (staysPut(paths, QStringLiteral("moved to the Trash"))) return;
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
    change(QStringLiteral("Moving to the Trash…"), [paths, o](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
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
    Meter(QPointer<PhoneFiles> files, Transfer& t, qint64 all) : m_files(files), m_transfer(t), m_all(all) { m_clock.start(); }
    // So much was there before: it says nothing about the speed. about: the file, for the time it waits.
    void start(qint64 done, const QString& about) { m_seen = {{m_clock.elapsed(), done}}, m_about = about; }
    void at(const QString& text, qint64 done, bool now = false)
    {
        if (!now) ++m_transfer.moved;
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
        const QString soFar = m_all > 0 ? partOf(qMin(done, m_all), m_all) : core::fmt::size(done);
        const QString info = done < m_all ? soFar + m_left : soFar;
        QMetaObject::invokeMethod(qApp, [files = m_files, stop = m_transfer.stop, text, part, info, soFar, about = m_about] {
            if (!files || *stop || files->m_work.isEmpty()) return;
            files->m_soFar = soFar;
            files->m_about = about;
            files->setWork(text, part, info);
        }, Qt::QueuedConnection);
    }

private:
    QPointer<PhoneFiles> m_files;
    Transfer& m_transfer;
    qint64 m_all, m_told = -1, m_leftSaid = 0;
    QElapsedTimer m_clock;
    QList<QPair<qint64, qint64>> m_seen;                      // when, how many bytes
    QString m_left, m_about;
};

void PhoneFiles::upload(const QList<QUrl>& files)
{
    if (files.isEmpty() || !m_server.mayChange()) return;
    UnfinishedUpload u;
    u.server = m_store.current();
    u.folder = m_folder;
    for (const QUrl& f : files) u.files << UnfinishedUpload::File{f.toString(QUrl::FullyEncoded), nameOf(f), -1};
    u.id = m_store.rememberUpload(u);
    send(u, false);
}

void PhoneFiles::goOnUploading()
{
    if (!m_work.isEmpty() || !m_server.isOn()) return;
    const UnfinishedUpload u = m_store.unfinishedUpload();
    if (!u.id) return;
    if (const QString why = m_server.readOnly(); !why.isEmpty()) {
        // Said once; the Files screen shows it for as long as it's so.
        if (std::exchange(m_heldSaid, u.id) != u.id) emit said(QStringLiteral("The upload of %1 waits: %2").arg(whatIn(u), why));
        return;
    }
    emit said(QStringLiteral("The upload of %1 goes on.").arg(whatIn(u)));
    send(u, true);
}

void PhoneFiles::lockTurned()
{
    const QString name = m_server.name();
    const bool on = !m_server.readOnly().isEmpty(), same = name == std::exchange(m_lockOf, name), turned = on != std::exchange(m_locked, on);
    if (same && turned && on && m_now && m_now->changes && m_resting) {
        // An upload that waited for the connection is put aside, not given up: it's still in the store. (A download goes on.)
        *m_now->stop = true;
        m_heldSaid = m_store.unfinishedUpload().id;   // what is said about the lock is enough
        m_now = nullptr;
        m_resting = false;
        m_next.stop();
        m_server.keepTrying(false);
        setWork(QString());
    }
    if (same && turned && !on) goOnUploading();
    showHeld();
}

void PhoneFiles::showHeld()
{
    const UnfinishedUpload u = m_locked ? m_store.unfinishedUpload() : UnfinishedUpload();
    const QString now = u.id ? QStringLiteral("The upload of %1 waits").arg(whatIn(u)) : QString();
    if (now == m_held) return;
    m_held = now;
    emit heldChanged();
}

void PhoneFiles::giveUpHeld()
{
    if (m_held.isEmpty()) return;
    m_store.forgetUpload(m_store.unfinishedUpload().id);
    showHeld();
    emit said(QStringLiteral("Stopped."));
}

void PhoneFiles::send(const UnfinishedUpload& u, bool again)
{
    // Where it is. After a cut the work below begins again with it: what is whole on the server isn't sent a second time.
    struct File {
        Source source;                                        // as it was when it was chosen
        QUrl from;
        QString address, part, as;                            // its names on the server, before and after it's whole
    };
    struct State {
        QList<File> files;
        qint64 all = 0, before = 0, arrived = 0;              // before: the files that are whole. arrived: of the one under way
        int n = 0;
        bool looked = false;
    };
    auto st = std::make_shared<State>();
    for (const UnfinishedUpload::File& f : u.files) {
        File x;
        x.from = QUrl(f.address);
        x.address = f.address;
        x.source.name = f.name.isEmpty() ? QStringLiteral("Upload") : f.name;
        x.source.size = f.size;
        st->files << x;
    }
    const int count = int(st->files.size());
    const QString what = whatIn(u);
    auto t = std::make_shared<Transfer>();
    t->changes = true;
    t->text = QStringLiteral("Uploading %1").arg(what);
    t->info = QStringLiteral("–");
    t->done = count == 1 && !again ? QStringLiteral("Uploaded.") : QStringLiteral("Uploaded %1.").arg(what);
    t->goesOn = true;
    t->over = [this, id = u.id] { m_store.forgetUpload(id); };
    t->left = [st, count] {
        if (st->n >= count || st->arrived <= 0) return QString();
        const File& f = st->files.at(st->n);
        if (!f.source.goesOn) return QStringLiteral("The part that arrived is a hidden file here: %1").arg(f.part);
        return QStringLiteral("%1%2 are there; sending it again goes on from there.").arg(count == 1 ? QString() : f.source.name + QStringLiteral(": "), partOf(st->arrived, f.source.size));
    };
    QPointer<PhoneFiles> self(this);
    t->work = [st, count, again, folder = u.folder, id = u.id, self, left = t->left](core::SshSession& s, Transfer& t) -> QString {
        QString error;
        // Asked each time: after a cut only the server knows how much arrived.
        QList<core::RemoteEntry> there;
        if (!s.list(folder, &there, &error)) return QStringLiteral("%1 can't be opened: %2").arg(folder, error);
        QStringList taken;
        for (const core::RemoteEntry& e : std::as_const(there)) taken << e.name;
        const auto entry = [&there](const QString& name) {
            const auto e = std::find_if(there.cbegin(), there.cend(), [&name](const core::RemoteEntry& r) { return r.name == name && !r.isDir; });
            return e == there.cend() ? nullptr : &*e;
        };
        const int begun = st->n;
        const bool first = !std::exchange(st->looked, true);
        if (first) {
            QList<qint64> sizes;
            for (File& f : st->files) {
                Source now = sourceOf(f.from);
                now.name = f.source.name;
                if (f.source.size >= 0) now.size = f.source.size;   // of an earlier run: if it's another one now, that's said below
                f.source = now;
                st->all += now.size;
                sizes << now.size;
            }
            QMetaObject::invokeMethod(qApp, [self, id, sizes] {
                if (self) self->m_store.setUploadSizes(id, sizes);
            }, Qt::QueuedConnection);
        }
        Meter meter(self, t, st->all);
        for (; st->n < count; ++st->n) {
            File& f = st->files[st->n];
            st->arrived = 0;
            const QString& name = f.source.name;
            const QString text = count == 1 ? QStringLiteral("Uploading %1").arg(name) : QStringLiteral("Uploading %1, %2 of %3").arg(name).arg(st->n + 1).arg(count);
            const Source now = sourceOf(f.from);
            if (!now.trouble.isEmpty())
                return again || !first || st->n > begun ? QStringLiteral("%1 can't be read any more, so the upload ended. (%2)").arg(name, now.trouble)
                                                        : QStringLiteral("%1 can't be read: %2").arg(name, now.trouble);
            if (now.size != f.source.size || now.changed != f.source.changed)
                return QStringLiteral("%1 was changed on the phone meanwhile, so the upload ended. Send it again.").arg(name);
            // Under a hidden name until it's whole. The half of an earlier try is gone on from, but only when it is the
            // start of this very file.
            const QString half = halfName(f.source);
            const bool own = !f.part.isEmpty() || again;      // the half is this upload's own
            QString part = f.part.isEmpty() ? half : f.part;
            qint64 had = 0;
            for (int i = 2; taken.contains(part); ++i) {
                const core::RemoteEntry* e = entry(part);
                if (e && isStartOf(s, core::joinRemote(folder, part), e->size, f.source)) {
                    had = e->size;
                    break;
                }
                if (s.lost()) return QStringLiteral("The connection was cut.");
                if (e && own && (part == f.part || part == half)) {   // nothing goes on from it: from the start again
                    if (!s.removeFile(core::joinRemote(folder, part), &error)) return error;
                    break;
                }
                part = QStringLiteral("%1-%2").arg(half).arg(i);
            }
            f.part = part;
            const QString path = core::joinRemote(folder, part);
            // Cut just as it got its real name: then it's whole, and only the answer was lost.
            const auto wholeAs = [&](const QString& as) {
                const core::RemoteEntry* e = as.isEmpty() || had > 0 ? nullptr : entry(as);
                return e && e->size == f.source.size && (as == f.as || isStartOf(s, core::joinRemote(folder, as), e->size, f.source));
            };
            if (!wholeAs(f.as) && !(again && wholeAs(name))) {
                if (s.lost()) return QStringLiteral("The connection was cut.");
                st->arrived = had;
                meter.start(st->before + had, name);
                meter.at(text, st->before + had, true);
                const bool ok = s.upload(f.source.path, path, [&](qint64 done, qint64) {
                    st->arrived = done;
                    meter.at(text, st->before + done);
                    return !*t.stop;
                }, &error);
                if (!ok) {
                    const bool lost = s.lost();
                    const QString why = *t.stop ? QStringLiteral("Stopped.") : lost ? QStringLiteral("The connection was cut.") : error;
                    if (lost && !*t.stop) return why;         // it waits, and goes on
                    if (!lost && (st->arrived <= 0 || !f.source.goesOn)) {   // its own half, which nothing could go on from
                        s.removeFile(path, nullptr);
                        return why;
                    }
                    return QStringList{why, left()}.join(QLatin1Char(' ')).trimmed();
                }
                f.as = taken.contains(name) ? remote::freeName(name, taken, false, false) : name;   // never over what's there
                if (!s.rename(path, core::joinRemote(folder, f.as), &error)) return error;
                taken << f.as;
            }
            st->before += f.source.size;
            QMetaObject::invokeMethod(qApp, [self, id, address = f.address] {
                if (self) self->m_store.uploadedFile(id, address);
            }, Qt::QueuedConnection);
        }
        return {};
    };
    begin(t);
}

struct PhoneFiles::Wanted {
    struct File {
        QString path, folder, name;                           // folder: below the phone's own, "" or "Charade (1963)/Extras"
        qint64 size = 0;
        QDateTime modified;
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
    auto t = std::make_shared<Transfer>();
    t->text = QStringLiteral("Looking at %1").arg(w->what);
    t->goesOn = true;
    t->work = [l, w](core::SshSession& s, Transfer& t) -> QString {
        constexpr int kMostFiles = 5000;
        w->files.clear();                                     // (after a cut: from the start, it doesn't take long)
        w->bytes = 0;
        QList<QPair<QString, QString>> folders;               // on the server, on the phone
        QStringList taken;
        for (const Item& i : l) {
            // Each folder one of its own on the phone: a search finds "Season 1" of many shows, and one of that name may
            // be there from before.
            QString as = i.entry.name;
            const auto there = [&](const QString& n) { return taken.contains(n, Qt::CaseInsensitive) || saved_files::hasFolder(n); };
            for (QStringList tried{as}; i.entry.isDir && there(as); tried << as) as = remote::freeName(i.entry.name, tried, true, false);
            if (i.entry.isDir) taken << as, folders << qMakePair(i.path, as);
            else w->files << Wanted::File{i.path, {}, i.entry.name, i.entry.size, i.entry.modified}, w->bytes += i.entry.size;
        }
        while (!folders.isEmpty()) {
            if (*t.stop) return QStringLiteral("Stopped.");
            const auto [path, as] = folders.takeFirst();
            QList<core::RemoteEntry> inside;
            QString error;
            if (!s.list(path, &inside, &error)) return QStringLiteral("%1 can't be opened: %2").arg(path, error);
            for (const core::RemoteEntry& e : std::as_const(inside)) {
                if (e.name == QLatin1String(".") || e.name == QLatin1String("..")) continue;
                const QString p = core::joinRemote(path, e.name);
                if (!e.isDir) w->files << Wanted::File{p, as, e.name, e.size, e.modified}, w->bytes += e.size;
                else if (!e.isLink) folders << qMakePair(p, as + QLatin1Char('/') + e.name);   // (a link may lead back up)
            }
            if (w->files.size() > kMostFiles) return QStringLiteral("That's more than %1 files: too many for one download.").arg(core::fmt::count(kMostFiles));
        }
        return {};
    };
    t->then = [this, w] {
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
    };
    begin(t);
}

namespace {
// A file of the server on its way into one of the phone's. It stays open when the connection is cut, and goes on then.
struct Coming {
    QFile out;
    qint64 got = 0;
};
// What went wrong, or nothing. at: so much is there.
QString receive(core::SshSession& s, const QString& path, Coming& c, const std::atomic_bool& stop, const std::function<void(qint64)>& at)
{
    QString error;
    const auto notWritten = [&c] { return QStringLiteral("The phone couldn't write it: %1").arg(c.out.errorString()); };
    const bool ok = s.read(path, c.got, [&](const char* bytes, qint64 n) {
        if (stop) return false;
        if (c.out.write(bytes, n) != n) {
            error = notWritten();
            return false;
        }
        c.got += n;
        at(c.got);
        return true;
    }, &error);
    if (ok && !c.out.flush()) return notWritten();
    return ok ? QString() : stop ? QStringLiteral("Stopped.") : error.isEmpty() ? QStringLiteral("It couldn't be read.") : error;
}
// Whether the file on the server is still the one that a part of came.
bool stillThatOne(core::SshSession& s, const QString& path, qint64 size, const QDateTime& modified)
{
    core::RemoteEntry e;
    return s.stat(path, &e, nullptr) && e.size == size && e.modified == modified;
}
}  // namespace

void PhoneFiles::fetch(std::shared_ptr<Wanted> w)
{
    struct State {
        std::unique_ptr<Coming> file;                         // the one under way
        QString made;
        qint64 before = 0;                                    // in the files that are whole
        int n = 0;
    };
    auto st = std::make_shared<State>();
    auto t = std::make_shared<Transfer>();
    t->text = QStringLiteral("Downloading %1").arg(w->what);
    t->info = QStringLiteral("–");
    t->goesOn = true;
    const auto drop = [st] {
        if (!st->file) return;
        st->file.reset();
        saved_files::remove(st->made);   // its half
    };
    t->left = [st, drop] {
        drop();
        return st->n ? QStringLiteral("What was whole by then is in the phone's Download folder.") : QString();
    };
    QPointer<PhoneFiles> self(this);
    t->work = [w, st, self, drop, left = t->left, text = t->text](core::SshSession& s, Transfer& t) -> QString {
        Meter meter(self, t, w->bytes);
        meter.start(st->before + (st->file ? st->file->got : 0), w->what);
        meter.at(text, st->before + (st->file ? st->file->got : 0), true);
        for (; st->n < w->files.size(); ++st->n) {
            const Wanted::File& f = w->files.at(st->n);
            QString error;
            if (st->file && !stillThatOne(s, f.path, f.size, f.modified)) {
                if (s.lost() && !*t.stop) return QStringLiteral("The connection was cut.");
                drop();
            }
            if (!st->file) {
                st->file = std::make_unique<Coming>();
                if (!saved_files::create(&st->file->out, f.folder, f.name, &st->made, &error)) {
                    st->file.reset();
                    return error;
                }
            }
            error = receive(s, f.path, *st->file, *t.stop, [&](qint64 got) { meter.at(text, st->before + got); });
            if (!error.isEmpty()) {
                if (s.lost() && !*t.stop) return error;       // it waits, and goes on
                return QStringList{*t.stop ? error : QStringLiteral("%1: %2").arg(f.name, error), left()}.join(QLatin1Char(' ')).trimmed();
            }
            st->before += st->file->got;
            st->file.reset();
            saved_files::finish(st->made);
        }
        return {};
    };
    t->then = [this, w] {
        emit said(QStringLiteral("In the phone's Download folder, under Packrat: %1").arg(w->what));
    };
    begin(t);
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
    struct State {
        std::unique_ptr<Coming> file;
        core::RemoteEntry info;
    };
    auto st = std::make_shared<State>();
    auto t = std::make_shared<Transfer>();
    t->text = QStringLiteral("Saving %1").arg(item.entry.name);
    t->info = QStringLiteral("–");
    t->done = QStringLiteral("Saved on the phone: %1").arg(nameOf(to));   // the name it really has: Android gives another one when there is a file of that name
    t->goesOn = true;
    // Its half goes, so it's never taken for the whole file.
    t->left = [st] {
        if (!st->file) return QString();
        st->file->out.close();
        const bool gone = st->file->out.remove();
        st->file.reset();
        return gone ? QString() : QStringLiteral("A part of it is still there: delete it.");
    };
    QPointer<PhoneFiles> self(this);
    t->work = [item, target, st, self, left = t->left, text = t->text](core::SshSession& s, Transfer& t) -> QString {
        QString error;
        if (!st->file || !stillThatOne(s, item.path, st->info.size, st->info.modified)) {
            if (!s.stat(item.path, &st->info, &error)) return s.lost() && !*t.stop ? error : QStringList{error, left()}.join(QLatin1Char(' ')).trimmed();
            st->file = std::make_unique<Coming>();
            st->file->out.setFileName(target);
            if (!st->file->out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                error = QStringLiteral("The phone couldn't write it: %1").arg(st->file->out.errorString());
                st->file.reset();
                return error;
            }
        }
        Meter meter(self, t, st->info.size);
        meter.start(st->file->got, item.entry.name);
        meter.at(text, st->file->got, true);
        error = receive(s, item.path, *st->file, *t.stop, [&](qint64 got) { meter.at(text, got); });
        if (error.isEmpty() && st->file->got < st->info.size) error = QStringLiteral("Only a part of it came.");
        if (error.isEmpty()) {
            st->file.reset();
            return {};
        }
        if (s.lost() && !*t.stop) return error;               // it waits, and goes on
        return QStringList{error, left()}.join(QLatin1Char(' ')).trimmed();
    };
    begin(t);
}
