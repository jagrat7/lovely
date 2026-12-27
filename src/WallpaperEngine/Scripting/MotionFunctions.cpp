#include "MotionFunctions.h"

#include <optional>
#include <string>

using WallpaperEngine::Render::MotionPlayer;

namespace {
std::optional<std::string> text (JSContext* ctx, const int argc, JSValueConst* argv, const int index) {
    if (index >= argc || !JS_IsString (argv[index])) {
	return std::nullopt;
    }
    const char* value = JS_ToCString (ctx, argv[index]);
    std::string result = value != nullptr ? value : "";
    JS_FreeCString (ctx, value);
    return result;
}

bool requestTarget (JSContext* ctx, MotionPlayer& player, const int argc, JSValueConst* argv) {
    const auto target = text (ctx, argc, argv, 0);
    if (!target.has_value ()) {
	return false;
    }
    bool force = false;
    std::optional<float> blend;
    if (argc > 1 && JS_IsObject (argv[1])) {
	JSValue policy = JS_GetPropertyStr (ctx, argv[1], "policy");
	const auto word = text (ctx, 1, &policy, 0);
	const bool given = !JS_IsUndefined (policy);
	JS_FreeValue (ctx, policy);
	if (given && word != "queue" && word != "force") {
	    return false;
	}
	force = word == "force";
	JSValue seconds = JS_GetPropertyStr (ctx, argv[1], "blend");
	double value = 0.0;
	if (!JS_IsUndefined (seconds)) {
	    JS_ToFloat64 (ctx, &value, seconds);
	    blend = static_cast<float> (value);
	}
	JS_FreeValue (ctx, seconds);
    }
    return player.requestTarget (*target, force, blend);
}
} // namespace

JSValue WallpaperEngine::Scripting::callMotionFunction (
    JSContext* ctx, MotionPlayer* player, const int function, const int argc, JSValueConst* argv
) {
    const auto name = text (ctx, argc, argv, 0);
    switch (function) {
	case 0:
	    return JS_NewBool (ctx, player != nullptr && requestTarget (ctx, *player, argc, argv));
	case 1:
	    return JS_NewString (ctx, player != nullptr ? player->getTarget ().c_str () : "");
	case 2:
	    return JS_NewString (ctx, player != nullptr ? player->getState ().c_str () : "");
	case 3:
	    {
		JSValue list = JS_NewArray (ctx);
		const auto names = player != nullptr ? player->getAvailableTargetRequests (name) : std::nullopt;
		uint32_t index = 0;
		for (const auto& target : names.value_or (std::vector<std::string> {})) {
		    JS_SetPropertyUint32 (ctx, list, index++, JS_NewString (ctx, target.c_str ()));
		}
		return list;
	    }
	case 4:
	    {
		double value = 0.0;
		const bool given = argc > 1 && JS_IsNumber (argv[1]) && !JS_ToFloat64 (ctx, &value, argv[1]);
		return JS_NewBool (
		    ctx, player != nullptr && name.has_value () && given
			&& player->setBlendParameter (*name, static_cast<float> (value))
		);
	    }
	case 5:
	    {
		const auto value = player != nullptr && name.has_value () ? player->getBlendParameter (*name) : std::nullopt;
		return value.has_value ()
		    ? JS_NewFloat64 (ctx, *value)
		    : JS_ThrowReferenceError (ctx, "Blend parameter does not exist on this animation layer.");
	    }
	case 6:
	    return JS_NewBool (ctx, player != nullptr && name.has_value () && player->resetBlendParameter (*name));
	case 7:
	    return JS_NewBool (ctx, player != nullptr && player->resetBlendParameters ());
	default:
	    return JS_UNDEFINED;
    }
}
