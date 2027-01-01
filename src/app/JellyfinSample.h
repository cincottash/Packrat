// A made-up Jellyfin server: old films that belong to everybody, with drawn posters. The pictures of the app show it, and
// the tests' stand-in server answers with it.
#pragma once

#include "JellyfinClient.h"

namespace jellyfinsample {

// What it knows, in Jellyfin's own words, so that a test can change it as Jellyfin would.
struct World {
    explicit World(const QDateTime& now = QDateTime::currentDateTimeUtc());
    QDateTime now;
    QHash<QString, QJsonValue> plain;                             // "/Users" and the like: answered as they are
    QList<QJsonObject> items;                                     // movies, shows, seasons, episodes, albums, songs, people
    // The answer to a question; empty: there is no such thing.
    QByteArray answer(const QString& path, const JellyfinClient::Query& query) const;
    QJsonObject item(const QString& id) const;
    QByteArray log(const QString& name) const;
    // For Watch Statistics: a longer activity log than the few lines in plain, and what each user has watched. Told only when
    // it is asked as that page asks (1000 lines at once; with enableUserData).
    QJsonArray watched;                                           // the log's lines, the newest first
    QHash<QString, QJsonObject> seen;                             // "kim/bonanza-1-2": its UserData
    // For Pictures and Details: more collections, told only when they are asked for as that page asks (2000 at once), and what
    // each holds ("Holds": ids).
    QList<QJsonObject> sets;

private:
    QJsonArray select(const JellyfinClient::Query& query, int* total) const;
    void watch();
    void dress();
};

void show(JellyfinClient& c);                                     // signed in there; nothing is asked or sent
void found(JellyfinClient& c);                                    // signed out, with the server found
QImage picture(const core::jelly::Picture& p);
QImage found(const QString& address);                             // one that Jellyfin found on the web: "sample:Primary/metropolis/3"
core::jelly::Item item(const QString& name);                      // "The General"

}  // namespace jellyfinsample
