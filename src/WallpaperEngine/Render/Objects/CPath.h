#pragma once

#include "PathCurve.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include <functional>
#include <vector>

namespace WallpaperEngine::Render::Objects {
/** A path layer: nothing to draw, but a curve that others follow, bend along or send particles down. */
class CPath final : virtual public CObject, public Scripting::ScriptableObject {
public:
    CPath (Wallpapers::CScene& scene, const Path& path);
    ~CPath () override;

    /** The curve as its points are now, in the path's own space. Animated and scripted points move it. */
    [[nodiscard]] const PathCurve& getCurve () const;

private:
    const Path& m_path;
    mutable PathCurve m_curve;
    mutable bool m_changed = true;
    std::vector<std::function<void ()>> m_forget = {};
};
} // namespace WallpaperEngine::Render::Objects
