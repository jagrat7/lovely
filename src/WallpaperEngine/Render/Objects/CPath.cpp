#include "CPath.h"

using namespace WallpaperEngine::Render::Objects;

CPath::CPath (Wallpapers::CScene& scene, const Path& path) :
    CObject (scene, path), ScriptableObject (scene, path), m_path (path) {
    this->registerProperty ("origin", *path.origin->value);
    this->registerProperty ("angles", *path.groupAngles->value);
    this->registerProperty ("scale", *path.groupScale->value);
    this->registerProperty ("visible", *path.groupVisible->value);

    const auto watch = [this] (const std::string& name, DynamicValue& value) {
	this->registerProperty (name, value);
	m_forget.push_back (value.listen ([this] (const DynamicValue&, DynamicValue::UpdateSource) { m_changed = true; }));
    };
    watch ("pathquality", *path.quality->value);
    for (const auto& point : path.points) {
	const std::string name = "point" + point.id + "_";
	watch (name + "position", *point.position->value);
	watch (name + "incoming", *point.incoming->value);
	watch (name + "outgoing", *point.outgoing->value);
    }
}

CPath::~CPath () {
    for (const auto& forget : m_forget) {
	forget ();
    }
}

const PathCurve& CPath::getCurve () const {
    if (m_changed) {
	std::vector<PathCurvePoint> points;
	points.reserve (m_path.points.size ());
	for (const auto& point : m_path.points) {
	    points.push_back ({ .position = point.position->value->getVec3 (),
				.incoming = point.incoming->value->getVec3 (),
				.outgoing = point.outgoing->value->getVec3 (),
				.handles = static_cast<PathHandles> (point.handles) });
	}
	m_curve = PathCurve (std::move (points), m_path.closed, m_path.quality->value->getInt ());
	m_changed = false;
	m_version++;
    }
    return m_curve;
}
