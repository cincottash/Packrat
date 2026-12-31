// A made-up last check for the pictures of the app: old films that belong to everybody, on a server that doesn't exist.
#pragma once

#include "core/LibraryCheck.h"

namespace librarychecksample {

core::check::Report report();
QList<core::check::Ignored> ignored();
QList<core::check::File> files();              // what is in its folders, for the preview of new names

}  // namespace librarychecksample
