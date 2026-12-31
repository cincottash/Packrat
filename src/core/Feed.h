// A torrent feed (RSS or Atom): what a web server sent, read into entries: a title, a size, a date and a link. Feeds are
// written by many programs, some of them badly: what can be read of a broken one is read. No network and no window here.
//
// The address of a private site's feed has a key in it that belongs to one person. It is never written into a log, a
// notification or a list: shown() is the address without it, hide() takes the addresses out of a sentence.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace core::feed {

inline constexpr qint64 kMostBytes = 8 * 1024 * 1024;   // a feed larger than this isn't one
inline constexpr int kMostEntries = 2000;

struct Entry {
    QString id;                 // its own in the feed, and the same at every look; nothing secret is in it
    QString title;
    qint64 bytes = -1;          // -1: the feed doesn't say
    QDateTime when;             // invalid: the feed doesn't say
    QString link;               // a magnet link, or the address of a .torrent file; empty: neither
    QString page;               // its page on the site
    QString hash;               // of the torrent, 40 small letters and digits, if it is known
    int seeds = -1;
};

struct Doc {
    bool ok = false;            // it is a feed (perhaps with nothing in it)
    bool broken = false;        // a part of it couldn't be read
    QString title;              // "Classic TV Archive"
    QString problem;            // why it isn't one, as a sentence
    QList<Entry> entries;       // as they came, each only once
};
Doc parse(const QByteArray& body, const QUrl& from = {});

qint64 sizeOf(const QString& text);             // "1.4 GiB", "700 MB", "734003200"; -1: no size
QDateTime dateOf(const QString& text);          // "Tue, 29 Dec 2026 14:02:00 GMT", "2026-12-29T14:02:00Z"

// ---- addresses
QString checked(const QString& typed, QString* problem);   // as it is used, "https://" added; empty: it isn't one, problem says why
QString shown(const QString& address);          // "tracker.example.org/rss?…"
bool hasSecret(const QString& address);         // a key, a password: the address is kept in the system's credential store
QString hide(const QString& text);              // every address in it as shown() has it; magnet links too

// ---- a .torrent file: what it really is, before anything is downloaded
struct TorrentFile {
    bool ok = false;
    QString name, hash;         // hash: as the engines call it (of a v2 torrent: empty)
    qint64 bytes = 0;
    int files = 0;
};
TorrentFile readTorrent(const QByteArray& data);

}  // namespace core::feed
