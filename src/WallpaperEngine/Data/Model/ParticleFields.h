#pragma once

#include <algorithm>
#include <cmath>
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
	return end == it->second.c_str () || !std::isfinite (value) ? fallback : value;
    }

    [[nodiscard]] int integer (const std::string_view key, const int fallback) const {
	// a number no int holds, or none at all, has no defined conversion
	const float value = this->number (key, static_cast<float> (fallback));
	return std::isfinite (value) ? static_cast<int> (std::clamp (value, -1e9f, 1e9f)) : fallback;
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

} // namespace WallpaperEngine::Data::Model
