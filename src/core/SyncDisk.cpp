#include "SyncDisk.h"

#include "Library.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace core::sync {

namespace {

#ifdef Q_OS_WIN
// Paths of any length: "\\?\E:\..." and "\\?\UNC\server\...".
QString longPath(const QString& path)
{
    const QString p = QDir::toNativeSeparators(QDir::cleanPath(path));
    if (p.startsWith(QLatin1String("\\\\?\\"))) return p;
    return p.startsWith(QLatin1String("\\\\")) ? QStringLiteral("\\\\?\\UNC\\") + p.mid(2) : QStringLiteral("\\\\?\\") + p;
}
LPCWSTR w(const QString& s) { return reinterpret_cast<LPCWSTR>(s.utf16()); }

qint64 seconds(const FILETIME& t)
{
    const qint64 ticks = (qint64(t.dwHighDateTime) << 32) | t.dwLowDateTime;       // of 100 ns, since 1601
    const qint64 s = ticks / 10000000;
    return s - 11644473600LL;
}

// A link or a junction. (OneDrive's files are marked in the same way, but they are the files themselves.)
bool isLink(DWORD attributes, DWORD tag)
{
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(tag);
}
#endif

QString under(const QString& folder, const QString& name) { return folder.isEmpty() ? name : folder + QLatin1Char('/') + name; }

}  // namespace

bool listFolder(const QString& folder, Listing* out, QString* why, const std::function<bool()>& cancel)
{
    QStringList todo{QString()};                // folders still to be read, by their path inside
    int count = 0;
    while (!todo.isEmpty()) {
        const QString in = todo.takeLast();
        if (cancel && cancel()) {
            if (why) *why = QStringLiteral("Stopped.");
            return false;
        }
        const auto add = [&](const QString& name, bool isFolder, std::optional<Odd> odd, const File& f) {
            const QString path = under(in, name);
            if (!isFolder && isOurHalf(name)) out->halves.insert(path, f);
            if (isSkipped(name, isFolder)) return;
            if (odd) out->odd.insert(path, *odd);
            else if (isFolder) {
                out->folders.insert(path);
                todo.append(path);
            } else out->files.insert(path, f);
        };
#ifdef Q_OS_WIN
        WIN32_FIND_DATAW d;
        const HANDLE h = FindFirstFileExW(w(longPath(folder + QLatin1Char('/') + in) + (in.isEmpty() && folder.endsWith(QLatin1Char('/')) ? QStringLiteral("*") : QStringLiteral("\\*"))),
                                          FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        DWORD error = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if (h != INVALID_HANDLE_VALUE) {
            do {
                const QString name = QString::fromWCharArray(d.cFileName);
                if (name == QLatin1String(".") || name == QLatin1String("..")) continue;
                const bool dir = d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
                add(name, dir, isLink(d.dwFileAttributes, d.dwReserved0) ? std::optional(Odd::Link) : std::nullopt,
                    {(qint64(d.nFileSizeHigh) << 32) | d.nFileSizeLow, seconds(d.ftLastWriteTime)});
                if (++count % 2000 == 0 && cancel && cancel()) break;
            } while (FindNextFileW(h, &d));
            error = GetLastError();
            FindClose(h);
            if (error == ERROR_NO_MORE_FILES) error = 0;
        }
        if (error == ERROR_FILE_NOT_FOUND) error = 0;               // the top of an empty drive
        const QString said = error ? qt_error_string(int(error)).trimmed() : QString();
        const bool denied = error == ERROR_ACCESS_DENIED;
#else
        const QByteArray path = QFile::encodeName(in.isEmpty() ? folder : folder + QLatin1Char('/') + in);
        QString said;
        bool denied = false;
        if (DIR* h = ::opendir(path.constData())) {
            errno = 0;
            while (const dirent* e = ::readdir(h)) {
                const QByteArray raw(e->d_name);
                if (raw == "." || raw == "..") continue;
                struct stat s;
                if (::lstat((path + '/' + raw).constData(), &s) != 0) {
                    if (errno != ENOENT) said = QString::fromLocal8Bit(std::strerror(errno));     // (gone in the meantime)
                    errno = 0;
                    if (said.isEmpty()) continue;
                    break;
                }
                const QString name = QFile::decodeName(raw);
                const bool dir = S_ISDIR(s.st_mode);
                std::optional<Odd> odd;
                if (S_ISLNK(s.st_mode)) odd = Odd::Link;
                else if (!dir && !S_ISREG(s.st_mode)) odd = Odd::Special;
                else if (QFile::encodeName(name) != raw) odd = Odd::BadLetters;
                add(name, dir, odd, {qint64(s.st_size), qint64(s.st_mtime)});
                if (++count % 2000 == 0 && cancel && cancel()) break;
                errno = 0;
            }
            if (said.isEmpty() && errno != 0) said = QString::fromLocal8Bit(std::strerror(errno));
            ::closedir(h);
        } else {
            denied = errno == EACCES || errno == EPERM;
            said = QString::fromLocal8Bit(std::strerror(errno));
        }
#endif
        if (said.isEmpty()) continue;
        if (denied && !in.isEmpty()) {                              // named, and nothing in it is touched
            out->folders.remove(in);
            out->odd.insert(in, Odd::Closed);
            continue;
        }
        if (why) *why = said;
        return false;
    }
    if (cancel && cancel()) {
        if (why) *why = QStringLiteral("Stopped.");
        return false;
    }
    return true;
}

QString mountOf(const QString& folder) { return QStorageInfo(folder).rootPath(); }

std::optional<File> fileNow(const QString& path)
{
#ifdef Q_OS_WIN
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(w(longPath(path)), GetFileExInfoStandard, &d) || (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    return File{(qint64(d.nFileSizeHigh) << 32) | d.nFileSizeLow, seconds(d.ftLastWriteTime)};
#else
    struct stat s;
    if (::lstat(QFile::encodeName(path).constData(), &s) != 0 || !S_ISREG(s.st_mode)) return {};
    return File{qint64(s.st_size), qint64(s.st_mtime)};
#endif
}

bool setFileTime(const QString& path, qint64 seconds)
{
    QFile f(path);
    return f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly) && f.setFileTime(QDateTime::fromSecsSinceEpoch(seconds), QFileDevice::FileModificationTime);
}

bool canRead(const QString& path, QString* why, bool* busy)
{
#ifdef Q_OS_WIN
    const HANDLE h = CreateFileW(w(longPath(path)), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return true;
    }
    const DWORD e = GetLastError();
    if (busy) *busy = e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION;
    if (why) *why = qt_error_string(int(e)).trimmed();
    return false;
#else
    if (busy) *busy = false;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) return true;
    if (why) *why = f.errorString();
    return false;
#endif
}

bool giveName(const QString& from, const QString& to, QString* why, bool* busy)
{
#ifdef Q_OS_WIN
    if (MoveFileExW(w(longPath(from)), w(longPath(to)), 0)) return true;
    const DWORD e = GetLastError();
    if (busy) *busy = e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION;
    if (why) *why = qt_error_string(int(e)).trimmed();
    return false;
#else
    struct stat s;
    const QByteArray a = QFile::encodeName(from), b = QFile::encodeName(to);
    if (::lstat(b.constData(), &s) == 0) errno = EEXIST;
    else if (::rename(a.constData(), b.constData()) == 0) return true;
    if (busy) *busy = errno == EBUSY || errno == ETXTBSY;
    if (why) *why = QString::fromLocal8Bit(std::strerror(errno));
    return false;
#endif
}

std::function<qint64(const QString&)>& binRoom()
{
    static std::function<qint64(const QString&)> r = [](const QString& path) -> qint64 {
#ifdef Q_OS_WIN
        wchar_t root[MAX_PATH + 1] = L"", volume[64] = L"";
        if (!GetVolumePathNameW(w(QDir::toNativeSeparators(path)), root, MAX_PATH) || GetDriveTypeW(root) != DRIVE_FIXED) return 0;   // sticks and network drives have none
        const auto number = [](const QString& key, const wchar_t* value) -> qint64 {
            DWORD n = 0, size = sizeof n;
            return RegGetValueW(HKEY_CURRENT_USER, w(key), value, RRF_RT_REG_DWORD, nullptr, &n, &size) == ERROR_SUCCESS ? qint64(n) : -1;
        };
        const QString windows = QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\");
        if (number(windows + QStringLiteral("Policies\\Explorer"), L"NoRecycleFiles") > 0) return 0;
        if (GetVolumeNameForVolumeMountPointW(root, volume, 64)) {
            const QString id = QString::fromWCharArray(volume), key = windows + QStringLiteral("Explorer\\BitBucket\\Volume\\") + id.mid(id.indexOf(QLatin1Char('{'))).remove(QLatin1Char('\\'));
            if (number(key, L"NukeOnDelete") > 0) return 0;         // "Don't move files to the Recycle Bin"
            if (const qint64 mb = number(key, L"MaxCapacity"); mb >= 0) return mb * 1024 * 1024;
        }
        ULARGE_INTEGER all;                                         // never used so far: Windows then gives it about this much
        return GetDiskFreeSpaceExW(root, nullptr, &all, nullptr) ? qint64(all.QuadPart / 20) : 0;
#else
        Q_UNUSED(path);
        return -1;
#endif
    };
    return r;
}

QString besideName(const QString& path)
{
    const QFileInfo f(path);
    for (int n = 1; n < 1000; ++n) {
        const QString name = datedPath(f.fileName(), f.lastModified(), n);
        if (!QFileInfo::exists(f.dir().filePath(name))) return name;
    }
    return {};
}

Away putAway(const QString& path, qint64 before)
{
    Away a;
    const qint64 room = binRoom()(path);
    if (room < 0 || before + QFileInfo(path).size() <= room) {
        if (remover()(path, false) && !fileNow(path)) {
            a.where = Away::Trash;
            return a;
        }
    }
    if (!fileNow(path)) {
        a.why = QStringLiteral("It isn't there any more.");
        return a;
    }
    const QString name = besideName(path);
    if (name.isEmpty()) {
        a.why = QStringLiteral("There is no free name for the older one.");
        return a;
    }
    if (!giveName(path, QFileInfo(path).dir().filePath(name), &a.why, &a.busy)) return a;
    a.where = Away::Beside;
    a.name = name;
    return a;
}

}  // namespace core::sync
