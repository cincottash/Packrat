// Torrent search with qBittorrent's search plugins (the "nova3" Python scripts): their results, read either from
// qBittorrent's Web API (/api/v2/search/...) or from the scripts run directly (nova2.py prints one result a line).
// No GUI and no network here.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::search {

struct Result {
    QString name;
    QString link;               // a magnet link or a .torrent URL
    QString site;               // the plugin's site ("https://thepiratebay.org")
    QString page;               // the result's description page on that site
    QString plugin;             // the plugin that found it ("piratebay"), when it is known
    qint64 bytes = -1;          // -1: unknown
    int seeds = -1, leech = -1;
    QDateTime published;
};

struct Plugin {
    QString name;               // "piratebay"
    QString fullName;           // "The Pirate Bay"
    QString url;
    QStringList categories;     // the categories it searches ("movies", "tv", ...)
    bool enabled = true;
};

// The categories qBittorrent's search knows, in its order ("all" first), and their names.
QStringList categories();
QString categoryName(const QString& key);

// One line of nova2.py: link|name (%-encoded)|size|seeds|leech|site|description page|publish date (-1 or a Unix time).
bool parseNovaLine(const QString& line, Result* r);
// nova2.py --capabilities: the plugins installed, with their names and categories.
QList<Plugin> parseCapabilities(const QByteArray& xml);
// qBittorrent's /api/v2/search/results and /api/v2/search/plugins.
QList<Result> parseQbtResults(const QByteArray& json, bool* running, int* total);
QList<Plugin> parseQbtPlugins(const QByteArray& json);

// What a magnet link says about its torrent: the hash it is known by in the engines' lists (40 hex digits, "" when it's broken),
// its name and its size as far as they are in it.
struct Magnet {
    QString hash, name;
    qint64 bytes = 0;
};
Magnet parseMagnet(const QString& link);

// The site's short name for the list ("thepiratebay.org").
QString siteName(const QString& url);

}  // namespace core::search
