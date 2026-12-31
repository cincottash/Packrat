#include "PlayerLibrary.h"

#include "Jobs.h"
#include "VideoEngine.h"
#include "core/Format.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>

#include <memory>

namespace {
#ifdef Q_OS_WIN
const QString kFile = QStringLiteral("libmpv-2.dll");
#else
const QString kFile = QStringLiteral("libmpv.so.2");
#endif
}  // namespace

PlayerLibrary::PlayerLibrary(const QString& toolsFolder, QObject* parent) : QObject(parent), m_folder(QDir(toolsFolder).filePath(QStringLiteral("player"))), m_from(usual()) {}

PlayerLibrary::From PlayerLibrary::usual()
{
#ifdef Q_OS_WIN
    return {QStringLiteral("https://github.com/cincottash/Packrat/releases/download/player-1/packrat-player-1-windows.zip"),
            QStringLiteral("b84b8510fb0ae4ce25b2ad9b2e4f194d462c044dbb01e2f7cfd56be64279ce78"), 49567941};
#else
    return {};
#endif
}

bool PlayerLibrary::canFetch() { return !usual().address.isEmpty(); }

QString PlayerLibrary::file() const { return QDir(m_folder).filePath(kFile); }

bool PlayerLibrary::ready(QString* why)
{
    if (!m_missing.isEmpty()) {
        if (why) *why = m_missing;
        return false;
    }
    if (VideoEngine::isLoaded()) return true;
#ifdef Q_OS_WIN
    if (!QFileInfo::exists(file())) return false;             // (nothing went wrong: it's fetched)
    return VideoEngine::load(file(), why);
#else
    if (VideoEngine::load(QFileInfo::exists(file()) ? file() : QString())) return true;
    if (why) *why = QStringLiteral("Playing here needs libmpv, which every Linux system has in its store: the package is called libmpv2 or mpv-libs.");
    return false;
#endif
}

void PlayerLibrary::fetch()
{
    if (m_from.address.isEmpty()) return;
    if (m_busy) {                                             // on its way already, or being unpacked: that goes on
        m_stopped = false;
        return;
    }
    m_busy = true;
    m_stopped = false;
    QDir().mkpath(m_folder);
    const QString archive = QDir(m_folder).filePath(QStringLiteral("download.zip"));
    auto file = std::make_shared<QFile>(archive);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate))
        return end(false, QStringLiteral("Couldn't write to %1.").arg(QDir::toNativeSeparators(m_folder)));
    if (!m_net) m_net = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(m_from.address)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(APP_NAME "/" APP_VERSION));
    req.setTransferTimeout(30000);                            // without a single byte
    m_reply = m_net->get(req);
    auto sum = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    auto bad = std::make_shared<bool>(false);
    const auto take = [r = m_reply.data(), file, sum, bad] {
        const QByteArray piece = r->readAll();
        sum->addData(piece);
        if (*bad || (file->write(piece) == piece.size() && file->flush())) return;
        *bad = true;                                          // (no room: the rest isn't fetched)
        QMetaObject::invokeMethod(r, &QNetworkReply::abort, Qt::QueuedConnection);
    };
    connect(m_reply, &QNetworkReply::readyRead, this, take);
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 of) {
        if (!m_busy) return;
        report(got, of > 0 ? of : m_from.bytes);
        emit progress(got, of > 0 ? of : m_from.bytes);
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, file, sum, bad, take, archive] {
        QNetworkReply* r = m_reply;
        const bool ok = r->error() == QNetworkReply::NoError;
        const QString why = r->errorString();
        if (ok) take();
        file->close();
        r->deleteLater();
        if (ok && !*bad && sum->result().toHex() == m_from.sha256.toLatin1()) return unpack(archive);
        QFile::remove(archive);
        end(false, m_stopped ? QString()
                   : *bad    ? QStringLiteral("The player couldn't be saved: there may be no room left on the drive of %1.").arg(QDir::toNativeSeparators(m_folder))
                   : !ok     ? QStringLiteral("The player couldn't be fetched: %1").arg(why)
                             : QStringLiteral("What came isn't the player that was expected, so it was thrown away. Try again later."));
    });
}

void PlayerLibrary::stop()
{
    if (!m_busy) return;
    m_stopped = true;
    if (m_reply) m_reply->abort();
}

void PlayerLibrary::unpack(const QString& archive)
{
    report(1, 1);
    emit progress(1, 1);
    const QString into = QDir(m_folder).filePath(QStringLiteral("new"));
    QDir().mkpath(into);
    auto* p = new QProcess(this);
    // Windows 10 and 11 come with tar, which also reads .zip files.
    p->setProgram(QDir(qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows"))).filePath(QStringLiteral("System32/tar.exe")));
    p->setArguments({QStringLiteral("-xf"), QDir::toNativeSeparators(archive), QStringLiteral("-C"), QDir::toNativeSeparators(into)});
    connect(p, &QProcess::finished, this, [this, p, archive, into](int code, QProcess::ExitStatus) {
        p->deleteLater();
        QFile::remove(archive);
        bool there = false;
        QDirIterator all(into, QDir::Files);
        while (all.hasNext()) {                               // the library, and its licence and where its source is
            const QFileInfo one(all.next());
            const QString to = QDir(m_folder).filePath(one.fileName());
            QFile::remove(to);
            if (QFile::rename(one.absoluteFilePath(), to) && one.fileName() == kFile) there = true;
        }
        QDir().rmdir(into);
        if (m_stopped) return end(false, {});
        QString why;
        if (code != 0 || !there) return end(false, QStringLiteral("The player couldn't be unpacked."));
        if (!ready(&why)) return end(false, QStringLiteral("The player doesn't start on this computer: %1").arg(why));
        end(true, {});
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, archive](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        QFile::remove(archive);
        end(false, QStringLiteral("The player couldn't be unpacked: Windows' own unpacking program couldn't be started."));
    });
    p->start();
}

void PlayerLibrary::report(qint64 got, qint64 of)
{
    Jobs::Job j;
    j.id = QStringLiteral("tools/player");
    j.page = QStringLiteral("jellyfin");
    j.icon = QStringLiteral("download");
    j.title = QStringLiteral("Video Player");
    j.detail = got >= of ? QStringLiteral("Unpacking it") : QStringLiteral("%1 of %2").arg(core::fmt::size(got), core::fmt::size(of));
    if (got < of) {
        j.share = double(got) / double(of);
        j.stop = [this] { stop(); };
    }
    j.again = [this] { fetch(); };
    Jobs::it()->set(this, j);
}

void PlayerLibrary::end(bool ok, const QString& error)
{
    const QString id = QStringLiteral("tools/player");
    if (ok) Jobs::it()->done(id, QStringLiteral("Ready to play"));
    else if (error.isEmpty()) Jobs::it()->drop(id);
    else Jobs::it()->failed(id, error, QStringLiteral("The video player couldn't be fetched"));
    m_busy = false;
    emit done(ok, error);
}
