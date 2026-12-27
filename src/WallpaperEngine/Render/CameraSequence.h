#pragma once

#include <functional>
#include <vector>

#include <glm/glm.hpp>

#include "WallpaperEngine/Data/Model/Object.h"

namespace WallpaperEngine::Render {

/** Where a camera is and how it sees: fov for 3D scenes, zoom for 2D ones. */
struct CameraPose {
    glm::vec3 eye { 0.0f, 0.0f, 1.0f };
    glm::vec3 center { 0.0f };
    glm::vec3 up { 0.0f, 1.0f, 0.0f };
    float fov = 50.0f;
    float zoom = 1.0f;
};

/**
 * Plays a camera's paths one after another, as Wallpaper Engine does: a Single path hands over to the next, picked
 * at random or in order, and a Loop or Mirror path never ends.
 */
class CameraSequence {
public:
    struct Rules {
	bool sequential = false;
	/** Starts over once every path has played; without it the last one holds its final pose */
	bool repeat = true;
    };
    /** Answers a number from 0 up to, and not including, the one it gets. */
    using Pick = std::function<size_t (size_t)>;

    CameraSequence (const std::vector<Data::Model::CameraPath>& paths, Rules rules, Pick pick);

    void advance (double seconds);
    /** The pose now: `rest`, with what the current path keys in its place. */
    [[nodiscard]] CameraPose pose (const CameraPose& rest) const;
    /** Every path played once and none is to follow. */
    [[nodiscard]] bool finished () const;
    [[nodiscard]] const Data::Model::CameraPath* current () const;
    void restart ();

private:
    [[nodiscard]] std::vector<size_t> eligible () const;
    void next ();

    const std::vector<Data::Model::CameraPath>& m_paths;
    Rules m_rules;
    Pick m_pick;
    /** Index of the path that plays, or -1 */
    int m_current = -1;
    double m_elapsed = 0.0;
    std::vector<bool> m_played;
    bool m_finished = false;
};
} // namespace WallpaperEngine::Render
