#include "SavedFiles.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace saved_files {

namespace {

QString g_folder;

bool createPlain(const QString& base, QFile* file, const QString& folder, const QString& name, QString* made, QString* error)
{
    const QDir dir(folder.isEmpty() ? base : base + QLatin1Char('/') + folder);
    if (!QDir().mkpath(dir.path())) {
        *error = QStringLiteral("The folder %1 couldn't be made.").arg(dir.path());
        return false;
    }
    const QFileInfo n(name);
    for (int i = 1; i < 1000; ++i) {
        const QString as = i == 1 ? name
                         : n.suffix().isEmpty() || n.completeBaseName().isEmpty() ? QStringLiteral("%1 (%2)").arg(name).arg(i)
                                                                                  : QStringLiteral("%1 (%2).%3").arg(n.completeBaseName()).arg(i).arg(n.suffix());
        file->setFileName(dir.filePath(as));
        if (file->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            *made = file->fileName();
            return true;
        }
        if (!file->exists()) break;
    }
    *error = file->errorString();
    return false;
}

#ifdef Q_OS_ANDROID
const char* const kJava = "org/cincottash/packrat/SavedFiles";
bool mediaStore() { return QNativeInterface::QAndroidApplication::sdkVersion() >= 29; }
QJniObject context() { return QNativeInterface::QAndroidApplication::context(); }

QString oldFolder()
{
    const QJniObject c = context();
    const QJniObject s = QJniObject::callStaticObjectMethod(kJava, "folder", "(Landroid/content/Context;)Ljava/lang/String;", c.object());
    QJniEnvironment env;
    return env.checkAndClearExceptions() || !s.isValid() ? QString() : s.toString();
}

void tell(const char* method, const QString& made)
{
    const QJniObject c = context(), m = QJniObject::fromString(made);
    QJniObject::callStaticMethod<void>(kJava, method, "(Landroid/content/Context;Ljava/lang/String;)V", c.object(), m.object<jstring>());
    QJniEnvironment env;
    env.checkAndClearExceptions();
}
#endif

}  // namespace

void setFolderForPc(const QString& folder) { g_folder = folder; }

bool create(QFile* file, const QString& folder, const QString& name, QString* made, QString* error)
{
#ifdef Q_OS_ANDROID
    if (mediaStore()) {
        const QJniObject c = context(), f = QJniObject::fromString(folder), n = QJniObject::fromString(name);
        // Its address, or "!" and why there is none.
        const QJniObject r = QJniObject::callStaticObjectMethod(kJava, "create", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
                                                                c.object(), f.object<jstring>(), n.object<jstring>());
        QJniEnvironment env;
        const QString address = env.checkAndClearExceptions() || !r.isValid() ? QStringLiteral("!") : r.toString();
        if (address.startsWith(QLatin1Char('!'))) {
            *error = QStringLiteral("The phone couldn't make %1. %2").arg(name, address.mid(1)).trimmed();
            return false;
        }
        const QJniObject a = QJniObject::fromString(address);
        const int fd = QJniObject::callStaticMethod<jint>(kJava, "open", "(Landroid/content/Context;Ljava/lang/String;)I", c.object(), a.object<jstring>());
        if (env.checkAndClearExceptions() || fd < 0 || !file->open(fd, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) {
            *error = QStringLiteral("The phone couldn't open %1.").arg(name);
            tell("remove", address);
            return false;
        }
        *made = address;
        return true;
    }
    return createPlain(oldFolder(), file, folder, name, made, error);
#else
    return createPlain(g_folder, file, folder, name, made, error);
#endif
}

bool hasFolder(const QString& name)
{
#ifdef Q_OS_ANDROID
    if (!mediaStore()) return QFileInfo::exists(oldFolder() + QLatin1Char('/') + name);
    const QJniObject dir = QJniObject::callStaticObjectMethod("android/os/Environment", "getExternalStoragePublicDirectory", "(Ljava/lang/String;)Ljava/io/File;",
                                                              QJniObject::fromString(QStringLiteral("Download")).object<jstring>());
    QJniEnvironment env;
    if (env.checkAndClearExceptions() || !dir.isValid()) return false;
    return QFileInfo::exists(dir.callObjectMethod<jstring>("getPath").toString() + QStringLiteral("/Packrat/") + name);
#else
    return QFileInfo::exists(g_folder + QLatin1Char('/') + name);
#endif
}

void finish(const QString& made)
{
#ifdef Q_OS_ANDROID
    if (mediaStore()) tell("finish", made);
#else
    Q_UNUSED(made)
#endif
}

void remove(const QString& made)
{
#ifdef Q_OS_ANDROID
    if (mediaStore()) return tell("remove", made);
#endif
    QFile::remove(made);
}

qint64 freeSpace()
{
#ifdef Q_OS_ANDROID
    // The app's own folder is on the same storage as Download.
    return QStorageInfo(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).bytesAvailable();
#else
    return QStorageInfo(QFileInfo(g_folder).path()).bytesAvailable();
#endif
}

}  // namespace saved_files
