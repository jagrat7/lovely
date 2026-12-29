#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unistd.h>

#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::Render::Shaders;

// The shader names its sampler for the depth in a macro that a function of an include reads
TEST_CASE ("a shader with soft blending translates, whichever slot it reads the depth from", "[shaders]") {
    const auto root = std::filesystem::temp_directory_path () / ("lwe-soft-blending-" + std::to_string (::getpid ()));
    std::filesystem::create_directories (root / "shaders");
    const auto write = [&root] (const std::string& name, const std::string& text) {
	std::ofstream (root / "shaders" / name) << text;
    };

    const std::string depth = GENERATE ("g_Texture2", "g_Texture8");
    // a slot the depth isn't in holds an ordinary texture
    const std::string other = depth == "g_Texture2" ? "g_Texture1" : "g_Texture2";
    const int blending = GENERATE (0, 1);
    const bool includeInside = GENERATE (false, true);
    CAPTURE (depth, blending, includeInside);

    write (
	"nearness.h",
	"float Nearness(vec2 at, float mine) { return saturate(texSample2D(SOFTBLEND_DEPTH_SAMPLER, at).r - mine); }\n"
    );
    write (
	"soft.vert",
	"attribute vec3 a_Position;\nvarying vec2 v_TexCoord;\n"
	"void main() {\n\tgl_Position = vec4(a_Position, 1.0);\n\tv_TexCoord = a_Position.xy;\n}\n"
    );
    const std::string include = "#include \"nearness.h\"\n";
    write (
	"soft.frag",
	(includeInside ? "" : include) + "varying vec2 v_TexCoord;\nuniform sampler2D g_Texture0;\nuniform sampler2D " + other
	    + ";\n#if SOFTBLENDING\n#define SOFTBLEND_DEPTH_SAMPLER " + depth + "\nuniform sampler2D " + depth + ";\n"
	    + (includeInside ? include : "")
	    + "#endif\nvoid main() {\n\tgl_FragColor = texSample2D(g_Texture0, v_TexCoord) + texSample2D(" + other
	    + ", v_TexCoord);\n#if SOFTBLENDING\n\tgl_FragColor.a *= Nearness(v_TexCoord, 0.5);\n#endif\n}\n"
    );

    auto container = std::make_unique<Container> ();
    container->mount (root, "/");
    const AssetLocator locator (std::move (container));
    const ComboMap combos { { "SOFTBLENDING", blending } };
    const ComboMap overrides;
    const TextureMap textures;
    const ShaderConstantMap constants;
    Shader shader (locator, "soft", combos, overrides, textures, textures, constants, constants);

    const auto translated = GLSLContext::get ().toGlsl (shader.vertex (), shader.fragment ());
    const auto reads = [&translated] (const std::string& sampler) {
	return translated.fragment.find ("texture(" + sampler + ",") != std::string::npos;
    };
    CHECK (reads ("g_Texture0"));
    CHECK (reads (other));
    // the depth is a white pixel in a slot of its own, and what is in the shader's slot is left alone
    CHECK (reads ("g_Texture15") == (blending == 1));
    CHECK_FALSE (reads (depth));
    CHECK (shader.getFragment ().getPaintDefaultColors ().at (15) == glm::vec4 (1.0f));

    std::filesystem::remove_all (root);
}
