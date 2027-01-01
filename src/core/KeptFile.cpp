#include "KeptFile.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMutex>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <QThread>

#include <utility>

namespace core::kept {

namespace {

QMutex g_lock;                                // (Media Inspection writes from a thread of its own)
QSet<QString> g_shut, g_unwritten;
QStringList g_untold;
std::function<void(const QString&)> g_teller;

QString shown(const QString& path) { return QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()); }

void deliver()
{
    for (;;) {
        std::function<void(const QString&)> tell;
        QString text;
        {
            const QMutexLocker held(&g_lock);
            if (!g_teller || g_untold.isEmpty()) return;
            tell = g_teller;
            text = g_untold.takeFirst();
        }
        tell(text);
    }
}

void say(const QString& text)
{
    {
        const QMutexLocker held(&g_lock);
        if (g_untold.contains(text)) return;
        g_untold << text;
        if (!g_teller) return;
    }
    if (qApp) QMetaObject::invokeMethod(qApp, deliver, Qt::QueuedConnection);
}

void shut(const QString& path)
{
    const QMutexLocker held(&g_lock);
    g_shut.insert(QDir::cleanPath(path));
}

}  // namespace

QJsonObject read(const QString& path, Was* was)
{
    const auto is = [was](Was w) { if (was) *was = w; };
    {
        const QMutexLocker held(&g_lock);
        g_shut.remove(QDir::cleanPath(path));
    }
    is(Was::New);
    if (QFileInfo(path).isRelative() || !QFileInfo::exists(path)) return {};     // (no folder for them: nothing is kept)
    QByteArray all;
    QString why;
    bool open = false;
    for (int i = 0; i < 10 && !open; ++i) {   // (a virus scanner or a backup has it for a moment)
        if (i > 0) QThread::msleep(50);
        QFile f(path);
        open = f.open(QIODevice::ReadOnly);
        if (open) all = f.readAll();
        open = open && f.error() == QFileDevice::NoError;
        why = f.errorString();
    }
    if (!open) {
        shut(path);
        is(Was::Shut);
        say(QStringLiteral("%1 can't be read at the moment (%2). It is left as it is, so nothing is saved in it until Packrat is started again.").arg(shown(path), why));
        return {};
    }
    if (all.trimmed().isEmpty()) return {};   // nothing in it that could be lost
    const QJsonDocument doc = QJsonDocument::fromJson(all);
    if (doc.isObject()) {
        is(Was::Fine);
        return doc.object();
    }
    // By the date of the file itself, so that one that is read twice is kept once.
    is(Was::Damaged);
    const QString aside = path + QStringLiteral(".broken-") + QFileInfo(path).lastModified().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    if ((QFileInfo::exists(aside) && QFileInfo(aside).size() == all.size()) || QFile::copy(path, aside)) {
        say(QStringLiteral("%1 is damaged, so Packrat goes on without what was in it. The damaged file is kept as %2.").arg(shown(path), QFileInfo(aside).fileName()));
    } else {
        shut(path);
        is(Was::Shut);
        say(QStringLiteral("%1 is damaged, and no copy of it could be made. It is left as it is, so nothing is saved in it.").arg(shown(path)));
    }
    return {};
}

bool write(const QString& path, const QByteArray& text, QString* why)
{
    const QString name = QDir::cleanPath(path);
    {
        const QMutexLocker held(&g_lock);
        if (QFileInfo(path).isRelative()) return false;
        if (g_shut.contains(name)) {
            if (why) *why = QStringLiteral("%1 couldn't be read, so it is left as it is.").arg(shown(path));
            return false;
        }
    }
    QString error;
    for (int i = 0; i < 4; ++i) {             // (Windows refuses it while a virus scanner has the old file open)
        if (i > 0) QThread::msleep(50);
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly) && f.write(text) == text.size() && f.commit()) {
            const QMutexLocker held(&g_lock);
            g_unwritten.remove(name);
            return true;
        }
        error = f.errorString();
        if (!QFileInfo(path).dir().exists()) break;
    }
    if (why) {
        *why = error;
        return false;
    }
    {
        const QMutexLocker held(&g_lock);
        if (g_unwritten.contains(name)) return false;
        g_unwritten.insert(name);
    }
    say(QStringLiteral("%1 couldn't be saved: %2").arg(shown(path), error));
    return false;
}

void setTeller(std::function<void(const QString&)> tell)
{
    {
        const QMutexLocker held(&g_lock);
        g_teller = std::move(tell);
    }
    deliver();
}

QStringList takeUntold()
{
    const QMutexLocker held(&g_lock);
    return std::exchange(g_untold, {});
}

}  // namespace core::kept
