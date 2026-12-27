#pragma once

#include <cstdlib>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace WallpaperEngine::Data::Model {
/**
 * One emitter, initializer or operator of a particle definition: its name, and its fields as the file writes them.
 * Every read names the default Wallpaper Engine uses for a missing field.
 */
class ParticleFields {
public:
    ParticleFields () = default;
    ParticleFields (std::string name, std::map<std::string, std::string, std::less<>> values) :
	name (std::move (name)), m_values (std::move (values)) { }

    std::string name;

    [[nodiscard]] bool has (const std::string_view key) const { return this->m_values.contains (key); }

    [[nodiscard]] float number (const std::string_view key, const float fallback) const {
	const auto it = this->m_values.find (key);
	if (it == this->m_values.end ()) {
	    return fallback;
	}
	char* end = nullptr;
	const float value = std::strtof (it->second.c_str (), &end);
	return end == it->second.c_str () ? fallback : value;
    }

    [[nodiscard]] int integer (const std::string_view key, const int fallback) const {
	return static_cast<int> (this->number (key, static_cast<float> (fallback)));
    }

    [[nodiscard]] bool flag (const int bit, const int fallback = 0) const {
	return (this->integer ("flags", fallback) & bit) != 0;
    }

    /** A vector field. A bare number fills every axis. */
    [[nodiscard]] glm::vec3 vector (const std::string_view key, const glm::vec3 fallback) const {
	const auto it = this->m_values.find (key);
	return it == this->m_values.end () ? fallback : parseVector (it->second, fallback);
    }

    [[nodiscard]] std::string text (const std::string_view key, const std::string& fallback) const {
	const auto it = this->m_values.find (key);
	return it == this->m_values.end () ? fallback : it->second;
    }

    /** A list of vectors, which the parser joins with semicolons. */
    [[nodiscard]] std::vector<glm::vec3> vectors (const std::string_view key) const {
	std::vector<glm::vec3> result;
	const auto it = this->m_values.find (key);
	if (it == this->m_values.end ()) {
	    return result;
	}
	std::istringstream list (it->second);
	for (std::string entry; std::getline (list, entry, ';');) {
	    result.push_back (parseVector (entry, glm::vec3 (1.0f)));
	}
	return result;
    }

private:
    [[nodiscard]] static glm::vec3 parseVector (const std::string& value, const glm::vec3 fallback) {
	std::istringstream stream (value);
	glm::vec3 result = fallback;
	if (!(stream >> result.x)) {
	    return fallback;
	}
	if (!(stream >> result.y)) {
	    return glm::vec3 (result.x);
	}
	if (!(stream >> result.z)) {
	    result.z = 0.0f;
	}
	return result;
    }

    std::map<std::string, std::string, std::less<>> m_values;
};

/** A point of a path, relative to the path object, with Y up. */
struct PathPoint {
    glm::vec3 position;
    glm::vec3 incoming;
    glm::vec3 outgoing;
};

/** A path object's cubic curve. Automatic handles are already worked out. */
struct PathShape {
    std::vector<PathPoint> points;
    bool closed = false;
    /** 0, 1 or 2: how finely the curve is measured. */
    int quality = 1;
};
} // namespace WallpaperEngine::Data::Model
