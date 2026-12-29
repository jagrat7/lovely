#pragma once

#include <glm/vec2.hpp>
#include <nlohmann/json.hpp>
#include <optional>

namespace WallpaperEngine::Application {
/** How a show replaces what is on the screen, as the client asked for it. What it leaves out is as awww does it. */
struct Transition {
    enum class Type { Fade, Wipe, Wave, Grow };

    Type type = Type::Fade;
    /** Seconds */
    float duration = 3.0f;
    /** Degrees, for wipe and wave: 0 comes in from the right, 90 from the top */
    float angle = 45.0f;
    /** Where grow starts, as a share of the screen from its top left */
    glm::vec2 position = { 0.5f, 0.5f };

    /** From a show's `transition`, already checked by the dispatcher; nothing for "none" */
    [[nodiscard]] static std::optional<Transition> fromJson (const nlohmann::json& args);
};

/** How far a transition is. It stands still until the new wallpaper has something to show. */
class TransitionClock {
public:
    /** Longer steps count as this much, so that a transition does not skip ahead when a load blocks the engine */
    static constexpr float LONGEST_STEP = 0.1f;
    /** How long to wait for a wallpaper that shows nothing */
    static constexpr float PATIENCE = 5.0f;

    explicit TransitionClock (float duration);

    void tick (float seconds);
    /** The new wallpaper was drawn; the first time that gave a picture starts the clock */
    void drawn (bool picture);
    /** How much of the way the new wallpaper has come, 0 to 1, on awww's easing curve */
    [[nodiscard]] float progress () const;
    [[nodiscard]] bool done () const;

private:
    float m_duration;
    float m_waited = 0.0f;
    std::optional<float> m_elapsed;
};
} // namespace WallpaperEngine::Application
