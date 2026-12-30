#include "Folders.h"

#include <QDir>
#include <QFileInfo>

namespace core {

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
        return QStringLiteral("There is no drive %1 on this computer.").arg(path.left(2).toUpper());
#endif
    if (const QFileInfo fi(path); fi.exists() && !fi.isDir()) return QStringLiteral("That is a file, not a folder.");
    return {};
}

}  // namespace core
