#pragma once

// Tracy's zones, in builds configured with -DLOVELY_TRACY=ON. Anywhere else they are nothing.
#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#else
#define ZoneScopedN(name)
#define FrameMark
#endif
