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

private:
    QJsonArray select(const JellyfinClient::Query& query, int* total) const;
};

void show(JellyfinClient& c);                                     // signed in there; nothing is asked or sent
void found(JellyfinClient& c);                                    // signed out, with the server found
QImage picture(const core::jelly::Picture& p);
core::jelly::Item item(const QString& name);                      // "The General"

}  // namespace jellyfinsample
