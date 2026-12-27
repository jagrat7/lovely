#pragma once

#include <quickjs.h>

#include "WallpaperEngine/Render/MotionPlayer.h"

namespace WallpaperEngine::Scripting {
/** The functions IAnimationLayer has for blend animations and state machines, in the order they are called by. */
inline constexpr const char* MOTION_FUNCTIONS[] = {
    "requestTarget",	 "getTarget",	       "getState",	      "getAvailableTargetRequests",
    "setBlendParameter", "getBlendParameter",  "resetBlendParameter", "resetBlendParameters",
};
inline constexpr int MOTION_FUNCTION_COUNT = 8;

/** Calls one on a layer's player, or answers as a layer that plays a clip does when it has none. */
JSValue
callMotionFunction (JSContext* ctx, Render::MotionPlayer* player, int function, int argc, JSValueConst* argv);
} // namespace WallpaperEngine::Scripting
