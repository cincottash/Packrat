// What the window fetches itself: video thumbnails for the hover preview, the channel's picture and banner for
// Jellyfin, and the Jellyfin server's library refresh. Plus the Jellyfin API key in the system's credential store.
#pragma once

#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <functional>

class QNetworkAccessManager;

class Net : public QObject {
    Q_OBJECT
public:
    explicit Net(QObject* parent = nullptr);

    // The video's thumbnail: at once if it was fetched before, otherwise thumbnailReady() when it arrives.
    QImage thumbnail(const QString& videoId);
    // Saves the picture at url to path unless path exists already.
    void saveImage(const QString& url, const QString& path);
    // Jellyfin: GET /System/Info (Test Connection) and POST /Library/Refresh. done(ok, message).
    void jellyfinTest(const QString& server, const QString& key, std::function<void(bool, QString)> done);
    void jellyfinRefresh(const QString& server, const QString& key, std::function<void(bool, QString)> done);

signals:
    void thumbnailReady(const QString& videoId, const QImage& image);

private:
    QNetworkAccessManager* m_net;
    QCache<QString, QImage> m_thumbs{300};
    QSet<QString> m_asked;
};

// The Jellyfin API key: Windows Credential Manager on Windows; elsewhere a file in the app data folder that only
// the user can read (and the Activity log says so).
namespace secrets {
// name: what the secret is for ("jellyfin-api-key", "ssh/Media Server").
bool save(const QString& name, const QString& value);
QString load(const QString& name);
void remove(const QString& name);
// Where one is looked for in the Credential Manager: under the app's name, where it's saved, then under the name the app
// had before it was renamed. There it's only read, and cleared together with the new one (or it would come back).
QStringList places(const QString& name);
// For --screenshot: from here on this run finds none of the user's secrets (a picture shows how long a password is).
void hideAll();
// The Jellyfin API key.
inline bool save(const QString& value) { return save(QStringLiteral("jellyfin-api-key"), value); }
inline QString load() { return load(QStringLiteral("jellyfin-api-key")); }
inline void remove() { remove(QStringLiteral("jellyfin-api-key")); }
QString where();
QString keepText();             // on a check box: "Keep It in Windows Credential Manager"
}  // namespace secrets
