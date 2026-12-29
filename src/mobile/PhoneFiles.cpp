#include "PhoneFiles.h"

#include "core/ConfigFiles.h"
#include "core/Format.h"
#include "core/NaturalOrder.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>

namespace remote = core::remote;

namespace {

QString when(const QDateTime& t)
{
    if (!t.isValid()) return {};
    const QDate d = t.date();
    const QLocale l = QLocale::system();
    return d == QDate::currentDate() ? l.toString(t.time(), QLocale::ShortFormat) : l.toString(d, QLocale::ShortFormat);
}

// The list's icon: a name in Icon.qml.
QString kindOf(const core::RemoteEntry& e)
{
    if (e.isDir) return QStringLiteral("folder");
    const QString ext = e.name.section(QLatin1Char('.'), -1).toLower();
    static const QStringList video{"mkv", "mp4", "avi", "mov", "webm", "ts", "m4v"}, sound{"mp3", "flac", "ogg", "m4a", "wav", "opus"},
        picture{"jpg", "jpeg", "png", "webp", "gif", "svg", "bmp"};
    if (video.contains(ext)) return QStringLiteral("video");
    if (sound.contains(ext)) return QStringLiteral("audio");
    if (picture.contains(ext)) return QStringLiteral("image");
    if (remote::isArchive(e.name)) return QStringLiteral("archive");
    return QStringLiteral("file");
}

QString items(int n) { return core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items")); }

// The name of a file chosen on the phone (Android gives a content:// address, whose name Qt asks Android for).
QString nameOf(const QUrl& u)
{
    const QString s = u.isLocalFile() ? u.toLocalFile() : u.toString();
    QString n = QFileInfo(s).fileName();
    if (n.isEmpty() || n.contains(QLatin1Char('%'))) n = QUrl::fromPercentEncoding(u.path().section(QLatin1Char('/'), -1).toUtf8());
    n = n.section(QLatin1Char('/'), -1).section(QLatin1Char(':'), -1);
    return n;
}

QString whyNot(const QString& name)
{
    if (name.isEmpty()) return QStringLiteral("Type a name.");
    if (name.contains(QLatin1Char('/')) || name == QLatin1String(".") || name == QLatin1String(".."))
        return QStringLiteral("A name can't contain a slash, or be . or ..");
    return {};
}

}  // namespace

PhoneFiles::PhoneFiles(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QAbstractListModel(parent), m_store(store), m_server(server), m_ask(std::move(ask))
{
    // Another server: its own folders.
    connect(&store, &PhoneStore::currentChanged, this, [this] {
        ++m_round;
        m_folder.clear();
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

PhoneFiles::~PhoneFiles() { *m_stop = true; }

QHash<int, QByteArray> PhoneFiles::roleNames() const
{
    return {{NameRole, "name"},         {InfoRole, "info"},         {IsDirRole, "isDir"}, {PathRole, "path"},
            {SelectedRole, "selected"}, {EditableRole, "editable"}, {KindRole, "kind"}};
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
        const QString t = when(i.entry.modified);
        if (!t.isEmpty()) parts << t;
        return parts.join(QStringLiteral(", "));
    }
    case IsDirRole: return i.entry.isDir;
    case PathRole: return i.path;
    case SelectedRole: return m_selected.contains(i.path);
    case EditableRole: return !i.entry.isDir && core::config::looksEditable(i.entry.name, i.entry.size);
    case KindRole: return kindOf(i.entry);
    }
    return {};
}

QString PhoneFiles::title() const
{
    if (m_folder.isEmpty()) return QStringLiteral("Files");
    if (searching()) return QStringLiteral("Found in %1").arg(m_folder == QLatin1String("/") ? m_folder : m_folder.section(QLatin1Char('/'), -1));
    return m_folder == QLatin1String("/") ? QStringLiteral("/") : m_folder.section(QLatin1Char('/'), -1);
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
    add(QStringLiteral("Media"), p.mediaFolder, QStringLiteral("video"));
    add(QStringLiteral("Home Folder"), m_server.homeFolder(), QStringLiteral("home"));
    add(QStringLiteral("Everything"), QStringLiteral("/"), QStringLiteral("drive"));
    for (const QString& f : p.pinned) add(f.section(QLatin1Char('/'), -1), f, QStringLiteral("pin"));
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
    emit said(was ? QStringLiteral("Taken out of Places.") : QStringLiteral("Pinned to Places."));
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
            if (path != m_folder) {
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
            show();
            emit folderChanged();
            emit placesChanged();
        } else if (path != m_folder && !m_folder.isEmpty()) {
            emit said(QStringLiteral("%1 can't be opened: %2").arg(path.section(QLatin1Char('/'), -1), l.error));
            m_error.clear();
        }
        emit loadingChanged();
    });
}

void PhoneFiles::show()
{
    beginResetModel();
    m_shown.clear();
    m_hiddenCount = 0;
    const bool hidden = hiddenFiles();
    for (const Item& i : std::as_const(m_all)) {
        if (!hidden && !searching() && i.entry.name.startsWith(QLatin1Char('.'))) {
            ++m_hiddenCount;
            continue;
        }
        if (!searching() && !m_filter.isEmpty() && !i.entry.name.contains(m_filter, Qt::CaseInsensitive)) continue;
        m_shown << i;
    }
    const QString by = sortBy();
    std::stable_sort(m_shown.begin(), m_shown.end(), [&](const Item& a, const Item& b) {
        if (a.entry.isDir != b.entry.isDir) return a.entry.isDir;
        if (by == QLatin1String("date") && a.entry.modified != b.entry.modified) return a.entry.modified > b.entry.modified;
        if (by == QLatin1String("size") && !a.entry.isDir && a.entry.size != b.entry.size) return a.entry.size > b.entry.size;
        return core::naturalCompare(a.entry.name, b.entry.name) < 0;
    });
    // What was selected and is gone, isn't selected any more.
    QSet<QString> there;
    for (const Item& i : std::as_const(m_shown)) there.insert(i.path);
    const auto before = m_selected.size();
    m_selected.intersect(there);
    endResetModel();
    emit countChanged();
    if (m_selected.size() != before) emit selectionChanged();
}

void PhoneFiles::setFilter(const QString& f)
{
    if (f == m_filter) return;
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
    const int round = ++m_round;
    constexpr int kLimit = 500;
    m_loading = true;
    emit loadingChanged();
    struct Out {
        QByteArray out;
        QString error;
    };
    m_server.run<Out>([folder, text, hidden](core::SshSession& s) {
        Out o;
        s.exec(remote::searchCommand(folder, text, hidden, kLimit), &o.out, nullptr, nullptr, &o.error);
        return o;
    }, [this, folder, text, round](Out o) {
        if (round != m_round) return;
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

void PhoneFiles::endSearch()
{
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

void PhoneFiles::setWork(const QString& text, double progress)
{
    m_work = text;
    m_progress = progress;
    emit workChanged();
}

void PhoneFiles::job(const QString& text, const QString& command, const QString& done)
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
        QStringList failed;
        for (const QString& l : QString::fromUtf8(out).split(QLatin1Char('\n')))
            if (l.startsWith(QLatin1String("FAIL"))) failed << l.section(QLatin1Char('\t'), 1).section(QLatin1Char('/'), -1);
        const QString why = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0);
        return failed.isEmpty() ? (why.isEmpty() ? QStringLiteral("The server gave no reason.") : why)
                                : QStringLiteral("%1 didn't work%2").arg(failed.join(QStringLiteral(", ")), why.isEmpty() ? QStringLiteral(".") : QStringLiteral(": ") + why);
    }, done);
}

void PhoneFiles::transfer(const QString& text, std::function<QString(core::SshSession&, std::shared_ptr<std::atomic_bool>)> work, const QString& done)
{
    if (!m_work.isEmpty()) {
        emit said(QStringLiteral("Something is still running. Wait for it, or stop it."));
        return;
    }
    if (!m_server.isOn()) {
        emit said(QStringLiteral("Not connected."));
        return;
    }
    setWork(text);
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
        if ((!s.isConnected() || !s.exec(QStringLiteral("true"), &out, nullptr, nullptr, &error)) && !s.connect(p, QString(), hosts, false, &error)) return error;
        return work(s, stop);
    }, [this, done](QString error) {
        setWork(QString());
        emit said(error.isEmpty() ? done : error);
        refresh();
    });
}

void PhoneFiles::stopWork()
{
    if (m_work.isEmpty()) return;
    *m_stop = true;
    setWork(QStringLiteral("Stopping..."));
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
    if (cut) forgetClipboard();
    if (pairs.isEmpty()) return;
    const QString n = items(int(pairs.size()));
    job(cut ? QStringLiteral("Moving %1...").arg(n) : QStringLiteral("Copying %1...").arg(n),
        cut ? remote::movePairsCommand(pairs) : remote::copyPairsCommand(pairs), cut ? QStringLiteral("Moved %1.").arg(n) : QStringLiteral("Copied %1.").arg(n));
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
    if (!pairs.isEmpty()) job(QStringLiteral("Copying %1...").arg(items(int(pairs.size()))), remote::copyPairsCommand(pairs), QStringLiteral("Copied."));
}

void PhoneFiles::rename()
{
    const QList<Item> l = chosen();
    if (l.size() != 1) return;
    const Item i = l.first();
    m_ask(Question{QStringLiteral("Rename"), {}, QStringLiteral("text"), i.entry.name, {QStringLiteral("Rename"), QStringLiteral("Cancel")}},
          [this, i](int button, const QString& typed) {
              const QString name = typed.trimmed();
              if (button != 0 || name == i.entry.name) return;
              if (const QString e = whyNot(name); !e.isEmpty()) {
                  emit said(e);
                  return;
              }
              const QString to = core::joinRemote(core::parentRemote(i.path), name);
              m_server.run<QString>([i, to](core::SshSession& s) {
                  QString error;
                  return s.rename(i.path, to, &error) ? QString() : error;
              }, [this](QString error) {
                  if (!error.isEmpty()) emit said(error);
                  clearSelection();
                  refresh();
              });
          });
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
                   QStringLiteral("%1 goes to the server's Trash. The PC app can bring it back (Server, Trash).").arg(what), {}, {},
                   {QStringLiteral("Move to Trash"), QStringLiteral("Cancel")}, true},
          [this, paths](int button, const QString&) {
              if (button != 0) return;
              clearSelection();
              job(QStringLiteral("Moving to the Trash..."), remote::trashCommand(paths), QStringLiteral("In the Trash: %1.").arg(items(int(paths.size()))));
          });
}

void PhoneFiles::properties()
{
    QStringList paths;
    for (const Item& i : chosen()) paths << i.path;
    if (paths.isEmpty() && !m_folder.isEmpty()) paths << m_folder;
    if (paths.isEmpty()) return;
    if (paths.size() > 50) paths = paths.mid(0, 50);
    emit propertiesReady({{QStringLiteral("name"), paths.size() == 1 ? paths.first().section(QLatin1Char('/'), -1) : items(int(paths.size()))}});
    m_server.run<QByteArray>([paths](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.exec(remote::propsCommand(paths), &out, nullptr, nullptr, &e);
        return out;
    }, [this, paths](QByteArray out) {
        const QList<remote::Props> all = remote::parseProps(QString::fromUtf8(out));
        qint64 bytes = 0, disk = 0, files = 0, folders = 0;
        for (const remote::Props& p : all) {
            bytes += p.bytes;
            disk += p.diskBytes;
            files += p.files;
            folders += p.folders;
        }
        QVariantMap m{{QStringLiteral("name"), paths.size() == 1 ? paths.first().section(QLatin1Char('/'), -1) : items(int(paths.size()))}};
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
            if (files + folders > 0)
                row(QStringLiteral("Inside"), core::fmt::countOf(files, QStringLiteral("file"), QStringLiteral("files")) + QStringLiteral(", ") +
                                                  core::fmt::countOf(folders, QStringLiteral("folder"), QStringLiteral("folders")));
            if (all.size() == 1) {
                if (p.modified.isValid()) row(QStringLiteral("Changed"), QLocale::system().toString(p.modified, QLocale::ShortFormat));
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
    m_ask(Question{QStringLiteral("New Folder"), {}, QStringLiteral("text"), {}, {QStringLiteral("Create"), QStringLiteral("Cancel")}},
          [this](int button, const QString& typed) {
              if (button != 0) return;
              const QString name = typed.trimmed();
              if (const QString e = whyNot(name); !e.isEmpty()) {
                  emit said(e);
                  return;
              }
              const QString path = core::joinRemote(m_folder, name);
              m_server.run<QString>([path](core::SshSession& s) {
                  QString error;
                  core::RemoteEntry there;
                  if (s.stat(path, &there, nullptr)) return QStringLiteral("Something with that name is already there.");
                  return s.makeFolder(path, &error) ? QString() : error;
              }, [this](QString error) {
                  if (!error.isEmpty()) emit said(error);
                  refresh();
              });
          });
}

void PhoneFiles::newFile()
{
    m_ask(Question{QStringLiteral("New File"), QStringLiteral("An empty text file, to be filled in the editor."), QStringLiteral("text"), {},
                   {QStringLiteral("Create"), QStringLiteral("Cancel")}},
          [this](int button, const QString& typed) {
              if (button != 0) return;
              const QString name = typed.trimmed();
              if (const QString e = whyNot(name); !e.isEmpty()) {
                  emit said(e);
                  return;
              }
              const QString path = core::joinRemote(m_folder, name);
              m_server.run<QString>([path](core::SshSession& s) {
                  // As the shell would make it (the user's own permissions for new files), and never over an existing one.
                  QByteArray out, err;
                  int code = -1;
                  QString error;
                  if (!s.exec(QStringLiteral("set -C; : > %1").arg(core::shellQuote(path)), &out, &err, &code, &error)) return error;
                  return code == 0 ? QString() : err.contains("xist") || err.contains("overwrite") ? QStringLiteral("Something with that name is already there.")
                                                                                                  : QString::fromUtf8(err).trimmed();
              }, [this](QString error) {
                  if (!error.isEmpty()) emit said(error);
                  refresh();
              });
          });
}

// ---------------------------------------------------------------------------------------------------------------
// To the server and back

void PhoneFiles::upload(const QList<QUrl>& files)
{
    if (files.isEmpty()) return;
    const QString folder = m_folder;
    const QString text = files.size() == 1 ? QStringLiteral("Uploading %1").arg(nameOf(files.first())) : QStringLiteral("Uploading %1").arg(items(int(files.size())));
    QPointer<PhoneFiles> self(this);
    transfer(text, [files, folder, self, text](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        QString error;
        QList<core::RemoteEntry> there;
        if (!s.list(folder, &there, &error)) return error;
        QStringList taken;
        for (const core::RemoteEntry& e : std::as_const(there)) taken << e.name;
        int n = 0;
        for (const QUrl& u : files) {
            QString name = nameOf(u);
            if (name.isEmpty()) name = QStringLiteral("Upload");
            // Never over what's there, nor onto the half of an earlier one: a free name for both.
            QString part = QStringLiteral(".%1.uploading").arg(name);
            for (int i = 2; taken.contains(part); ++i) part = QStringLiteral(".%1.uploading-%2").arg(name).arg(i);
            const int at = n++;
            const int all = int(files.size());
            const bool ok = s.upload(u.isLocalFile() ? u.toLocalFile() : u.toString(), core::joinRemote(folder, part),
                                     [self, stop, at, all, text](qint64 done, qint64 total) {
                                         const double p = (at + (total > 0 ? double(done) / double(total) : 0)) / all;
                                         QMetaObject::invokeMethod(qApp, [self, p, text, stop] {
                                             if (self && !*stop && !self->m_work.isEmpty()) self->setWork(text, p);
                                         }, Qt::QueuedConnection);
                                         return !*stop;
                                     }, &error);
            if (!ok) return *stop ? QStringLiteral("Stopped. The half that arrived is a hidden file here: %1").arg(part) : error;
            if (taken.contains(name)) name = remote::freeName(name, taken, false, false);
            if (!s.rename(core::joinRemote(folder, part), core::joinRemote(folder, name), &error)) return error;
            taken << name;
        }
        return {};
    }, files.size() == 1 ? QStringLiteral("Uploaded.") : QStringLiteral("Uploaded %1.").arg(items(int(files.size()))));
}

void PhoneFiles::saveToPhone(const QUrl& to)
{
    const QList<Item> l = chosen();
    if (l.size() != 1 || l.first().entry.isDir || !to.isValid()) return;
    const Item item = l.first();
    clearSelection();
    const QString target = to.isLocalFile() ? to.toLocalFile() : to.toString();
    // First into the app's own cache (Android's place for the file can't be continued or read back), then there.
    const QString cache = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(QStringLiteral("download-") + QUuid::createUuid().toString(QUuid::Id128));
    QDir().mkpath(QFileInfo(cache).absolutePath());
    const QString text = QStringLiteral("Saving %1").arg(item.entry.name);
    QPointer<PhoneFiles> self(this);
    transfer(text, [item, target, cache, self, text](core::SshSession& s, std::shared_ptr<std::atomic_bool> stop) -> QString {
        QString error;
        const bool ok = s.download(item.path, cache, [self, stop, text](qint64 done, qint64 total) {
            const double p = total > 0 ? double(done) / double(total) : 0;
            QMetaObject::invokeMethod(qApp, [self, p, text, stop] {
                if (self && !*stop && !self->m_work.isEmpty()) self->setWork(text, p);
            }, Qt::QueuedConnection);
            return !*stop;
        }, &error);
        if (ok) {
            QFile in(cache), out(target);
            if (!in.open(QIODevice::ReadOnly)) error = in.errorString();
            else if (!out.open(QIODevice::WriteOnly)) error = QStringLiteral("The phone couldn't write it: %1").arg(out.errorString());
            else {
                QByteArray b;
                while (error.isEmpty() && !(b = in.read(1024 * 1024)).isEmpty())
                    if (out.write(b) != b.size()) error = QStringLiteral("The phone couldn't write it: %1").arg(out.errorString());
            }
        }
        QFile::remove(cache);
        QFile::remove(cache + QStringLiteral(".part"));
        return error;
    }, QStringLiteral("Saved on the phone: %1").arg(item.entry.name));
}
