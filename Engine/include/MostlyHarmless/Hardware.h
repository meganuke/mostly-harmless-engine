#pragma once

#include "MostlyHarmless/Api.h"

namespace mh
{

// Logical processors on this machine. The first call reads it and keeps it.
MH_API unsigned hardwareThreadCount();

} // namespace mh
