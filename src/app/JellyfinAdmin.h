// The admin half of the Jellyfin page, as Jellyfin's own admin panel has it (and Watch Statistics, JellyfinStats.h): Dashboard, Users, Libraries, Playback, Devices,
// Activity, Tasks, Plugins, Network, API Keys, Backups, Logs and Settings. Only administrators get to it.
//
// Whatever takes something away asks first. Nothing here deletes a media file: a library that is removed is only taken off
// Jellyfin's list.
#pragma once

#include "JellyfinPlaces.h"

namespace jellyadmin {

struct Entry {
    QString id, name, icon;
};
QList<Entry> entries();                                           // in the menu's order: {"dashboard", "Dashboard", "overview"}
JellyPlace* make(const QString& id, JellyfinClient& c, Settings& s, JellyActions& a);   // null: there is none of that name

}  // namespace jellyadmin
