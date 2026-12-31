// Made-up feeds and rules for --sample and the pictures of the app. Their addresses end in ".example": there is no such place, and
// they are never asked (AutoDownloads::isMadeUp). Only titles in the public domain.
#pragma once

#include "core/AutoRules.h"

namespace autosample {
core::autodl::Book book(const QDateTime& now);
core::autodl::Library library();
QString shownRule();                           // the one that is chosen at first
}  // namespace autosample
