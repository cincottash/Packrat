#include "FilmSource.h"

#include "core/FileKinds.h"

#include <QDir>
#include <QFileInfo>

FileFilm::FileFilm(const QString& page, const QString& path, QObject* parent) : FilmSource(parent), m_page(page), m_path(path) {}

FileFilm::FileFilm(const QString& page, const RemoteFilm::Login& login, const QString& path, QObject* parent) : FilmSource(parent), m_page(page), m_path(path), m_remote(true), m_login(login) {}

QString FileFilm::id() const { return m_remote ? QStringLiteral("%1:%2%3").arg(m_login.profile.host).arg(m_login.profile.port).arg(m_path) : m_path; }

QString FileFilm::title() const { return m_path.section(QLatin1Char('/'), -1); }

QString FileFilm::about() const
{
    const QString folder = m_path.section(QLatin1Char('/'), 0, -2);
    return m_remote ? QStringLiteral("%1 on %2").arg(folder.isEmpty() ? QStringLiteral("/") : folder, m_login.profile.name) : QDir::toNativeSeparators(folder);
}

bool FileFilm::isSound() const { return core::files::kindOf(title(), false) == core::files::Kind::Music; }

void FileFilm::begin(double at)
{
    VideoEngine::Film f;
    f.title = title();
    f.start = qMax(0.0, at);
    if (m_remote) {
        f.reader = std::make_shared<RemoteFilm>(m_login, m_path);
    } else {
        if (!QFileInfo::exists(m_path)) return void(emit failed(QStringLiteral("The file isn't there any more.")));
        f.address = QDir::toNativeSeparators(m_path);
        f.besides = true;
    }
    emit ready(f);
}
