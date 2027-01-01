// The files the torrent programs are still downloading, as the Torrents page last saw them (unfinished.json in the app data
// folder: a half film is one after a restart too, and while the engine is stopped). Staging and Transfer never offer them.
// A torrent that is paused or only checking counts, and so do files that stay when a half torrent is removed.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <optional>

namespace core {
struct QbtTorrent;
}

class HalfFiles : public QObject {
    Q_OBJECT
public:
    struct Half {
        QString path;               // the file, or the torrent's folder: everything in it
        QString engine, hash, torrent, state;
        double progress = 0;
        bool cutOff = false;        // its torrent was removed before it was complete ...
        QDateTime since;            // ... at this time
    };
    static HalfFiles& all();

    void look(const QString& engine, const QList<core::QbtTorrent>& list);   // what the engine has now
    void away(const QString& engine);                       // stopped or not connected: what was half stays half
    std::optional<Half> of(const QString& path);
    std::optional<Half> ofLink(const QString& path);        // also under another name of the same file (the source folder's)
    QString why(const Half& h) const;                       // for a tip: how far it is, and what to do
    bool isEmpty() { read(); return m_all.isEmpty(); }
    QStringList paths();                                    // of all of them (Sync Folders leaves them alone)

signals:
    void changed();                                         // other files than before are half

private:
    static QString keyOf(const QString& path);
    const Half* find(const QString& path) const;
    void read();                                            // the file, once for each app data folder
    void save() const;
    QString m_file;
    QHash<QString, Half> m_all;                             // by keyOf(path)
    QHash<QString, QDateTime> m_seen;                       // an engine that is looked at now -> its last look
    QHash<QString, QString> m_ids;                          // core::half::fileId -> keyOf(path)
    QDateTime m_idsAt;
};
