// A made-up server for pictures of Storage Cleanup: films in the public domain, nothing of anybody's own.
#pragma once

#include "RoomRunner.h"

#include <QStringList>

namespace roomsample {

RoomRunner::Sample make();
QStringList chosen(const core::room::Found& f);   // what is ticked in the pictures

}  // namespace roomsample
