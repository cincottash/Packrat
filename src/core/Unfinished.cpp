#include "Unfinished.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace core::half {

QString finishedName(const QString& fileName)
{
    static const QStringList endings = {QStringLiteral(".!qb"), QStringLiteral(".part"), QStringLiteral(".crdownload"), QStringLiteral(".aria2"),
                                        QStringLiteral(".!ut"), QStringLiteral(".bc!"),  QStringLiteral(".partial"),    QStringLiteral(".opdownload")};
    for (const QString& e : endings)
        if (fileName.size() > e.size() && fileName.endsWith(e, Qt::CaseInsensitive)) return fileName.left(fileName.size() - e.size());
    return {};
}

bool saysSo(const QString& path)
{
    return !finishedName(QFileInfo(path).fileName()).isEmpty() || QFileInfo::exists(path + QStringLiteral(".aria2")) ||
           QFileInfo::exists(path + QStringLiteral(".part"));   // (Firefox keeps an empty file of the name beside it)
}

#ifdef Q_OS_WIN
namespace {
HANDLE look(const QString& path)
{
    return CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), FILE_READ_ATTRIBUTES,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
}
}
#endif

bool hasGaps(const QString& path, double least)
{
#ifdef Q_OS_WIN
    const HANDLE h = look(path);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info;
    FILE_STANDARD_INFO size;
    const bool ok = GetFileInformationByHandle(h, &info) && GetFileInformationByHandleEx(h, FileStandardInfo, &size, sizeof size);
    CloseHandle(h);
    if (!ok || !(info.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE)) return false;
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_COMPRESSED | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DIRECTORY)) return false;
    const qint64 missing = size.EndOfFile.QuadPart - size.AllocationSize.QuadPart;
    return missing > 0 && double(missing) >= least * double(size.EndOfFile.QuadPart);
#elif defined(SEEK_HOLE)
    const int f = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (f < 0) return false;
    struct stat st;
    bool gaps = false;
    if (::fstat(f, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        off_t missing = 0;
        for (off_t at = ::lseek(f, 0, SEEK_HOLE); at >= 0 && at < st.st_size;) {   // (a file without gaps: its end)
            const off_t data = ::lseek(f, at, SEEK_DATA), end = data < 0 ? st.st_size : data;
            missing += end - at;
            at = end < st.st_size ? ::lseek(f, end, SEEK_HOLE) : st.st_size;
        }
        gaps = missing > 0 && double(missing) >= least * double(st.st_size);
    }
    ::close(f);
    return gaps;
#else
    Q_UNUSED(path);
    return false;
#endif
}

bool isHeld(const QString& path)
{
#ifdef Q_OS_WIN
    const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION || GetLastError() == ERROR_LOCK_VIOLATION;
    CloseHandle(h);
    return false;
#elif defined(F_SETLEASE)
    // A lease to read is only given while nobody writes.
    const int f = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (f < 0) return false;
    const bool held = ::fcntl(f, F_SETLEASE, F_RDLCK) != 0 && errno == EAGAIN;
    ::fcntl(f, F_SETLEASE, F_UNLCK);
    ::close(f);
    return held;
#else
    Q_UNUSED(path);
    return false;
#endif
}

QString fileId(const QString& path)
{
#ifdef Q_OS_WIN
    const HANDLE h = look(path);
    if (h == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION x;
    const bool ok = GetFileInformationByHandle(h, &x);
    CloseHandle(h);
    if (!ok) return {};
    return QStringLiteral("%1:%2").arg(x.dwVolumeSerialNumber).arg((quint64(x.nFileIndexHigh) << 32) | x.nFileIndexLow);
#else
    struct stat x;
    if (::stat(QFile::encodeName(path).constData(), &x) != 0) return {};
    return QStringLiteral("%1:%2").arg(quint64(x.st_dev)).arg(quint64(x.st_ino));
#endif
}

}  // namespace core::half
