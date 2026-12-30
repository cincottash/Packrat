#include "Folders.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QSet>
#include <QStorageInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#include <restartmanager.h>
#else
#include <sys/stat.h>
#endif

namespace core {

namespace {

// Windows' name for a folder: "/mnt/d/Media" is how WSL (and rsync in it) sees D:\Media.
QString plain(const QString& folder)
{
    QString p = QDir::fromNativeSeparators(folder.trimmed());
#ifdef Q_OS_WIN
    if (p.startsWith(QLatin1String("/mnt/")) && p.size() >= 6 && p.at(5).isLetter() && (p.size() == 6 || p.at(6) == QLatin1Char('/')))
        p = p.at(5).toUpper() + QStringLiteral(":/") + p.mid(7);
#endif
    return QDir::cleanPath(p);
}

// What the disk itself knows a folder by; empty: it isn't there.
QByteArray idOf(const QString& folder)
{
#ifdef Q_OS_WIN
    const std::wstring name = QDir::toNativeSeparators(folder).toStdWString();
    const HANDLE h = CreateFileW(name.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION i{};
    const bool ok = GetFileInformationByHandle(h, &i);
    CloseHandle(h);
    if (!ok) return {};
    return QByteArray::number(qulonglong(i.dwVolumeSerialNumber)) + ':' +
           QByteArray::number((qulonglong(i.nFileIndexHigh) << 32) | i.nFileIndexLow);
#else
    struct stat st{};
    if (::stat(QFile::encodeName(folder).constData(), &st) != 0) return {};
    return QByteArray::number(qulonglong(st.st_dev)) + ':' + QByteArray::number(qulonglong(st.st_ino));
#endif
}

QString parentOf(const QString& path)
{
    const QString up = QFileInfo(path).path();
    return up == path ? QString() : up;
}

}  // namespace

bool sameFolder(const QString& a, const QString& b)
{
    const QByteArray id = idOf(plain(a));
    return !id.isEmpty() && id == idOf(plain(b));
}

QString sendProblem(const QString& from, const QString& to, const QStringList& files)
{
    const QString source = plain(from), target = plain(to);
    const QByteArray id = idOf(source);
    if (id.isEmpty()) return QStringLiteral("The folder to send from isn't there.");
    // By name first: a target that isn't there yet has no place on the disk to compare.
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity letters = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity letters = Qt::CaseSensitive;
#endif
    if (source.compare(target, letters) == 0 || id == idOf(target))
        return QStringLiteral("Send From and Send To are the same folder.");
    for (QString up = parentOf(target); !up.isEmpty(); up = parentOf(up))
        if (idOf(up) == id) return QStringLiteral("The folder to send to is inside the folder to send from.");
    QSet<QString> seen;
    for (const QString& f : files)
        for (QString dir = QFileInfo(f).path(); dir != QLatin1String(".") && !dir.isEmpty() && !seen.contains(dir); dir = QFileInfo(dir).path()) {
            seen.insert(dir);
            const QByteArray there = idOf(target + QLatin1Char('/') + dir);
            if (!there.isEmpty() && there == idOf(source + QLatin1Char('/') + dir))
                return QStringLiteral("“%1” is the same folder on both sides (a link).").arg(QDir::toNativeSeparators(dir));
        }
    return {};
}

qint64 freeSpace(const QString& folder)
{
    QString at = plain(folder);
    while (!at.isEmpty() && !QFileInfo::exists(at)) at = parentOf(at);
    const QStorageInfo drive(at);
    return !at.isEmpty() && drive.isValid() && drive.isReady() ? drive.bytesAvailable() : -1;
}

bool onOwnDrive(const QString& folder)
{
    const QString path = plain(folder);
#ifdef Q_OS_WIN
    const QFileInfo fi(path);
    const QString real = fi.exists() ? fi.canonicalFilePath() : path;   // (a link may lead to a share)
    for (const QString& p : {path, real}) {
        if (p.size() < 2 || p.at(1) != QLatin1Char(':')) return false;  // \\server\share, or a folder inside WSL
        const UINT type = GetDriveTypeW((p.left(2) + QLatin1Char('\\')).toStdWString().c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_RAMDISK) return false;
    }
    static const QSet<QByteArray> own = {"NTFS", "REFS", "EXFAT", "FAT32", "FAT", "UDF", "CSVFS"};
    return own.contains(QStorageInfo(real).fileSystemType().toUpper());
#else
    const QByteArray type = QStorageInfo(path).fileSystemType().toLower();
    if (type == "fuseblk") return true;   // an NTFS or exFAT drive
    static const QList<QByteArray> away = {"nfs", "cifs", "smb", "fuse", "9p", "afs", "ceph", "gluster", "davfs", "sshfs", "ncpfs"};
    for (const QByteArray& a : away)
        if (type.startsWith(a)) return false;
    return !type.isEmpty();
#endif
}

QString folderProblem(const QString& typed)
{
    const QString path = QDir::fromNativeSeparators(typed.trimmed());
    if (path.isEmpty()) return QStringLiteral("Choose a folder.");
#ifdef Q_OS_WIN
    const QString rest = path.size() > 1 && path.at(1) == QLatin1Char(':') ? path.mid(2) : path;
    static const QString never = QStringLiteral("<>:\"|?*");
    for (const QChar c : rest)
        if (never.contains(c) || c.unicode() < 32) return QStringLiteral("A folder's name can't have any of these: < > : \" | ? *");
    const QString example = QStringLiteral("D:\\Media\\YouTube");
#else
    const QString example = QStringLiteral("/media/youtube");
#endif
    if (!QDir::isAbsolutePath(path)) return QStringLiteral("Type the whole path, for example %1.").arg(example);
#ifdef Q_OS_WIN
    if (path.size() > 1 && path.at(1) == QLatin1Char(':') && !QFileInfo::exists(path.left(2) + QLatin1Char('/')))
        return QStringLiteral("There is no drive %1 now. Is it connected?").arg(path.left(2).toUpper());
#endif
    if (const QFileInfo fi(path); fi.exists() && !fi.isDir()) return QStringLiteral("That is a file, not a folder.");
    return {};
}

#ifdef Q_OS_WIN
// The program that has a file open, as Windows' Restart Manager knows it. own: it is this app.
static QString openIn(const QString& path, bool* own)
{
    QLibrary rm(QStringLiteral("rstrtmgr"));
    const auto start = reinterpret_cast<decltype(&RmStartSession)>(rm.resolve("RmStartSession"));
    const auto add = reinterpret_cast<decltype(&RmRegisterResources)>(rm.resolve("RmRegisterResources"));
    const auto list = reinterpret_cast<decltype(&RmGetList)>(rm.resolve("RmGetList"));
    const auto end = reinterpret_cast<decltype(&RmEndSession)>(rm.resolve("RmEndSession"));
    DWORD session = 0;
    WCHAR key[CCH_RM_SESSION_KEY + 1] = {};
    if (!start || !add || !list || !end || start(&session, 0, key) != ERROR_SUCCESS) return {};
    const std::wstring name = QDir::toNativeSeparators(path).toStdWString();
    LPCWSTR one = name.c_str();
    RM_PROCESS_INFO who[8];
    UINT needed = 0, n = 8;
    DWORD why = 0;
    QString found;
    if (add(session, 1, &one, 0, nullptr, 0, nullptr) == ERROR_SUCCESS && list(session, &needed, &n, who, &why) == ERROR_SUCCESS)
        for (UINT i = 0; i < n; ++i) {
            if (who[i].Process.dwProcessId == GetCurrentProcessId()) *own = true;
            else if (found.isEmpty()) found = QString::fromWCharArray(who[i].strAppName);
        }
    end(session);
    return found;
}
#endif

QString removeFile(const QString& path)
{
    QFile f(path);
    if (f.remove() || !QFileInfo::exists(path)) return {};
    const QString said = f.errorString();
#ifdef Q_OS_WIN
    bool own = false;
    const QString program = openIn(path, &own);
    if (own) return QStringLiteral("its torrent is still being downloaded or shared here; pause that on the Torrents page first");
    if (!program.isEmpty()) return QStringLiteral("it is open in %1; close it there first").arg(program);
    const DWORD a = GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()));
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY)) return QStringLiteral("it is write-protected");
#endif
    if (f.error() == QFileDevice::PermissionsError || said.contains(QLatin1String("denied"), Qt::CaseInsensitive)) return QStringLiteral("this user may not remove files there, or another program has it open");
    return said.isEmpty() ? QStringLiteral("another program has it open") : said.left(1).toLower() + said.mid(1).remove(QLatin1Char('.')).trimmed();
}

}  // namespace core
