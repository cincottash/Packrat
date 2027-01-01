// What the Torrents page needs from a torrent program: start (sign in, or open the session), list, pause, resume,
// remove and add. Two engines: qBittorrent through its Web UI (QbtClient) and the app's own, built on libtorrent
// (BuiltinTorrents). Every call answers through its callback on the GUI thread.
#pragma once

#include "core/Services.h"
#include "core/TorrentSearch.h"

#include <QObject>
#include <QStringList>
#include <functional>

class TorrentEngine : public QObject {
    Q_OBJECT
public:
    using Done = std::function<void(bool ok, QString error)>;
    using QObject::QObject;

    // What add...() says to a torrent it has already: no fault, so not in red.
    static QString hasItAlready() { return QStringLiteral("That torrent is already in the list."); }

    virtual QString name() const = 0;        // shown: "qBittorrent v5.0.3", "Built-In Engine"
    virtual void start(Done done) = 0;       // sign in, or start the session
    virtual void stop() {}                   // the page disconnects: the built-in engine saves and stops
    virtual void torrents(std::function<void(bool ok, QList<core::QbtTorrent> list, QString error)> done) = 0;
    virtual void pause(const QStringList& hashes, Done done) = 0;
    virtual void resume(const QStringList& hashes, Done done) = 0;
    // Ok with a text: they are out of the list, but some files stay, and why.
    virtual void remove(const QStringList& hashes, bool deleteFiles, Done done) = 0;
    // Where the files go when they are to be deleted too.
    enum class FilesGo { Unknown, ForGood, Bin };
    virtual void filesGo(std::function<void(FilesGo)> done) { done(FilesGo::Unknown); }
    // Adding: ok with a text means it was taken but isn't in the list yet, and why.
    virtual void addUrls(const QStringList& urls, const QString& savePath, Done done) = 0;
    virtual void addFile(const QString& torrentFile, const QString& savePath, Done done) = 0;
    virtual void addSearchResult(const core::search::Result& result, const QString& savePath, Done done) { addUrls({result.link}, savePath, std::move(done)); }
    virtual void defaultSavePath(std::function<void(QString)> done) = 0;

signals:
    void message(const QString& text);       // something for the Activity log
    void trouble(const QString& text);       // ... that went wrong: red there
};
