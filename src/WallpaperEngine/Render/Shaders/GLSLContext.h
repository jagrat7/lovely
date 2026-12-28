#pragma once

#include <memory>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace WallpaperEngine::Render::Shaders {
class GLSLContext {
public:
    /**
     * Types of shaders
     */
    enum UnitType { UnitType_Vertex = 0, UnitType_Fragment = 1 };

    /**
     * A linked vertex and fragment pair translated to the driver's GLSL
     */
    struct Translation {
	std::string vertex;
	std::string fragment;
	/** uniforms the vertex stage reads after preprocessing, like Wallpaper Engine's reflection of the stage */
	std::set<std::string> vertexUniforms;
	/** uniforms the fragment stage reads after preprocessing */
	std::set<std::string> fragmentUniforms;
    };

    GLSLContext ();
    ~GLSLContext ();

    [[nodiscard]] Translation toGlsl (const std::string& vertex, const std::string& fragment);

    /**
     * Frees GLSL's built-in functions, about 5 MB. The next shader that isn't translated yet reads them again
     */
    static void releaseBuiltIns ();

    [[nodiscard]] static GLSLContext& get ();

private:
    static std::unique_ptr<GLSLContext> sInstance;

    std::unordered_map<std::string, Translation> m_translations;
    size_t m_translationBytes = 0;
};
} // namespace WallpaperEngine::Render::Shaders