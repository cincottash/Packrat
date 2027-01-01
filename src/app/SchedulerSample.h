// A made-up server with jobs, for the screenshots and the tests. Nothing of it is real.
#pragma once

#include "Scheduler.h"

namespace schedsample {

Scheduler::Sample make();
// what: "empty", "nocron", "refused"; anything else: as make()
Scheduler::Sample make(const QString& what);

}  // namespace schedsample
