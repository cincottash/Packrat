// A made-up last check for the pictures of the app: old films that belong to everybody, on a server that doesn't exist.
#pragma once

#include "core/Convert.h"
#include "core/LibraryCheck.h"

#include <QJsonArray>
#include <QList>

namespace librarychecksample {

core::check::Report report();
QList<core::check::Ignored> ignored();
QList<core::check::File> files();              // what is in its folders, for the preview of new names
core::convert::Host host();                    // what ffmpeg can do there
core::convert::Probe probe(const core::check::Finding& f);   // what is in one of the files that have to be converted
QJsonArray subtitles(const core::check::Finding& f);         // what Jellyfin's search finds for it
QList<core::convert::State> conversions();     // one that is being converted, two that wait

}  // namespace librarychecksample
