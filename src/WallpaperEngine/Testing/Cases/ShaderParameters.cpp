#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <unistd.h>

#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h"

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::Render::Shaders;

namespace {
struct ShaderFolder {
    ShaderFolder () :
	root (std::filesystem::temp_directory_path () / ("lwe-shader-parameters-" + std::to_string (::getpid ()))) {
	std::filesystem::remove_all (this->root);
	std::filesystem::create_directories (this->root / "shaders");
    }
    ~ShaderFolder () { std::filesystem::remove_all (this->root); }

    void write (const std::string& name, const std::string& text) const {
	std::ofstream (this->root / "shaders" / name) << text;
    }

    [[nodiscard]] AssetLocator locator () const {
	auto container = std::make_unique<Container> ();
	container->mount (this->root, "/");
	return AssetLocator (std::move (container));
    }

    const std::filesystem::path root;
};

struct Compiled {
    Compiled (const AssetLocator& locator, const std::string& name, ComboMap combos) :
	combos (std::move (combos)), shader (
					 locator, name, this->combos, this->overrideCombos, this->textures,
					 this->textures, this->constants, this->constants
				     ) {
	this->translation = this->shader.translate ();
	this->shader.retainActiveParameters (this->translation);
    }

    ComboMap combos;
    ComboMap overrideCombos;
    TextureMap textures;
    ShaderConstantMap constants;
    Shader shader;
    GLSLContext::Translation translation;
};

// a vertex shader with nothing special, whose v_TexCoord is a vec4
const std::string PLAIN_VERTEX = "attribute vec3 a_Position;\n"
				 "attribute vec2 a_TexCoord;\n"
				 "varying vec4 v_TexCoord;\n"
				 "varying float v_Fade;\n"
				 "void main() {\n"
				 "\tgl_Position = vec4(a_Position, 1.0);\n"
				 "\tv_TexCoord = a_TexCoord.xyxy;\n"
				 "\tv_Fade = a_Position.z;\n"
				 "}\n";
} // namespace

// Foliage Sway declares g_Speed and g_Phase in both stages, with different material keys and defaults, and reads
// them only in the stage the MODE combo selects. Wallpaper Engine keeps a stage's annotation only for the uniforms its
// reflection of the compiled stage marks as used (0x1400daa90), so the UV mode gets the fragment's 5 and .5.
TEST_CASE ("a stage's parameters are only the uniforms it reads", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"sway.vert",
	"uniform mat4 g_ModelViewProjectionMatrix;\n"
	"uniform float g_Time;\n"
	"uniform float g_Speed; // {\"material\":\"speed\",\"default\":1}\n"
	"uniform float g_Phase; // {\"material\":\"phase\",\"default\":0}\n"
	"attribute vec3 a_Position;\n"
	"void main() {\n"
	"#if MODE == 1\n"
	"\tgl_Position = mul(vec4(a_Position + sin(g_Phase + g_Speed * g_Time), 1.0), g_ModelViewProjectionMatrix);\n"
	"#else\n"
	"\tgl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);\n"
	"#endif\n"
	"}\n"
    );
    folder.write (
	"sway.frag",
	"// [COMBO] {\"material\":\"mode\",\"combo\":\"MODE\",\"type\":\"options\",\"default\":0}\n"
	"uniform float g_Time;\n"
	"uniform float g_Speed; // {\"material\":\"speeduv\",\"default\":5}\n"
	"uniform float g_Phase; // {\"material\":\"phase\",\"default\":0.5}\n"
	"void main() {\n"
	"#if MODE == 0\n"
	"\tgl_FragColor = vec4(sin(g_Phase + g_Speed * g_Time));\n"
	"#else\n"
	"\tgl_FragColor = vec4(1.0);\n"
	"#endif\n"
	"}\n"
    );
    const auto locator = folder.locator ();

    SECTION ("UV mode takes the fragment's declarations") {
	const Compiled uv (locator, "sway", { { "MODE", 0 } });

	CHECK (uv.shader.getVertex ().getParameters ().empty ());
	CHECK (uv.shader.findParameter ("speed").vertex == nullptr);
	CHECK (uv.shader.findParameter ("speed").fragment == nullptr);

	const auto speed = uv.shader.findParameter ("speeduv");
	REQUIRE (speed.fragment != nullptr);
	CHECK (speed.fragment->getFloat () == 5.0f);

	const auto phase = uv.shader.findParameter ("phase");
	CHECK (phase.vertex == nullptr);
	REQUIRE (phase.fragment != nullptr);
	CHECK (phase.fragment->getFloat () == 0.5f);
    }

    SECTION ("vertex mode takes the vertex declarations") {
	const Compiled vertex (locator, "sway", { { "MODE", 1 } });

	CHECK (vertex.shader.getFragment ().getParameters ().empty ());
	CHECK (vertex.shader.findParameter ("speeduv").fragment == nullptr);

	const auto speed = vertex.shader.findParameter ("speed");
	REQUIRE (speed.vertex != nullptr);
	CHECK (speed.vertex->getFloat () == 1.0f);

	const auto phase = vertex.shader.findParameter ("phase");
	CHECK (phase.fragment == nullptr);
	REQUIRE (phase.vertex != nullptr);
	CHECK (phase.vertex->getFloat () == 0.0f);
    }
}

// Clouds declares g_CloudSpeeds as a vec2 in the vertex stage under PERSPECTIVE == 0 and as a vec4 in the fragment
// stage otherwise; with perspective on, the dead vec2 must not decide the type uploaded to the live vec4.
TEST_CASE ("a declaration the combos switch off doesn't shadow the live one", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"clouds.vert",
	"// [COMBO] {\"material\":\"perspective\",\"combo\":\"PERSPECTIVE\",\"type\":\"options\",\"default\":0}\n"
	"uniform mat4 g_ModelViewProjectionMatrix;\n"
	"attribute vec3 a_Position;\n"
	"#if PERSPECTIVE == 0\n"
	"uniform float g_Time;\n"
	"uniform vec2 g_CloudSpeeds; // {\"material\":\"speed\",\"default\":\"0.01 -0.02\"}\n"
	"varying vec2 v_Scroll;\n"
	"#endif\n"
	"void main() {\n"
	"\tgl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);\n"
	"#if PERSPECTIVE == 0\n"
	"\tv_Scroll = g_CloudSpeeds * g_Time;\n"
	"#endif\n"
	"}\n"
    );
    folder.write (
	"clouds.frag",
	"// [COMBO] {\"material\":\"blend\",\"combo\":\"BLENDMODE\",\"type\":\"imageblending\",\"default\":0}\n"
	"#if PERSPECTIVE == 0\n"
	"varying vec2 v_Scroll;\n"
	"#else\n"
	"uniform float g_Time;\n"
	"uniform vec4 g_CloudSpeeds; // {\"material\":\"speed\",\"default\":\"0.01 0.01 -0.02 -0.02\"}\n"
	"#endif\n"
	"void main() {\n"
	"#if PERSPECTIVE == 0\n"
	"\tgl_FragColor = vec4(v_Scroll, 0.0, 1.0);\n"
	"#else\n"
	"\tgl_FragColor = g_CloudSpeeds * g_Time;\n"
	"#endif\n"
	"}\n"
    );
    const auto locator = folder.locator ();

    SECTION ("perspective on") {
	const Compiled perspective (locator, "clouds", { { "PERSPECTIVE", 1 } });
	const auto speed = perspective.shader.findParameter ("speed");

	CHECK (speed.vertex == nullptr);
	REQUIRE (speed.fragment != nullptr);
	CHECK (speed.fragment->is<Variables::ShaderVariableVector4> ());
	CHECK (speed.fragment->getName () == "g_CloudSpeeds");
    }

    SECTION ("perspective off") {
	const Compiled flat (locator, "clouds", { { "PERSPECTIVE", 0 } });
	const auto speed = flat.shader.findParameter ("speed");

	CHECK (speed.fragment == nullptr);
	REQUIRE (speed.vertex != nullptr);
	CHECK_FALSE (speed.vertex->is<Variables::ShaderVariableVector4> ());
    }
}

TEST_CASE ("the translation lists the uniforms each stage reads", "[shaders]") {
    const auto translation = GLSLContext::get ().toGlsl (
	"#version 330\n"
	"uniform float a;\n"
	"uniform float unused;\n"
	"uniform float both;\n"
	"void main() { gl_Position = vec4(a + both); }\n",
	"#version 330\n"
	"uniform sampler2D g_Texture0;\n"
	"uniform float both;\n"
	"uniform float unused;\n"
	"out vec4 color;\n"
	"void main() { color = texture(g_Texture0, vec2(both)); }\n"
    );

    CHECK (translation.vertexUniforms == std::set<std::string> { "a", "both" });
    CHECK (translation.fragmentUniforms == std::set<std::string> { "g_Texture0", "both" });
}

// Wallpaper Engine adds TEX<slot>FORMAT only for samplers whose annotation sets "formatcombo" (0x1401a1d10 reads the
// bool 0x140169220 stored per slot); Light Shafts' gradient and Refraction's normal map ask for it.
TEST_CASE ("samplers annotated formatcombo ask for a TEX<slot>FORMAT combo", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"formats.vert", "attribute vec3 a_Position;\nvoid main() {\n\tgl_Position = vec4(a_Position, 1.0);\n}\n"
    );
    folder.write (
	"formats.frag",
	"// [COMBO] {\"material\":\"rendering\",\"combo\":\"RENDERING\",\"type\":\"options\",\"default\":0}\n"
	"uniform sampler2D g_Texture0; // {\"hidden\":true}\n"
	"uniform sampler2D g_Texture1; // "
	"{\"label\":\"normal\",\"default\":\"\",\"format\":\"normalmap\",\"formatcombo\":true}\n"
	"#if RENDERING == 1\n"
	"uniform sampler2D g_Texture2; // "
	"{\"label\":\"gradient\",\"default\":\"gradient/gradient_iridescent\",\"formatcombo\":true}\n"
	"#endif\n"
	"uniform sampler2D g_Texture3; // {\"label\":\"mask\",\"formatcombo\":false}\n"
	"void main() {\n"
	"\tgl_FragColor = texSample2D(g_Texture0, vec2(0.5)) + texSample2D(g_Texture1, vec2(0.5)) + "
	"texSample2D(g_Texture3, vec2(0.5));\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "formats", { { "RENDERING", 0 } });

    // the raw-source scan sees samplers in branches the combos switch off too
    CHECK (shader.shader.getFragment ().getFormatComboSlots () == std::set<int> { 1, 2 });
    CHECK (shader.shader.getVertex ().getFormatComboSlots ().empty ());
}

// HLSL accepts names GLSL reserves; Blend and Blend Gradient declare a local `input` in their WRITEALPHA branch, which
// glslang refused, so the whole effect was skipped.
TEST_CASE ("names GLSL reserves but HLSL accepts are renamed", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"reserved.vert",
	"attribute vec3 a_Position;\n"
	"attribute vec2 a_TexCoord;\n"
	"varying vec2 output;\n"
	"void main() {\n"
	"\toutput = a_TexCoord;\n"
	"\tgl_Position = vec4(a_Position, 1.0);\n"
	"}\n"
    );
    folder.write (
	"reserved.frag",
	"uniform sampler2D g_Texture0; // {\"hidden\":true}\n"
	"varying vec2 output;\n"
	"struct Sample { vec4 filter; };\n"
	"void main() {\n"
	"\tvec4 input = texSample2D(g_Texture0, output);\n"
	"\tSample smooth;\n"
	"\tsmooth.filter = input;\n"
	"\tvec3 flat = smooth.filter.rgb;\n"
	"\tgl_FragColor = vec4(flat, input.a);\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const ComboMap combos;
    const TextureMap textures;
    const ShaderConstantMap constants;
    Shader shader (locator, "reserved", combos, combos, textures, textures, constants, constants);

    GLSLContext::Translation translation;
    REQUIRE_NOTHROW (translation = GLSLContext::get ().toGlsl (shader.vertex (), shader.fragment ()));
    CHECK (translation.fragmentUniforms == std::set<std::string> { "g_Texture0" });
    CHECK (translation.vertex.find ("_lwe_output") != std::string::npos);
    CHECK (translation.fragment.find ("_lwe_output") != std::string::npos);
}

// The pass finds uniforms and attributes by name, so a reserved word declared as one is not renamed. GLSL still
// rejects such a declaration; no built-in or Workshop shader has one, so only locals like Blend's `input` are renamed
TEST_CASE ("reserved words declared as uniforms are not renamed, locals are", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"named.vert", "attribute vec3 a_Position;\nvoid main() {\n\tgl_Position = vec4(a_Position, 1.0);\n}\n"
    );
    folder.write (
	"named.frag",
	"uniform float filter; // {\"material\":\"filter\",\"default\":1}\n"
	"void main() {\n"
	"\tvec4 input = vec4(filter);\n"
	"\tgl_FragColor = input;\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const ComboMap combos;
    const TextureMap textures;
    const ShaderConstantMap constants;
    Shader shader (locator, "named", combos, combos, textures, textures, constants, constants);
    const auto& fragment = shader.fragment ();

    CHECK (fragment.find ("#define input _lwe_input") != std::string::npos);
    CHECK (fragment.find ("#define filter") == std::string::npos);
    CHECK (shader.vertex ().find ("_lwe_") == std::string::npos);
}

// Refraction's normal map is annotated "default":"". Wallpaper Engine only looks a default up when its name isn't empty
// (0x14014d970, 0x1401a1d10), so the slot stays unbound instead of asking for a texture named "".
TEST_CASE ("an empty texture default is no default", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"defaults.vert", "attribute vec3 a_Position;\nvoid main() {\n\tgl_Position = vec4(a_Position, 1.0);\n}\n"
    );
    folder.write (
	"defaults.frag",
	"uniform sampler2D g_Texture0; // {\"hidden\":true}\n"
	"uniform sampler2D g_Texture1; // {\"label\":\"normal\",\"default\":\"\",\"format\":\"normalmap\"}\n"
	"uniform sampler2D g_Texture2; // {\"label\":\"noise\",\"default\":\"util/noise\"}\n"
	"void main() {\n"
	"\tgl_FragColor = texSample2D(g_Texture0, vec2(0.5)) + texSample2D(g_Texture1, vec2(0.5)) + "
	"texSample2D(g_Texture2, vec2(0.5));\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "defaults", {});
    const auto& textures = shader.shader.getFragment ().getTextures ();

    CHECK_FALSE (textures.contains (1));
    REQUIRE (textures.contains (2));
    CHECK (textures.at (2) == "util/noise");
}

// Includes go before the #if block that holds the last declaration before main(), so every branch sees them. A
// shader whose first line opens that block has nothing before it: the includes go at the very start, not inside the
// directive.
TEST_CASE ("includes before an #if on the first line keep the directive whole", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("lineone_common.h", "vec3 lineOneOffset(vec3 position) {\n\treturn position * 0.5;\n}\n");
    folder.write (
	"lineone.vert",
	"#if MODE == 1\n"
	"#include \"lineone_common.h\"\n"
	"attribute vec3 a_Position;\n"
	"void main() {\n"
	"\tgl_Position = vec4(lineOneOffset(a_Position), 1.0);\n"
	"}\n"
	"#else\n"
	"attribute vec3 a_Position;\n"
	"void main() {\n"
	"\tgl_Position = vec4(a_Position, 1.0);\n"
	"}\n"
	"#endif\n"
    );
    folder.write ("lineone.frag", "void main() {\n\tgl_FragColor = vec4(1.0);\n}\n");
    const auto locator = folder.locator ();

    for (const int mode : { 0, 1 }) {
	Compiled shader (locator, "lineone", { { "MODE", mode } });
	const std::string vertex = shader.shader.vertex ();
	// the include takes a copy of the directive along, so the shader's own is the last one
	const size_t directive = vertex.rfind ("#if MODE == 1\n");

	REQUIRE (directive != std::string::npos);
	CHECK (vertex.find ("vec3 lineOneOffset") < directive);
    }
}

// Regression: the vertex shader of the Simple Audio Bars effect has one #endif too many, and its layer was drawn as a
// plain white box.
TEST_CASE ("an #endif that closes nothing is passed over", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"bars.vert",
	"uniform mat4 g_ModelViewProjectionMatrix;\n"
	"uniform float g_On; // {\"material\":\"on\",\"default\":1}\n"
	"uniform float g_Off; // {\"material\":\"off\",\"default\":2}\n"
	"attribute vec3 a_Position;\n"
	"void main() {\n"
	"\tvec3 at = a_Position;\n"
	"#if SHAPE == 1\n"
	"#ifdef NEVER\n"
	"\tat *= g_Off;\n"
	"#endif\n"
	"\tat *= g_On;\n"
	"#endif\n"
	"\n"
	" # endif\r\n"
	"#endif\n"
	"#if SHAPE == 2\n"
	"\tat *= g_Off;\n"
	"#endif\n"
	"\tgl_Position = mul(vec4(at, 1.0), g_ModelViewProjectionMatrix);\n"
	"}\n"
    );
    folder.write (
	"bars.frag",
	"// [COMBO] {\"material\":\"shape\",\"combo\":\"SHAPE\",\"type\":\"options\",\"default\":0}\n"
	"void main() {\n\tgl_FragColor = vec4(1.0);\n}\n"
    );
    const auto locator = folder.locator ();
    const Compiled bars (locator, "bars", { { "SHAPE", 1 } });

    CHECK (bars.shader.findParameter ("on").vertex != nullptr);
    CHECK (bars.shader.findParameter ("off").vertex == nullptr);
}

// Regression: Simple Audio Bars turns its bars around by changing v_TexCoord in the fragment shader. HLSL lets it, GLSL
// doesn't, and its layer was drawn as a plain white box.
TEST_CASE ("a fragment shader may change its varyings", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("turned.vert", PLAIN_VERTEX);
    folder.write (
	"turned.frag",
	"varying vec4 v_TexCoord; // from the vertex shader\n"
	"varying float v_Fade;\n"
	"uniform sampler2D g_Texture0;\n"
	"vec2 centred(vec2 v_TexCoord) { v_TexCoord -= 0.5; return v_TexCoord; }\n"
	"void main() {\n"
	"\tv_TexCoord . y = 1.0 - v_TexCoord.y;\n"
	"\tv_TexCoord.xy = v_TexCoord.yx;\n"
	"\tv_TexCoord[2]++;\n"
	"#if TURNED\n"
	"\tv_Fade *= 0.5;\n"
	"#endif\n"
	"\tgl_FragColor = texSample2D(g_Texture0, centred(v_TexCoord.xy)) * v_Fade;\n"
	"}\n"
    );
    const auto locator = folder.locator ();

    for (const int turned : { 0, 1 }) {
	const Compiled shader (locator, "turned", { { "TURNED", turned } });
	// both stages still meet under the names the shader gave
	CHECK (shader.translation.vertex.find ("out vec4 v_TexCoord;") != std::string::npos);
	CHECK (shader.translation.fragment.find ("in vec4 v_TexCoord;") != std::string::npos);
	CHECK (shader.translation.fragmentUniforms.contains ("g_Texture0"));
    }
}

// Regression: effects that follow the pointer or draw constellations multiply a vec4 with a vec2, which HLSL cuts to a
// vec2, and were skipped.
TEST_CASE ("the longer of two vectors is cut down to the shorter one", "[shaders]") {
    const ShaderFolder folder;
    const std::string line = GENERATE (
	"vec2 at = v_TexCoord * u_Size;", "vec2 at = u_Size - v_TexCoord;",
	"vec2 at = (v_TexCoord * 2.0 - 1.0 - u_Size) / u_Size;", "vec2 at = u_Size; at *= v_TexCoord;",
	"vec2 at = u_Size * vec3(1.0, 2.0, 3.0);"
    );
    CAPTURE (line);
    folder.write ("cut.vert", PLAIN_VERTEX);
    folder.write (
	"cut.frag",
	"varying vec4 v_TexCoord;\nuniform vec2 u_Size;\nuniform sampler2D g_Texture0;\nvoid main() {\n\t" + line
	    + "\n\tgl_FragColor = texSample2D(g_Texture0, at);\n}\n"
    );
    const auto locator = folder.locator ();

    const Compiled shader (locator, "cut", {});
    CHECK (shader.translation.fragmentUniforms.contains ("u_Size"));
}

// Regression: an audio circle declares v_TexCoord as a vec4 in the vertex shader and a vec2 in the fragment shader. It
// was made a vec4 in both, and "vec2 at = v_TexCoord;" reached NVIDIA's compiler as it was, which refused it.
TEST_CASE ("a varying shorter in one stage keeps its length there", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("circle.vert", PLAIN_VERTEX);
    folder.write (
	"circle.frag",
	"varying vec2 v_TexCoord;\n"
	"void main() {\n"
	"\tvec2 at = v_TexCoord;\n"
	"\tat = abs(v_TexCoord) + -v_TexCoord * at.x;\n"
	"\tgl_FragColor = vec4(at, v_TexCoord.y, 1.0);\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "circle", {});
    const std::string code = shader.translation.fragment.substr (0, shader.translation.fragment.find ("#if 0"));

    REQUIRE (code.find ("in vec4 v_TexCoord;") != std::string::npos);

    for (size_t at = code.find ("v_TexCoord", code.find ("void main")); at != std::string::npos;
	 at = code.find ("v_TexCoord", at + 1)) {
	CHECK (code[at + std::string ("v_TexCoord").size ()] == '.');
    }
}

// Regression: a sway effect's functions use M_PI above its last varying, while the includes went below that.
TEST_CASE ("functions above the last varying reach the includes", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("numbers.h", "#include \"more.h\"\nfloat turn(float x) { return x * M_PI; }\n");
    folder.write ("more.h", "#define M_PI 3.14159265359\n");
    folder.write ("early.vert", PLAIN_VERTEX);
    folder.write (
	"early.frag",
	"#include \"numbers.h\"\n"
	"uniform float u_Speed; // {\"material\":\"speed\",\"default\":2}\n"
	"float half_turn(float x) { return turn(x) * 0.5 + M_PI; }\n"
	"varying vec4 v_TexCoord;\n"
	"void main() {\n"
	"\tgl_FragColor = vec4(half_turn(v_TexCoord.x * u_Speed));\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "early", {});

    // read again for the second try, and still there once
    REQUIRE (shader.shader.getFragment ().getParameters ().size () == 1);
    CHECK (shader.shader.findParameter ("speed").fragment->getFloat () == 2.0f);
}

// Regression: a tone mapping effect has its own log10, which the macro of that name turned into nonsense.
TEST_CASE ("a shader's own function wins over the macro of that name", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("tone.vert", PLAIN_VERTEX);
    folder.write (
	"tone.frag",
	"varying vec4 v_TexCoord;\n"
	"uniform float u_Own;\n"
	"float before(float x) { return log10(x) + saturate(x); }\n"
	"#if GLSL\n"
	"float log10(float x) { return log(x) / u_Own; }\n"
	"#endif\n"
	"void main() {\n"
	"\tgl_FragColor = vec4(before(v_TexCoord.x) + log10(v_TexCoord.y));\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "tone", {});

    CHECK (shader.translation.fragmentUniforms.contains ("u_Own"));
}

// Regression: an audio bar effect ends a directive with a semicolon, which HLSL's preprocessor passes over.
TEST_CASE ("what follows a directive is passed over", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("bar.vert", PLAIN_VERTEX);
    folder.write (
	"bar.frag",
	"uniform float u_Few;\n"
	"uniform float u_Many;\n"
	"void main() {\n"
	"#if SAMPLES == 16;\n"
	"\tgl_FragColor = vec4(u_Few);\n"
	"#elif SAMPLES == 32;\n"
	"\tgl_FragColor = vec4(u_Many);\n"
	"#endif;\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "bar", { { "SAMPLES", 32 } });

    CHECK (shader.translation.fragmentUniforms == std::set<std::string> { "u_Many" });
}

// Regression: a hue effect gives its speed a range of [0,01]. The whole annotation was dropped for it, so the speed was
// 0 and the colors stood still. Wallpaper Engine reads annotations with JsonCpp, which takes the number.
TEST_CASE ("a number may start with a zero in an annotation", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("hue.vert", PLAIN_VERTEX);
    folder.write (
	"hue.frag",
	"uniform float u_Speed; // {\"material\":\"Speed\",\"range\":[-01,010.05],\"default\":007}\n"
	"uniform float u_Name; // {\"material\":\"say \\\"001\\\" 002\",\"default\":0.50,\"range\":[00,1e05]}\n"
	"void main() {\n\tgl_FragColor = vec4(u_Speed + u_Name);\n}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "hue", {});

    REQUIRE (shader.shader.findParameter ("Speed").fragment != nullptr);
    CHECK (shader.shader.findParameter ("Speed").fragment->getFloat () == 7.0f);
    REQUIRE (shader.shader.findParameter ("say \"001\" 002").fragment != nullptr);
    CHECK (shader.shader.findParameter ("say \"001\" 002").fragment->getFloat () == 0.5f);
}

TEST_CASE ("malformed combo notes still recover their combo name and default", "[shaders]") {
    const ShaderFolder folder;
    folder.write (
	"brokencombo.vert",
	"// [COMBO] {\"material\":\"Missing end quote,\"combo\":\"RELATIVE_MASK\",\"type\":\"options\",\"default\":1,\"require\":{\"BASE\":1}}\n"
	"// [COMBO] {\"material\":\"Nested decoy,\"options\":{\"default\":9,\"combo\":\"WRONG\"},\"combo\":\"NESTED_SAFE\",\"default\":\"2\"}\n"
	"// [COMBO] {\"material\":\"No default,\"combo\":\"NO_DEFAULT\"}\n"
	"// [COMBO] {\"material\":\"Unquoted key\",\"combo\":\"OVERRIDDEN\",\"default\":3,\"options\":{Bad\":0}}\n"
	"// [COMBO] {\"material\":\"No combo key,\"default\":4}\n"
	"attribute vec3 a_Position;\n"
	"void main() {\n"
	"\tgl_Position = vec4(a_Position, 1.0);\n"
	"}\n"
    );
    folder.write (
	"brokencombo.frag",
	"// [COMBO] {\"material\":\"Mode\",\"combo\":\"TONE_MODE\",\"type\":\"options\",\"default\":2,\"options\":{Flat\":0,\"Warm\":2}}\n"
	"uniform float u_RelativeOn;\n"
	"uniform float u_ToneWarm;\n"
	"uniform float u_NestedTwo;\n"
	"uniform float u_NoDefaultZero;\n"
	"uniform float u_OverriddenZero;\n"
	"void main() {\n"
	"\tfloat sum = 0.0;\n"
	"#if RELATIVE_MASK == 1\n"
	"\tsum += u_RelativeOn;\n"
	"#endif\n"
	"#if TONE_MODE == 2\n"
	"\tsum += u_ToneWarm;\n"
	"#endif\n"
	"#if NESTED_SAFE == 2\n"
	"\tsum += u_NestedTwo;\n"
	"#endif\n"
	"#if defined(NO_DEFAULT) && NO_DEFAULT == 0\n"
	"\tsum += u_NoDefaultZero;\n"
	"#endif\n"
	"#if OVERRIDDEN == 0\n"
	"\tsum += u_OverriddenZero;\n"
	"#endif\n"
	"\tgl_FragColor = vec4(sum);\n"
	"}\n"
    );
    const auto locator = folder.locator ();
    const Compiled shader (locator, "brokencombo", { { "OVERRIDDEN", 0 } });

    const auto& vertexCombos = shader.shader.getVertex ().getDiscoveredCombos ();
    CHECK (vertexCombos.at ("RELATIVE_MASK") == 1);
    CHECK (vertexCombos.at ("NESTED_SAFE") == 2);
    CHECK (vertexCombos.at ("NO_DEFAULT") == 0);
    CHECK_FALSE (vertexCombos.contains ("WRONG"));
    CHECK_FALSE (vertexCombos.contains ("OVERRIDDEN"));
    CHECK (shader.shader.getFragment ().getDiscoveredCombos ().at ("TONE_MODE") == 2);
    CHECK (
	shader.translation.fragmentUniforms
	== std::set<std::string> { "u_RelativeOn", "u_ToneWarm", "u_NestedTwo", "u_NoDefaultZero", "u_OverriddenZero" }
    );
}
