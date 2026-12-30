// The pictures of the server's files: film posters, pictures, the ones beside a video. They come over a connection of
// their own, so opening folders never waits for them; only what is on the screen is fetched, what was asked for last
// first; and what came once is kept on this PC (made small, up to a limit), so a folder opened again has them at once.
#pragma once

#include "SshConnection.h"
#include "core/FileKinds.h"

#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QSet>

class Thumbs : public QObject {
    Q_OBJECT
public:
    // cacheFolder: where the small copies are kept; empty: nowhere.
    explicit Thumbs(const QString& cacheFolder, QObject* parent = nullptr);
    ~Thumbs() override;

    // The page's connection is open: a second one like it. Without it (the server takes no more) the first one is used.
    void start(SshConnection* first);
    void stop();                                              // disconnected: nothing more is fetched
    // The line to use for work that mustn't hold the page up (the details pane's); null: not connected.
    SshConnection* line() const;

    // A folder was listed: which picture stands for each item (the ones inside its folders need a look at the server).
    void look(const QString& folder, const QList<core::RemoteEntry>& entries);
    // An item's picture, about `height` device pixels high (up to kLargest); null: none, or not here yet (arrived()
    // tells). Asking is wanting: call it for what's on the screen only.
    QPixmap picture(const QString& path, int height);
    bool has(const QString& path) const { return m_posters.contains(path) || m_given.contains(path); }
    core::files::Poster poster(const QString& path) const { return m_posters.value(path); }
    void give(const QString& path, const QImage& img);        // the README pictures and tests: this one, no server

    static constexpr int kLargest = 1000;
    // On a phone: less memory, and less room for the kept pictures (above that much the oldest go, down to two thirds).
    void setLimits(int memoryMB, int keptMB);
    bool on() const { return m_first; }
    bool ready(const QString& path) const;                    // picture() has something to show for it now
    int fetched() const { return m_fetched; }                 // tests: pictures read from the server
    bool idle() const { return m_wanted.isEmpty() && m_running == 0 && m_looking == 0; }   // tests, --screenshot
    static void trimCache(const QString& folder, qint64 above, qint64 to);   // the oldest go first

signals:
    void arrived(const QString& path);                        // its picture is here, or it is known now that it has one, or none any more

private:
    struct Want {
        QString path;
        int size = 0;
    };
    static int sizeFor(int height);
    QString cacheFile(const core::files::Poster& p) const;
    void next();
    void forget(const QString& path);                         // in memory: it's another picture now
    void lose(const QString& path);                           // it has no picture any more
    void done(const QString& path, int size, const core::files::Poster& of, const QImage& img, bool fromServer);

    QString m_cache;
    SshConnection* m_first = nullptr;
    SshConnection* m_second = nullptr;
    QString m_server;                                         // whose pictures these are (in the kept files' names)
    QHash<QString, core::files::Poster> m_posters;            // item -> its picture on the server
    QHash<QString, QImage> m_given;
    QCache<QString, QPixmap> m_ready;                         // "size|path"
    QList<Want> m_wanted;                                     // the last one is the most wanted
    QSet<QString> m_failed, m_asked;                          // "size|path": no picture in it; on its way
    int m_running = 0, m_reading = 0, m_looking = 0, m_fetched = 0, m_round = 0;
    qint64 m_kept = 220LL * 1024 * 1024;
};
