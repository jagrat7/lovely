#include "ShaderUnit.h"
#include "WallpaperEngine/Logging/StatePaths.h"
#include <filesystem>
#include <fstream>

#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stack>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "GLSLContext.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h"

#include "WallpaperEngine/Data/Builders/VectorBuilder.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#define SHADER_HEADER(filename)                                                                                        \
    "#version 330\n"                                                                                                   \
    "// ======================================================\n"                                                      \
    "// Processed shader "                                                                                             \
	+ filename                                                                                                     \
	+ "\n"                                                                                                         \
	  "// ======================================================\n"                                                \
	  "precision highp float;\n"                                                                                   \
	  "#define mul(x, y) ((y) * (x))\n"                                                                            \
	  "#define max(x, y) max (y, x)\n"                                                                             \
	  "#define lerp mix\n"                                                                                         \
	  "#define frac fract\n"                                                                                       \
	  "#define CAST2(x) (vec2(x))\n"                                                                               \
	  "#define CAST3(x) (vec3(x))\n"                                                                               \
	  "#define CAST4(x) (vec4(x))\n"                                                                               \
	  "#define CAST3X3(x) (mat3(x))\n"                                                                             \
	  "#define float2 vec2\n"                                                                                      \
	  "#define float3 vec3\n"                                                                                      \
	  "#define float4 vec4\n"                                                                                      \
	  "#define int2 ivec2\n"                                                                                       \
	  "#define int3 ivec3\n"                                                                                       \
	  "#define int4 ivec4\n"                                                                                       \
	  "#define saturate(x) (clamp(x, 0.0, 1.0))\n"                                                                 \
	  "#define texSample2D texture\n"                                                                              \
	  "#define texSample2DLod textureLod\n"                                                                        \
	  "#define log10(x) (log2(x) * 0.301029995663981)\n"                                                           \
	  "#define atan2 atan\n"                                                                                       \
	  "#define fmod(x, y) ((x)-(y)*trunc((x)/(y)))\n"                                                              \
	  "#define ddx dFdx\n"                                                                                         \
	  "#define ddy(x) dFdy(-(x))\n"                                                                                \
	  "#define GLSL 1\n\n";
#define FRAGMENT_SHADER_DEFINES                                                                                        \
    "out vec4 out_FragColor;\n"                                                                                        \
    "#define varying in\n"
#define VERTEX_SHADER_DEFINES                                                                                          \
    "#define attribute in\n"                                                                                           \
    "#define varying out\n"
#define DEFINE_COMBO(name, value) "#define " + name + " " + std::to_string (value) + "\n";

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Render::Shaders;

namespace {
// Words GLSL 3.30 reserves (glslang rejects them as names) that HLSL accepts, so Wallpaper Engine shaders, which it
// compiles as HLSL, can use them as names: Blend's WRITEALPHA branch declares a local `input`. HLSL keywords (static,
// half, sample, shared, ...) can't appear as names in those shaders, and the GLSL types and qualifiers the shaders and
// the renderer write themselves (sampler2DShadow, precision, highp, ...) must keep their meaning, so neither is here.
constexpr std::array<std::string_view, 50> RESERVED_IDENTIFIERS = {
    "active",        "cast",          "common",        "external",      "filter",       "fixed",        "flat",
    "invariant",     "input",         "layout",        "noinline",      "output",       "partition",    "smooth",
    "superp",        "sampler3DRect", "tileImageEXT",  "dvec2",         "dvec3",        "dvec4",        "fvec2",
    "fvec3",         "fvec4",         "hvec2",         "hvec3",         "hvec4",        "image1D",      "image1DArray",
    "image2D",       "image2DArray",  "image2DRect",   "image3D",       "imageBuffer",  "imageCube",    "iimage1D",
    "iimage1DArray", "iimage2D",      "iimage2DArray", "iimage2DRect",  "iimage3D",     "iimageBuffer", "iimageCube",
    "uimage1D",      "uimage1DArray", "uimage2D",      "uimage2DArray", "uimage2DRect", "uimage3D",     "uimageBuffer",
    "uimageCube",
};

bool isNameChar (const char c) { return std::isalnum (static_cast<unsigned char> (c)) || c == '_'; }

bool isSpace (const char c) { return std::isspace (static_cast<unsigned char> (c)) != 0; }

// The next place at or after from where word stands on its own
size_t findWord (const std::string& source, const std::string_view word, const size_t from = 0) {
    for (size_t at = source.find (word, from); at != std::string::npos; at = source.find (word, at + 1)) {
	const size_t end = at + word.size ();

	if ((at == 0 || !isNameChar (source[at - 1])) && (end == source.size () || !isNameChar (source[end]))) {
	    return at;
	}
    }

    return std::string::npos;
}

bool containsWord (const std::string& source, const std::string_view word) {
    return findWord (source, word) != std::string::npos;
}

// The pass looks uniforms and attributes up by name, so a reserved word declared as one keeps its name: whether the
// source has `uniform|attribute <type> <word>` with word boundaries around the qualifier and the name
bool declaresInterface (const std::string& source, const std::string_view word) {
    for (const std::string_view qualifier : { std::string_view ("uniform"), std::string_view ("attribute") }) {
	for (size_t at = source.find (qualifier); at != std::string::npos; at = source.find (qualifier, at + 1)) {
	    if (at > 0 && isNameChar (source[at - 1])) {
		continue;
	    }

	    size_t cursor = at + qualifier.size ();
	    const size_t typeStart = cursor;
	    while (cursor < source.size () && isSpace (source[cursor])) {
		cursor++;
	    }
	    if (cursor == typeStart) {
		continue;
	    }

	    const size_t nameStart = cursor;
	    while (cursor < source.size () && isNameChar (source[cursor])) {
		cursor++;
	    }
	    if (cursor == nameStart) {
		continue;
	    }

	    const size_t typeEnd = cursor;
	    while (cursor < source.size () && isSpace (source[cursor])) {
		cursor++;
	    }
	    if (cursor == typeEnd) {
		continue;
	    }

	    const size_t end = cursor + word.size ();
	    if (source.compare (cursor, word.size (), word) == 0
		&& (end == source.size () || !isNameChar (source[end]))) {
		return true;
	    }
	}
    }

    return false;
}

// Wallpaper Engine passes over an #endif that closes nothing, which the popular Simple Audio Bars effect has. glslang
// refuses the shader for it, so it becomes a comment.
void commentStrayEndifs (std::string& source) {
    size_t depth = 0;

    for (size_t line = 0; line < source.size ();) {
	const size_t hash = source.find_first_not_of (" \t", line);

	if (hash != std::string::npos && source[hash] == '#') {
	    const size_t word = source.find_first_not_of (" \t", hash + 1);

	    if (word != std::string::npos && source.compare (word, 2, "if") == 0) {
		depth++;
	    } else if (word != std::string::npos && source.compare (word, 5, "endif") == 0) {
		if (depth > 0) {
		    depth--;
		} else {
		    source.insert (hash, "//");
		}
	    }
	}

	const size_t end = source.find ('\n', line);
	line = end == std::string::npos ? source.size () : end + 1;
    }
}

size_t skipSpaces (const std::string& source, size_t at) {
    while (at < source.size () && isSpace (source[at])) {
	at++;
    }

    return at;
}

// Whether the source changes name, or a component of it: `name = `, `name.xy *= `, `name[0]++`, ...
bool changes (const std::string& source, const std::string_view name) {
    for (size_t at = findWord (source, name); at != std::string::npos; at = findWord (source, name, at + 1)) {
	size_t end = skipSpaces (source, at + name.size ());

	while (end < source.size () && (source[end] == '.' || source[end] == '[')) {
	    if (source[end] == '[') {
		end = source.find (']', end);

		if (end == std::string::npos) {
		    return false;
		}

		end++;
	    } else {
		end = skipSpaces (source, end + 1);

		while (end < source.size () && isNameChar (source[end])) {
		    end++;
		}
	    }

	    end = skipSpaces (source, end);
	}

	const std::string_view next = std::string_view (source).substr (std::min (end, source.size ()), 2);
	const std::string_view before = std::string_view (source).substr (at < 2 ? 0 : at - 2, at < 2 ? 0 : 2);

	if ((next.starts_with ('=') && next != "==") || next == "+=" || next == "-=" || next == "*=" || next == "/="
	    || next == "++" || next == "--" || before == "++" || before == "--") {
	    return true;
	}
    }

    return false;
}

// A fragment shader may change its varyings in HLSL. GLSL makes them read-only, so the ones it changes become a copy
// that starts with the varying's value and takes its name.
void copyChangedVaryings (std::string& source) {
    static const std::regex declaration (R"(varying\s+(\w+)\s+(\w+)\s*;)");
    std::smatch match;

    for (size_t at = findWord (source, "varying"); at != std::string::npos; at = findWord (source, "varying", at + 1)) {
	if (!std::regex_search (
		source.cbegin () + at, source.cend (), match, declaration, std::regex_constants::match_continuous
	    )
	    || !changes (source, match[2].str ())) {
	    continue;
	}

	const std::string name = match[2];
	const std::string copy = "_lwe_changed_" + name;
	source.insert (
	    at + match.length (),
	    "\n" + match[1].str () + " " + copy + " = " + name + ";\n#define " + name + " " + copy + "\n"
	);
    }
}

// Some shaders bring their own version of a function that the header defines as a macro, like log10, which would
// mangle it. The macro ends at the line that defines the function.
void preferOwnFunctions (std::string& source) {
    for (const std::string_view name : { "mul", "saturate", "log10", "fmod", "ddy" }) {
	for (size_t at = findWord (source, name); at != std::string::npos; at = findWord (source, name, at + 1)) {
	    const size_t line = source.rfind ('\n', at) + 1;
	    static const std::regex type (R"([ \t]*(float|half|int|vec|ivec|mat)[\dx]*[ \t]+)");

	    if (std::regex_match (source.cbegin () + line, source.cbegin () + at, type)) {
		const std::string end = "#undef " + std::string (name) + "\n";
		source.insert (line, end);
		at += end.size ();
	    }
	}
    }
}

struct RecoveredCombo {
    std::string name;
    int value;
};

std::optional<std::string_view> topLevelField (const std::string_view text, const std::string_view key) {
    int depth = 0;
    for (size_t i = 0; i < text.size (); i++) {
	if (text[i] == '{') {
	    depth++;
	    continue;
	}
	if (text[i] == '}') {
	    depth--;
	    continue;
	}
	if (depth != 1 || text[i] != '"') {
	    continue;
	}
	size_t before = i;
	while (before > 0 && isSpace (text[before - 1])) {
	    before--;
	}
	if (before == 0 || (text[before - 1] != '{' && text[before - 1] != ',')) {
	    continue;
	}
	if (i + key.size () + 1 >= text.size () || text.compare (i + 1, key.size (), key) != 0
	    || text[i + 1 + key.size ()] != '"') {
	    continue;
	}
	size_t at = i + key.size () + 2;
	while (at < text.size () && isSpace (text[at])) {
	    at++;
	}
	if (at < text.size () && text[at] == ':') {
	    at++;
	    while (at < text.size () && isSpace (text[at])) {
		at++;
	    }
	    return text.substr (at);
	}
    }
    return std::nullopt;
}

std::optional<RecoveredCombo> recoverCombo (const std::string_view content, const int defaultValue) {
    const auto nameField = topLevelField (content, "combo");
    if (!nameField.has_value () || nameField->empty () || (*nameField)[0] != '"') {
	return std::nullopt;
    }
    const size_t end = nameField->find ('"', 1);
    if (end == std::string_view::npos || end == 1) {
	return std::nullopt;
    }
    const std::string_view name = nameField->substr (1, end - 1);
    if (std::isdigit (static_cast<unsigned char> (name[0])) != 0 || !std::ranges::all_of (name, isNameChar)) {
	return std::nullopt;
    }

    int value = defaultValue;
    if (const auto defField = topLevelField (content, "default"); defField.has_value () && !defField->empty ()) {
	std::string_view number = *defField;
	if (number[0] == '"') {
	    const size_t close = number.find ('"', 1);
	    number = close == std::string_view::npos ? std::string_view {} : number.substr (1, close - 1);
	}
	try {
	    size_t consumed = 0;
	    const double parsed = std::stod (std::string (number), &consumed);
	    if (consumed > 0 && std::isfinite (parsed)) {
		const bool closed = consumed == number.size () || isSpace (number[consumed]) || number[consumed] == ','
		    || number[consumed] == '}';
		if (closed) {
		    value = static_cast<int> (std::round (parsed));
		}
	    }
	} catch (const std::exception&) {
	    value = defaultValue;
	}
    }

    return RecoveredCombo { .name = std::string (name), .value = value };
}
} // namespace

ShaderUnit::ShaderUnit (
    const GLSLContext::UnitType type, std::string file, std::string content, const AssetLocator& assetLocator,
    const ShaderConstantMap& constants, const TextureMap& passTextures, const TextureMap& overrideTextures,
    const ComboMap& combos, const ComboMap& overrideCombos, const ShaderConstantMap& materialConstants,
    std::map<int, uint32_t> textureFlags
) :
    m_type (type), m_file (std::move (file)), m_content (std::move (content)), m_combos (combos),
    m_overrideCombos (overrideCombos), m_constants (constants), m_materialConstants (materialConstants),
    m_passTextures (passTextures), m_overrideTextures (overrideTextures), m_textureFlags (std::move (textureFlags)),
    m_link (nullptr), m_assetLocator (assetLocator) {
    // pre-process the shader so the units are clear
    this->preprocess ();
}

void ShaderUnit::preprocess () {
    this->m_preprocessed = this->m_content;
    this->m_includes = "";

    commentStrayEndifs (this->m_preprocessed);
    this->preprocessIncludes ();
    this->preprocessRequires ();
    this->preprocessVariables ();
    this->preprocessGlobalConsts ();
    preferOwnFunctions (this->m_preprocessed);

    if (this->m_type == GLSLContext::UnitType_Fragment) {
	copyChangedVaryings (this->m_preprocessed);
    }

    {
	const std::string ambFrom = "mix(g_LightSkylightColor, g_LightAmbientColor, dot(normal, vec3(0, 1, 0))";
	const std::string ambTo = "mix(g_LightSkylightColor, g_LightAmbientColor, dot(normal, vec3(0, -1, 0))";
	size_t pos = 0;
	while ((pos = this->m_preprocessed.find (ambFrom, pos)) != std::string::npos) {
	    this->m_preprocessed.replace (pos, ambFrom.length (), ambTo);
	    pos += ambTo.length ();
	}
    }

    // replace gl_FragColor with the equivalent
    const std::string from = "gl_FragColor";
    const std::string to = "out_FragColor";

    size_t start_pos = 0;
    while ((start_pos = this->m_preprocessed.find (from, start_pos)) != std::string::npos) {
	this->m_preprocessed.replace (start_pos, from.length (), to);
	start_pos += to.length (); // Handles case where 'to' is a substring of 'from'
    }

    if (this->m_type == GLSLContext::UnitType_Vertex && this->m_file.find ("genericropeparticle") != std::string::npos
	&& getenv ("LWE_NOROPEUVFLIP") == nullptr) {
	const std::string uvLine = "v_TexCoord.y = mix(uvMinimum, uvMinimum + uvDelta, uvs.y);";
	const size_t uvAt = this->m_preprocessed.find (uvLine);
	if (uvAt != std::string::npos) {
	    this->m_preprocessed.replace (
		uvAt, uvLine.length (), "v_TexCoord.y = 1.0 - mix(uvMinimum, uvMinimum + uvDelta, uvs.y);"
	    );
	    sLog.out ("LWE-ROPEUVFLIP active");
	}
    }

    if (this->m_type == GLSLContext::UnitType_Vertex && this->m_file.find ("genericparticle") != std::string::npos) {
	const std::string posLine
	    = "vec3 position = ComputeParticlePosition(a_TexCoordVec4.xy, textureRatio, vec4(a_Position.xyz, "
	      "in_ParticleSize), right, up);";
	const size_t at = this->m_preprocessed.find (posLine);
	if (at != std::string::npos) {
	    this->m_preprocessed.replace (
		at, posLine.length (),
		posLine
		    + "\n#if TRAILRENDERER\n"
		      "\tposition -= up * (in_ParticleSize * 0.5 * textureRatio);\n"
		      "#endif\n"
		      "\tposition = a_Position.xyz + (position - a_Position.xyz) * g_LWEAxisComp;"
	    );
	    const std::string mainDecl = "void main()";
	    const size_t mainAt = this->m_preprocessed.find (mainDecl);
	    if (mainAt != std::string::npos) {
		this->m_preprocessed.insert (mainAt, "uniform vec3 g_LWEAxisComp;\n");
	    }
	    sLog.debug ("LWE-AXISCOMP injected into ", this->m_file);
	} else {
	    sLog.error ("LWE-AXISCOMP anchor line NOT FOUND in ", this->m_file, " - compensation inactive");
	}
    }
}

void ShaderUnit::preprocessGlobalConsts () {
    static const std::regex constDecl (
	R"(^\s*(?:static\s+)?const\s+(?:high|medium|low)?p?\w*\s*(float|int|uint|vec[234]|ivec[234]|mat[234])\s+(\w+)\s*=\s*([^;]+);\s*$)"
    );
    static const std::regex identifier (R"([A-Za-z_]\w*)");
    static const std::set<std::string> constantSafe = { "float", "int",   "uint", "vec2", "vec3", "vec4", "ivec2",
							"ivec3", "ivec4", "mat2", "mat3", "mat4", "true", "false" };

    std::istringstream input (this->m_preprocessed);
    std::ostringstream output;
    std::string line;
    int braceDepth = 0;

    while (std::getline (input, line)) {
	std::smatch match;
	if (std::regex_match (line, match, constDecl)) {
	    const std::string& name = match[2];
	    const std::string& expr = match[3];
	    bool nonConstant = false;
	    for (auto it = std::sregex_iterator (expr.begin (), expr.end (), identifier); it != std::sregex_iterator ();
		 ++it) {
		if (!constantSafe.contains (it->str ())) {
		    nonConstant = true;
		    break;
		}
	    }
	    if (nonConstant) {
		// wrap in the declared type's constructor: HLSL allows implicit
		// narrowing (float2 x = <float4 expr>), GLSL needs vec2(<expr>)
		const std::string& type = match[1];
		if (braceDepth == 0) {
		    output << "#define " << name << " (" << type << "(" << expr << "))\n";
		} else {
		    output << type << " " << name << " = " << type << "(" << expr << ");\n";
		}
		continue;
	    }
	}
	braceDepth += static_cast<int> (std::count (line.begin (), line.end (), '{'));
	braceDepth -= static_cast<int> (std::count (line.begin (), line.end (), '}'));
	output << line << "\n";
    }

    this->m_preprocessed = output.str ();
}

void ShaderUnit::preprocessVariables () {
    size_t start = 0, end = 0;
    while ((end = this->m_preprocessed.find ('\n', start)) != std::string::npos) {
	// Extract a line from the string
	std::string line = this->m_preprocessed.substr (start, end - start);
	const size_t combo = line.find ("// [COMBO] ");
	const size_t uniform = line.find ("uniform ");
	const size_t comment = line.find ("// ");
	const size_t semicolon = line.find (';');

	if (combo != std::string::npos) {
	    this->parseComboConfiguration (line.substr (combo + strlen ("// [COMBO] ")), 0);
	} else if (
	    uniform != std::string::npos && comment != std::string::npos && semicolon != std::string::npos &&
	    // this check ensures that the comment is after the semicolon (so it's not a commented-out line)
	    // this needs further refining as it's not taking into account block comments
	    semicolon < comment
	) {
	    // uniforms with comments should never have a value assigned, use this fact to detect the required parts
	    const size_t last_space = line.find_last_of (' ', semicolon);

	    if (last_space != std::string::npos) {
		const size_t previous_space = line.find_last_of (' ', last_space - 1);

		if (previous_space != std::string::npos) {
		    // extract type and name
		    std::string type = line.substr (previous_space + 1, last_space - previous_space - 1);
		    std::string name = line.substr (last_space + 1, semicolon - last_space - 1);
		    std::string json = line.substr (comment + 2);

		    this->parseParameterConfiguration (type, name, json);
		}
	    }
	}

	// Move to the next line
	start = end + 1;
    }
}

static constexpr int MAX_INCLUDE_EXPANSIONS = 32;

/**
 * A #line directive that carries on where a place in a source is, counted from the last directive before it or from
 * the unit's own first line
 */
static std::string lineMarker (const std::string& source, const size_t place) {
    static constexpr std::string_view directive = "#line ";
    int line = 1;
    std::string file = "0";
    size_t from = 0;

    if (const size_t marker = source.rfind (directive, place); marker != std::string::npos && marker < place) {
	std::istringstream numbers (source.substr (marker + directive.size (), 32));
	numbers >> line >> file;
	from = std::min (source.find ('\n', marker), place - 1) + 1;
    }

    line += static_cast<int> (std::count (source.begin () + from, source.begin () + place, '\n'));
    return "#line " + std::to_string (line) + " " + file + "\n";
}

static std::optional<std::string> includeName (const std::string& source, size_t start) {
    const size_t lineEnd = source.find ('\n', start);
    const size_t quoteStart = source.find ('"', start);

    if (quoteStart == std::string::npos || quoteStart > lineEnd) {
	return std::nullopt;
    }

    const size_t quoteEnd = source.find ('"', quoteStart + 1);

    if (quoteEnd == std::string::npos || quoteEnd > lineEnd) {
	return std::nullopt;
    }

    return source.substr (quoteStart + 1, quoteEnd - quoteStart - 1);
}

static std::string withoutComments (const std::string& source) {
    std::string result;

    for (size_t at = 0; at < source.size ();) {
	const bool block = source.compare (at, 2, "/*") == 0;

	if (!block && source.compare (at, 2, "//") != 0) {
	    result += source[at++];
	    continue;
	}

	const size_t end = source.find (block ? "*/" : "\n", at + 2);

	if (end == std::string::npos) {
	    break;
	}

	// a comment still separates what is on either side of it
	result += block ? " " : "";
	at = block ? end + 2 : end;
    }

    return result;
}

// The #if, #elif and #else lines `position` is inside of, outermost first, each block's in its own entry
static std::vector<std::string> enclosingConditions (const std::string& source, size_t position) {
    std::vector<std::string> blocks;
    std::istringstream input (withoutComments (source.substr (0, position)));
    std::string line;

    while (std::getline (input, line)) {
	const size_t hash = line.find_first_not_of (" \t");

	if (hash == std::string::npos || line[hash] != '#') {
	    continue;
	}

	const size_t name = line.find_first_not_of (" \t", hash + 1);

	if (name == std::string::npos) {
	    continue;
	}

	if (line.compare (name, 2, "if") == 0) {
	    blocks.push_back (line + "\n");
	} else if (!blocks.empty () && line.compare (name, 2, "el") == 0) {
	    blocks.back () += line + "\n";
	} else if (!blocks.empty () && line.compare (name, 5, "endif") == 0) {
	    blocks.pop_back ();
	}
    }

    return blocks;
}

std::string ShaderUnit::resolveInclude (const std::string& filename) {
    std::string content;

    // some includes might not be present
    // and that should not be treated as an error mainly because these could come from
    // commented out content
    try {
	const std::string source = this->m_assetLocator.includeShader (filename);
	this->m_includedFiles.push_back (filename);
	content = "// begin of include from file ";
	content += filename;
	content += "\n#line 1 " + std::to_string (this->m_includedFiles.size ()) + "\n";
	content += source;
	content += "\n// end of included from file ";
	content += filename;
	content += "\n";
    } catch (AssetLoadException&) {
	content = "// tried including file ";
	content += filename;
	content += " but was not found\n";
    }

    return content;
}

void ShaderUnit::expandIncludes (std::string& source) {
    // included files may include others; each file expands a bounded number of times so two
    // files including each other cannot grow this forever
    std::map<std::string, int> expansions;
    size_t start = 0;

    while ((start = source.find ("#include", start)) != std::string::npos) {
	const size_t lineEnd = source.find ('\n', start);
	const size_t lineLength = lineEnd == std::string::npos ? std::string::npos : lineEnd - start;
	const auto filename = includeName (source, start);
	std::string content;

	if (!filename.has_value ()) {
	    sLog.error ("Malformed #include in an include of shader ", this->m_file, ", ignoring it");
	    content = "// malformed include ignored\n";
	} else if (++expansions[*filename] > MAX_INCLUDE_EXPANSIONS) {
	    sLog.error ("Include of ", *filename, " in shader ", this->m_file, " repeats too often, stopping");
	    content = "// include of " + *filename + " skipped\n";
	} else {
	    content = this->resolveInclude (*filename) + lineMarker (source, start);
	}

	// the next round looks from the start of what was put in, for the includes it has itself
	source.replace (start, lineLength, content);
    }
}

void ShaderUnit::placeIncludesAsWritten () {
    this->m_includesAsWritten = true;
    this->m_includedFiles.clear ();
    this->m_final.clear ();

    for (const auto* parameter : this->m_parameters) {
	delete parameter;
    }

    this->m_parameters.clear ();
    this->preprocess ();
}

void ShaderUnit::preprocessIncludes () {
    size_t start = 0, end = 0;

    if (this->m_includesAsWritten) {
	this->expandIncludes (this->m_preprocessed);
    }

    // prepare the include content
    while ((start = this->m_preprocessed.find ("#include", end)) != std::string::npos) {
	// replace the first two letters with a comment so the filelength doesn't change
	this->m_preprocessed.replace (start, 2, "//");
	end = start;

	const auto filename = includeName (this->m_preprocessed, start);

	if (!filename.has_value ()) {
	    sLog.error ("Malformed #include in shader ", this->m_file, ", ignoring it");
	    continue;
	}

	// the include moves to before main, so it takes the conditions around it along: without them
	// it can use what only exists inside, like the depth sampler of common_softblending.h
	const auto conditions = enclosingConditions (this->m_preprocessed, start);

	for (const auto& condition : conditions) {
	    this->m_includes += condition;
	}

	this->m_includes += this->resolveInclude (*filename);

	for (size_t i = 0; i < conditions.size (); i++) {
	    this->m_includes += "#endif\n";
	}
    }

    this->expandIncludes (this->m_includes);

    // Particles with soft blending fade where they come close to what is behind them, which they read through a macro
    // that names their sampler for the depth. The shader defines it below the place its includes get here, and in
    // which slot differs, so it is defined with them instead, in a slot no shader uses. There is no depth to read:
    // its one white pixel is as far away as can be, so nothing fades.
    static const std::regex depthSampler (R"(#define[ \t]+SOFTBLEND_DEPTH_SAMPLER\b[^\n]*)");

    if (containsWord (this->m_preprocessed, "SOFTBLEND_DEPTH_SAMPLER")) {
	this->m_preprocessed = std::regex_replace (this->m_preprocessed, depthSampler, "");
	this->m_includes = "#define SOFTBLEND_DEPTH_SAMPLER g_Texture15\n"
			   "uniform sampler2D g_Texture15; // {\"paintdefaultcolor\":\"1 1 1 1\"}\n"
	    + this->m_includes;
    }

    if (this->m_includesAsWritten) {
	this->m_preprocessed.insert (0, this->m_includes + "#line 1 0\n");
	return;
    }

    // search for the main function and add the includes before that for now
    end = 0;
    bool includesAdded = false;

    // finally, try to place the include contents before the main function
    while ((start = this->m_preprocessed.find (" main", end)) != std::string::npos) {
	char value = this->m_preprocessed.at (start + 5);

	end = start + 5;

	if (value != ' ' && value != '(') {
	    continue;
	}

	// main located, search for uniforms and find the latest one available
	size_t lastAttribute = this->m_preprocessed.rfind ("attribute", start);
	size_t lastVarying = this->m_preprocessed.rfind ("varying", start);
	size_t lastUniform = this->m_preprocessed.rfind ("uniform", start);
	size_t latest = lastAttribute;

	if (latest == std::string::npos) {
	    latest = lastVarying;
	} else if (latest < lastVarying && lastVarying != std::string::npos) {
	    latest = lastVarying;
	}

	if (latest == std::string::npos) {
	    latest = lastUniform;
	} else if (latest < lastUniform && lastUniform != std::string::npos) {
	    latest = lastUniform;
	}

	if (latest < start) {
	    // find the end of the current line
	    latest = this->m_preprocessed.find ('\n', latest);
	} else {
	    // find the end of the previous line
	    latest = this->m_preprocessed.rfind ('\n', start);
	}

	// update the function start to point to the end of the previous line
	// as this will be used to determine the position of the includes
	start = this->m_preprocessed.rfind ('\n', start);

	// keeps track of the start and end of ifdefs to look for the right
	// place to put the includes in
	std::stack<size_t> ifdefStack;
	// set when the includes must go before an #if that opens the file, which has no line before it to follow
	bool atFileStart = false;

	// start looking for #if and #endif results and add to the stack so we find the start of the current chain of
	// ifdefs and use that as point

	// for this we'll use regex
	static const std::regex ifdef (R"((#if|#endif))");
	std::smatch match;
	size_t current = 0;

	while (
	    std::regex_search (this->m_preprocessed.cbegin () + current, this->m_preprocessed.cend (), match, ifdef)) {
	    current += match.position ();

	    // if it's opening an #ifdef keep track of the start of the block
	    // and that's it
	    if (this->m_preprocessed.substr (current, 3) == "#if") {
		// go to the next character so the regex doesn't match with the same thing again
		ifdefStack.push (current++);
		continue;
	    }

	    // go to the next character so the regex doesn't match with the same thing again
	    current++;

	    // most likely a syntax error, but we'll ignore it for now...
	    if (ifdefStack.empty ()) {
		continue;
	    }

	    size_t stackStart = ifdefStack.top ();
	    ifdefStack.pop ();

	    if (latest > stackStart && latest <= current) {
		// The insertion point is inside a conditional block.
		// Move to BEFORE the #if so includes are available to all branches
		// (e.g. genericropeparticle.vert has #if GS_ENABLED wrapping two main() functions).
		size_t beforeIfdef = this->m_preprocessed.rfind ('\n', stackStart);
		atFileStart = beforeIfdef == std::string::npos;
		latest = atFileStart ? 0 : beforeIfdef;
	    }
	}

	// no more matches, get the one that happens the earliest
	// TODO: IS THIS GOOD ENOUGH? MAYBE WE SHOULD BE GETTING THE FIRST #IF BLOCK INSTEAD?
	latest = std::min (latest, start);

	// finally insert it there, after the newline latest points at
	const size_t place = atFileStart ? 0 : latest + 1;
	const std::string marker = lineMarker (this->m_preprocessed, place);
	this->m_preprocessed.insert (place, this->m_includes + '\n' + marker);
	includesAdded = true;
	break;
    }

    if (!includesAdded) {
	sLog.exception ("Could not find where to place includes for shader unit ", this->m_file);
    }
}

void ShaderUnit::preprocessRequires () {
    size_t start = 0, end = 0;

    while ((start = this->m_preprocessed.find ("#require", end)) != std::string::npos) {
	const size_t lineEnd = this->m_preprocessed.find_first_of ('\n', start);

	const size_t nameStart = start + std::string ("#require ").length ();

	if (nameStart >= lineEnd) {
	    sLog.error ("Malformed #require directive (no module name) in shader ", this->m_file);
	    end = lineEnd;
	    continue;
	}

	std::string moduleName = this->m_preprocessed.substr (nameStart, lineEnd - nameStart);

	while (!moduleName.empty () && (moduleName.back () == ' ' || moduleName.back () == '\r')) {
	    moduleName.pop_back ();
	}

	if (moduleName.empty ()) {
	    sLog.error ("Malformed #require directive (empty module name) in shader ", this->m_file);
	    end = lineEnd;
	    continue;
	}

	sLog.out ("Resolving require module: ", moduleName, " in shader ", this->m_file);

	std::string moduleCode = this->resolveRequireModule (moduleName);

	// comment out the #require directive
	this->m_preprocessed = this->m_preprocessed.replace (start, 2, "//");

	if (!moduleCode.empty ()) {
	    moduleCode += "\n" + lineMarker (this->m_preprocessed, start);
	    // insert the generated code directly into m_preprocessed at the #require location
	    // (m_includes was already consumed by preprocessIncludes, so appending there would be lost)
	    this->m_preprocessed.insert (start, moduleCode);
	    end = start + moduleCode.length ();
	} else {
	    end = lineEnd;
	}
    }
}

std::string ShaderUnit::resolveRequireModule (const std::string& moduleName) const {
    if (moduleName == "LightingV1") {
	return this->generateLightingV1 ();
    }

    sLog.error ("Unknown #require module: ", moduleName, " in shader ", this->m_file);
    return "";
}

std::string ShaderUnit::generateLightingV1 () const {
    const std::string slots = std::to_string (Wallpapers::CScene::MAX_LIGHTS);
    const std::string features = std::to_string (Wallpapers::CScene::MAX_SHADOW_FEATURES);
    const std::string pointShadows = std::to_string (Wallpapers::CScene::MAX_POINT_SHADOWS);

    std::ostringstream module;

    module << "// ---- begin generated module: LightingV1 ----\n"
	   << "uniform int lwe_LitPointCount;\n"
	   << "uniform vec4 lwe_LitPointPosRad[" << slots << "];\n"
	   << "uniform vec4 lwe_LitPointColorExp[" << slots << "];\n"
	   << "uniform int lwe_LitSpotCount;\n"
	   << "uniform vec4 lwe_LitSpotPosRad[" << slots << "];\n"
	   << "uniform vec4 lwe_LitSpotColorExp[" << slots << "];\n"
	   << "uniform vec4 lwe_LitSpotAxisCosIn[" << slots << "];\n"
	   << "uniform float lwe_LitSpotCosOut[" << slots << "];\n"
	   << "uniform int lwe_LitDirCount;\n"
	   << "uniform vec4 lwe_LitDirToLight[" << slots << "];\n"
	   << "uniform vec4 lwe_LitDirColor[" << slots << "];\n"
	   << "uniform sampler2DShadow lwe_ShadowAtlas;\n"
	   << "uniform int lwe_ShadowFeatureCount;\n"
	   << "uniform mat4 lwe_ShadowMatrix[" << features << "];\n"
	   << "uniform vec4 lwe_ShadowTransform[" << features << "];\n"
	   << "uniform float lwe_ShadowEnabled[" << features << "];\n"
	   << "uniform float lwe_LitSpotShadowFeature[" << slots << "];\n"
	   << "uniform vec4 lwe_LitDirShadowFeatures[" << slots << "];\n"
	   << "uniform mat4 lwe_LitPointShadowMat[" << pointShadows << " * 6];\n"
	   << "uniform vec4 lwe_LitPointShadowXform[" << pointShadows << "];\n"
	   << "uniform float lwe_LitPointShadowSlot[" << slots << "];\n"
	   << "uniform sampler2D lwe_ShadowDepth;\n"
	   << "uniform vec4 lwe_ShadowRange[" << features << "];\n"
	   << "uniform vec4 lwe_PointShadowRange[" << pointShadows << "];\n"
	   << "uniform int lwe_SoftShadows;\n"
	   << "uniform sampler2D lwe_CookieMap;\n"
	   << "uniform int lwe_CookieSpot;\n"
	   << "uniform mat4 lwe_CookieMatrix;\n"
	   << "uniform int lwe_LitTubeCount;\n"
	   << "uniform vec4 lwe_LitTubePosRadA[" << slots << "];\n"
	   << "uniform vec4 lwe_LitTubeEndExpB[" << slots << "];\n"
	   << "uniform vec4 lwe_LitTubeColor[" << slots << "];\n"
	   << "\n"
	   << R"(// distance from the light a depth in its view stands for
float lweShadowDistance(float depth, vec2 range) {
    if (range.y <= 0.0) return depth;
    float z = depth * 2.0 - 1.0;
    return 2.0 * range.x * range.y / (range.y + range.x - z * (range.y - range.x));
}
// the depth of something a little nearer to the light than `depth`, so a surface never shades itself. A light with a
// place sees most of its reach within the last bit of its depth, so there the step is a share of the distance
float lweShadowBias(float depth, vec2 range, float share) {
    if (range.y <= 0.0) return depth - 0.1 * share;
    float away = lweShadowDistance(depth, range) * (1.0 - share);
    return (range.y * (away - range.x)) / (away * (range.y - range.x));
}
// how much light reaches a point of a cell of the atlas: a 3x3 filter, or with soft shadows one as wide as
// what casts the shadow is far off
float lweShadowSample(vec4 cell, vec2 at, float depth, vec2 range) {
#if defined(RECEIVESHADOWS) && !RECEIVESHADOWS
    return 1.0;
#endif
    vec2 texel = 1.0 / vec2(textureSize(lwe_ShadowDepth, 0));
    vec2 low = cell.xy + texel;
    vec2 high = cell.xy + cell.zw - texel;
    vec2 center = cell.xy + at * cell.zw;
    float wide = 1.0;
    float ref = lweShadowBias(depth, range, 0.01);
    if (lwe_SoftShadows != 0) {
        float turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
        float nearer = 0.0;
        float found = 0.0;
        for (int tap = 0; tap < 12; tap++) {
            float reach = sqrt((float(tap) + 0.5) / 12.0) * 12.0;
            float angle = float(tap) * 2.3999632 + turn;
            float other = texture(lwe_ShadowDepth, clamp(center + vec2(cos(angle), sin(angle)) * reach * texel, low, high)).r;
            if (other < ref) { nearer += other; found += 1.0; }
        }
        if (found < 0.5) return 1.0;
        float mine = lweShadowDistance(depth, range);
        float blocker = lweShadowDistance(nearer / found, range);
        float gap = range.y <= 0.0 ? (mine - blocker) * 6.0 : (mine - blocker) / max(blocker, 1e-4);
        wide = clamp(gap, 0.0, 1.0) * 12.0;
        if (wide > 1.0) {
            float sum = 0.0;
            for (int tap = 0; tap < 16; tap++) {
                float reach = sqrt((float(tap) + 0.5) / 16.0) * wide;
                float angle = float(tap) * 2.3999632 + turn;
                vec2 uv = clamp(center + vec2(cos(angle), sin(angle)) * reach * texel, low, high);
                sum += texture(lwe_ShadowAtlas, vec3(uv, lweShadowBias(depth, range, 0.01 + 0.002 * reach)));
            }
            return sum / 16.0;
        }
    }
    float sum = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            sum += texture(lwe_ShadowAtlas, vec3(clamp(center + vec2(float(x), float(y)) * texel, low, high), ref));
    return sum / 9.0;
}
// the shadow in one view, or -1 outside of it
float lweShadowIn(vec3 worldPos, int feature) {
    if (feature < 0 || lwe_ShadowEnabled[feature] < 0.5) return -1.0;
    vec4 clip = lwe_ShadowMatrix[feature] * vec4(worldPos, 1.0);
    vec3 ndc = clip.xyz / max(clip.w, 1e-6);
    // the margin is for the filter at the sides; a spot light has nearly all of its depth past 0.99
    if (clip.w <= 0.0 || any(greaterThan(abs(ndc), vec3(0.99, 0.99, 1.0)))) return -1.0;
    return lweShadowSample(lwe_ShadowTransform[feature], ndc.xy * 0.5 + 0.5, ndc.z * 0.5 + 0.5, lwe_ShadowRange[feature].xy);
}
float lweShadowFeatureFactor(vec3 worldPos, int feature) {
    float shadow = lweShadowIn(worldPos, feature);
    return shadow < 0.0 ? 1.0 : shadow;
}
float lwePointShadowFactor(vec3 worldPos, int light) {
    int slot = int(lwe_LitPointShadowSlot[light]);
    if (slot < 0) return 1.0;
    vec4 block = lwe_LitPointShadowXform[slot];
    vec2 cellSize = vec2(block.z * 0.5, block.w / 3.0);
    for (int face = 0; face < 6; face++) {
        vec4 clip = lwe_LitPointShadowMat[slot * 6 + face] * vec4(worldPos, 1.0);
        if (clip.w <= 0.0) continue;
        vec3 ndc = clip.xyz / clip.w;
        if (any(greaterThan(abs(ndc), vec3(1.0)))) continue;
        vec4 cell = vec4(block.xy + vec2(float(face % 2), float(face / 2)) * cellSize, cellSize);
        return lweShadowSample(cell, ndc.xy * 0.5 + 0.5, ndc.z * 0.5 + 0.5, lwe_PointShadowRange[slot].xy);
    }
    return 1.0;
}
)"
	   << "vec3 PerformLighting_V1(vec3 worldPos, vec3 baseColor, vec3 surfNormal, vec3 towardEye,\n"
	   << "                        vec3 specTint, vec3 reflect0, float roughVal, float metalVal) {\n"
	   << "    vec3 accum = CAST3(0.0);\n"
	   << "    for (int idx = 0; idx < lwe_LitPointCount; idx++) {\n"
	   << "        vec3 towardLight = lwe_LitPointPosRad[idx].xyz - worldPos;\n"
	   << "        float shadowFactor = lwePointShadowFactor(worldPos, idx);\n"
	   << "        accum += ComputePBRLightShadow(surfNormal, towardLight, towardEye, baseColor,\n"
	   << "            lwe_LitPointColorExp[idx].rgb, lwe_LitPointPosRad[idx].w, lwe_LitPointColorExp[idx].w,\n"
	   << "            specTint, reflect0, roughVal, metalVal, shadowFactor);\n"
	   << "    }\n"
	   << "    for (int idx = 0; idx < lwe_LitSpotCount; idx++) {\n"
	   << "        vec3 towardLight = lwe_LitSpotPosRad[idx].xyz - worldPos;\n"
	   << "        float beamCos = dot(normalize(-towardLight), lwe_LitSpotAxisCosIn[idx].xyz);\n"
	   << "        float coneFade = smoothstep(lwe_LitSpotCosOut[idx], lwe_LitSpotAxisCosIn[idx].w, beamCos);\n"
	   << "        float shadowFactor = lweShadowFeatureFactor(worldPos, int(lwe_LitSpotShadowFeature[idx]));\n"
	   << "        vec3 beam = lwe_LitSpotColorExp[idx].rgb * coneFade;\n"
	   << "        if (idx == lwe_CookieSpot) {\n"
	   << "            vec4 clip = lwe_CookieMatrix * vec4(worldPos, 1.0);\n"
	   << "            vec2 ndc = clip.xy / max(clip.w, 1e-6);\n"
	   << "            beam = clip.w <= 0.0 || any(greaterThan(abs(ndc), vec2(1.0))) ? CAST3(0.0)\n"
	   << "                : lwe_LitSpotColorExp[idx].rgb * texture(lwe_CookieMap, ndc * vec2(0.5, -0.5) + 0.5).rgb;\n"
	   << "        }\n"
	   << "        accum += ComputePBRLightShadow(surfNormal, towardLight, towardEye, baseColor,\n"
	   << "            beam, lwe_LitSpotPosRad[idx].w, "
	      "lwe_LitSpotColorExp[idx].w,\n"
	   << "            specTint, reflect0, roughVal, metalVal, shadowFactor);\n"
	   << "    }\n"
	   << "    for (int idx = 0; idx < lwe_LitDirCount; idx++) {\n"
	   << "        vec4 dirFeatures = lwe_LitDirShadowFeatures[idx];\n"
	   << "        float shadowFactor = 1.0;\n"
	   << "        if (dirFeatures.x >= 0.0) {\n"
	   << "            // the first cascade it is in is the sharpest\n"
	   << "            shadowFactor = lweShadowIn(worldPos, int(dirFeatures.x));\n"
	   << "            if (shadowFactor < 0.0) shadowFactor = lweShadowIn(worldPos, int(dirFeatures.y));\n"
	   << "            if (shadowFactor < 0.0) shadowFactor = lweShadowFeatureFactor(worldPos, int(dirFeatures.z));\n"
	   << "        }\n"
	   << "        accum += ComputePBRLightShadowInfinite(surfNormal, lwe_LitDirToLight[idx].xyz, towardEye,\n"
	   << "            baseColor, lwe_LitDirColor[idx].rgb, specTint, reflect0, roughVal, metalVal, "
	      "shadowFactor);\n"
	   << "    }\n"
	   << "    for (int idx = 0; idx < lwe_LitTubeCount; idx++) {\n"
	   << "        vec3 segA = lwe_LitTubePosRadA[idx].xyz;\n"
	   << "        vec3 segAB = lwe_LitTubeEndExpB[idx].xyz - segA;\n"
	   << "        float segT = clamp(dot(worldPos - segA, segAB) / max(dot(segAB, segAB), 1e-6), 0.0, 1.0);\n"
	   << "        vec3 towardLight = (segA + segAB * segT) - worldPos;\n"
	   << "        accum += ComputePBRLightShadow(surfNormal, towardLight, towardEye, baseColor,\n"
	   << "            lwe_LitTubeColor[idx].rgb, lwe_LitTubePosRadA[idx].w, lwe_LitTubeEndExpB[idx].w,\n"
	   << "            specTint, reflect0, roughVal, metalVal, 1.0);\n"
	   << "    }\n"
	   << "    return accum;\n"
	   << "}\n"
	   << "// ---- end generated module: LightingV1 ----\n";

    return module.str ();
}

std::string ShaderUnit::applyLinkedVaryingCompatibility (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Vertex || this->m_link == nullptr) {
	return source;
    }

    static const std::regex fragmentVec4Varying (R"(\bvarying\s+vec4\s+([A-Za-z_][A-Za-z0-9_]*)\s*;)");
    static const std::regex vertexVec2Varying (R"(\bvarying\s+vec2\s+([A-Za-z_][A-Za-z0-9_]*)\s*;)");

    // the vec2 varyings this unit declares: only those can need widening, so the per-name patterns below are built
    // for a name only when it is one
    std::set<std::string> vec2Varyings;
    for (auto it = std::sregex_iterator (source.begin (), source.end (), vertexVec2Varying);
	 it != std::sregex_iterator (); ++it) {
	vec2Varyings.insert ((*it)[1].str ());
    }

    if (vec2Varyings.empty ()) {
	return source;
    }

    std::smatch varyingMatch;
    const std::string& linked = this->m_link->m_preprocessed;
    size_t linkedOffset = 0;

    while (std::regex_search (linked.cbegin () + linkedOffset, linked.cend (), varyingMatch, fragmentVec4Varying)) {
	const std::string name = varyingMatch[1].str ();
	linkedOffset += varyingMatch.position () + varyingMatch.length ();

	// widened already, by an earlier declaration of the same name
	if (vec2Varyings.erase (name) == 0) {
	    continue;
	}

	const std::regex vertexVec2Decl ("\\bvarying\\s+vec2\\s+" + name + "\\s*;");

	source = std::regex_replace (source, vertexVec2Decl, "varying vec4 " + name + ";");

	const std::regex assignment ("(^|\\n)([ \\t]*)" + name + "\\s*=\\s*([^;\\n]+);");
	std::smatch assignmentMatch;
	size_t offset = 0;
	while (std::regex_search (source.cbegin () + offset, source.cend (), assignmentMatch, assignment)) {
	    const std::string prefix = assignmentMatch[1].str ();
	    const std::string indent = assignmentMatch[2].str ();
	    const std::string expression = assignmentMatch[3].str ();
	    const std::string replacement = prefix + indent + name + " = vec4(" + expression + ", 0.0, 1.0);";
	    const size_t position = offset + assignmentMatch.position ();
	    source.replace (position, assignmentMatch.length (), replacement);
	    offset = position + replacement.length ();
	}
    }

    return source;
}

std::string ShaderUnit::applyTextureResolutionSwizzleCompatibility (std::string source) const {
    static const std::regex vec2ThenRes (
	R"((CAST2\s*\([^()]*\)|vec2\s*\([^()]*\))(\s*[*/+-]\s*)(g_Texture\d+Resolution)\b(?!\.))"
    );
    static const std::regex resThenVec2 (
	R"((g_Texture\d+Resolution)\b(?!\.)(\s*[*/+-]\s*)(CAST2\s*\([^()]*\)|vec2\s*\([^()]*\)))"
    );
    std::string patched = std::regex_replace (source, vec2ThenRes, "$1$2$3.xy");
    patched = std::regex_replace (patched, resThenVec2, "$1.xy$2$3");
    if (patched != source) {
	sLog.out ("Applied g_TextureResolution vec4/vec2 swizzle compatibility in ", this->m_file);
    }
    return patched;
}

std::string ShaderUnit::applyFragmentTexCoordCompatibility (std::string source) const {
    if (this->m_type != GLSLContext::UnitType_Fragment) {
	return source;
    }

    static const std::regex texCoordBeforeCast2 (R"(\bv_TexCoord\b(\s*[-+*/]\s*CAST2\s*\())");
    static const std::regex cast2BeforeTexCoord (R"((CAST2\s*\([^)]+\)\s*[-+*/]\s*)\bv_TexCoord\b)");

    static const std::regex wideTexCoordDecl (R"(\bvarying\s+vec[34]\s+v_TexCoord\s*;)");
    if (!std::regex_search (source, wideTexCoordDecl)
	|| (!std::regex_search (source, texCoordBeforeCast2) && !std::regex_search (source, cast2BeforeTexCoord))) {
	return source;
    }

    const std::string original = source;
    source = std::regex_replace (source, texCoordBeforeCast2, "v_TexCoord.xy$1");
    source = std::regex_replace (source, cast2BeforeTexCoord, "$1v_TexCoord.xy");

    if (source != original) {
	sLog.out ("Applied fragment TexCoord vec2 compatibility in ", this->m_file);
    }

    return source;
}

namespace {
// rewritten sources by their whole input, while a scene loads; the bound only matters if nothing forgets them
std::unordered_map<std::string, std::string> s_compatibilityRewrites;
constexpr size_t MAX_COMPATIBILITY_REWRITES = 512;
} // namespace

std::string ShaderUnit::applyCompatibility () const {
    // only a vertex unit's rewrite reads the linked unit, so only its key needs the linked source
    static const std::string noLink;
    const std::string& linked = this->m_type == GLSLContext::UnitType_Vertex && this->m_link != nullptr
	? this->m_link->m_preprocessed
	: noLink;
    std::string key;
    key.reserve (linked.size () + this->m_preprocessed.size () + 24);
    key += std::to_string (static_cast<int> (this->m_type)) + ':' + std::to_string (linked.size ()) + ':';
    key += linked;
    key += this->m_preprocessed;

    if (const auto found = s_compatibilityRewrites.find (key); found != s_compatibilityRewrites.end ()) {
	return found->second;
    }

    std::string rewritten = this->applyFragmentTexCoordCompatibility (
	this->applyTextureResolutionSwizzleCompatibility (this->applyLinkedVaryingCompatibility (this->m_preprocessed))
    );

    if (s_compatibilityRewrites.size () >= MAX_COMPATIBILITY_REWRITES) {
	s_compatibilityRewrites.clear ();
    }

    s_compatibilityRewrites.emplace (std::move (key), rewritten);
    return rewritten;
}

void ShaderUnit::forgetCompatibilityRewrites () { s_compatibilityRewrites.clear (); }

void ShaderUnit::parseComboConfiguration (const std::string& content, const int defaultValue) {
    // TODO: SUPPORT REQUIRES SO WE PROPERLY FOLLOW THE REQUIRED CHAIN
    std::string combo;
    int value = defaultValue;
    JSON data;
    bool parsed = false;
    try {
	data = WallpaperEngine::Data::JSON::parseLenient (content);
	parsed = true;
    } catch (const std::exception& e) {
	sLog.error ("Cannot parse combo metadata in shader ", this->m_file, ": ", e.what ());
	const auto recovered = recoverCombo (content, defaultValue);
	if (!recovered.has_value ()) {
	    return;
	}
	combo = recovered->name;
	value = recovered->value;
    }

    if (parsed) {
	combo = data.require<std::string> ("combo", "cannot parse combo information");
	const auto defvalue = data.find ("default");
	if (defvalue == data.end ()) {
	    // TODO: PROPERLY SUPPORT EMPTY COMBOS
	    value = defaultValue;
	} else if (defvalue->is_number_float ()) {
	    value = static_cast<int> (std::round (defvalue->get<float> ()));
	} else if (defvalue->is_number_integer ()) {
	    value = defvalue->get<int> ();
	} else if (defvalue->is_string ()) {
	    try {
		value = std::stoi (defvalue->get<std::string> ());
	    } catch (const std::exception&) {
		sLog.error (
		    "Cannot parse string combo default for ", combo, " in shader ", this->m_file, " - using ",
		    defaultValue
		);
	    }
	} else {
	    sLog.exception ("cannot parse combo information ", combo, ". unknown type for ", defvalue->dump ());
	}
    }

    this->m_usedCombos.emplace (combo, true);

    if (!this->m_combos.contains (combo) && !this->m_overrideCombos.contains (combo)) {
	this->m_discoveredCombos.emplace (combo, value);
    }
}

void ShaderUnit::parseParameterConfiguration (
    const std::string& type, const std::string& name, const std::string& content
) {
    // an ordinary comment
    if (const size_t first = content.find_first_not_of (" \t"); first == std::string::npos || content[first] != '{') {
	return;
    }

    JSON data;
    try {
	data = WallpaperEngine::Data::JSON::parseLenient (content);
    } catch (const std::exception& e) {
	sLog.error ("Cannot parse parameter metadata for ", name, " in shader ", this->m_file, ": ", e.what ());
	return;
    }
    const auto material = data.optional ("material");
    const auto defvalue = data.optional ("default");
    // auto range = data.find ("range");
    const auto combo = data.find ("combo");

    // this is not a real parameter
    auto constant = this->m_constants.end ();

    if (material.has_value ()) {
	constant = this->m_constants.find (*material);
    }

    if (constant == this->m_constants.end () && !defvalue.has_value ()) {
	if (type != "sampler2D") {
	    sLog.exception ("Cannot parse parameter data for ", name, " in shader ", this->m_file);
	}
    }

    Variables::ShaderVariable* parameter = nullptr;

    // a material parameter may carry no default when a constant resolved it above; it
    // starts at the type's zero and the constant supplies the value when the pass binds
    if (type == "vec4") {
	parameter = new Variables::ShaderVariableVector4 (
	    defvalue.has_value () ? VectorBuilder::parse<glm::vec4> (defvalue->get<std::string> ()) : glm::vec4 (0.0f)
	);
    } else if (type == "vec3") {
	parameter = new Variables::ShaderVariableVector3 (
	    defvalue.has_value () ? VectorBuilder::parse<glm::vec3> (*defvalue) : glm::vec3 (0.0f)
	);
    } else if (type == "vec2") {
	parameter = new Variables::ShaderVariableVector2 (
	    defvalue.has_value () ? VectorBuilder::parse<glm::vec2> (*defvalue) : glm::vec2 (0.0f)
	);
    } else if (type == "float") {
	float value = 0.0f;
	if (defvalue.has_value ()) {
	    value = defvalue->is_string () ? std::stof (defvalue->get<std::string> ()) : defvalue->get<float> ();
	}
	parameter = new Variables::ShaderVariableFloat (value);
    } else if (type == "int") {
	int value = 0;
	if (defvalue.has_value ()) {
	    value = defvalue->is_string () ? std::stoi (defvalue->get<std::string> ()) : defvalue->get<int> ();
	}
	parameter = new Variables::ShaderVariableInteger (value);
    } else if (type == "sampler2D" || type == "sampler2DComparison") {
	// samplers can have special requirements, check what sampler we're working with and create definitions
	// if needed
	const auto textureName = data.find ("default");
	size_t index = 0;
	try {
	    index = std::stoul (name.substr (std::string ("g_Texture").length ()));
	} catch (const std::exception&) {
	    sLog.error ("Cannot parse texture index from name: ", name, " in shader ", this->m_file);
	    return;
	}

	const auto paintDefaultColor = data.find ("paintdefaultcolor");
	if (paintDefaultColor != data.end () && paintDefaultColor->is_string ()) {
	    try {
		const std::string& colorStr = paintDefaultColor->get<std::string> ();
		const int colorComponents = VectorBuilder::preparseSize (colorStr);
		if (colorComponents == 4) {
		    this->m_paintDefaultColors.emplace (index, VectorBuilder::parse<glm::vec4> (colorStr));
		} else if (colorComponents == 3) {
		    this->m_paintDefaultColors.emplace (
			index, glm::vec4 (VectorBuilder::parse<glm::vec3> (colorStr), 1.0f)
		    );
		}
	    } catch (const std::exception& e) {
		sLog.error ("Cannot parse paintdefaultcolor for ", name, " in shader ", this->m_file, ": ", e.what ());
	    }
	}
	// Wallpaper Engine's raw-source scan keeps "formatcombo" as a bool per slot (0x140169220)
	const auto formatCombo = data.find ("formatcombo");
	if (formatCombo != data.end () && formatCombo->is_boolean () && formatCombo->get<bool> ()) {
	    this->m_formatComboSlots.insert (static_cast<int> (index));
	}

	const auto requireany = data.find ("requireany");
	const auto require = data.find ("require");
	// TODO: SUPPORT USER TEXTURES!!

	if (combo != data.end ()) {
	    // TODO: CLEANUP HOW THIS IS DETERMINED FIRST
	    // if the texture exists (and is not null), add to the combo
	    const auto textureSlotUsed
		= this->m_passTextures.contains (index) || this->m_overrideTextures.contains (index);
	    bool isRequired = false;
	    int comboValue = 1;

	    if (textureSlotUsed) {
		// nothing extra to do, the texture exists, the combo must be set
		// these tend to not have default value
		isRequired = true;
	    } else if (require != data.end ()) {
		// this is required based on certain conditions
		if (requireany != data.end () && requireany->get<bool> ()) {
		    // any of the values set are valid, check for them
		    for (const auto& item : require->items ()) {
			const std::string& macro = item.key ();
			const auto it = this->m_combos.find (macro);

			// required unless every listed value matches
			if (it == this->m_combos.end () || this->m_overrideCombos.contains (macro)
			    || it->second != item.value ()) {
			    isRequired = true;
			    break;
			}
		    }
		} else {
		    isRequired = true;

		    // required unless one listed value matches
		    for (const auto& item : require->items ()) {
			const std::string& macro = item.key ();
			const auto it = this->m_combos.find (macro);
			const auto overridden = this->m_overrideCombos.find (macro);

			// these can not exist and that'd be fine, we just care about the values
			const int* current = it != this->m_combos.end ()  ? &it->second
			    : overridden != this->m_overrideCombos.end () ? &overridden->second
									  : nullptr;

			if (current != nullptr && *current == item.value ()) {
			    isRequired = false;
			    break;
			}
		    }
		}
	    }

	    if (isRequired && !textureSlotUsed) {
		if (!defvalue.has_value ()) {
		    isRequired = false;
		} else {
		    // is the combo registered already?
		    // if not, add it with the default value
		    // there's already a combo providing this value, so it doesn't need to be added
		    if (this->m_combos.contains (*combo) || this->m_overrideCombos.contains (*combo)) {
			isRequired = false;
			// otherwise a default value must be used
		    } else if (defvalue->is_string ()) {
			comboValue = std::stoi (defvalue->get<std::string> ().c_str ());
		    } else if (defvalue->is_number ()) {
			comboValue = *defvalue;
		    } else {
			sLog.exception (
			    "Cannot determine default value for combo ", combo->get<std::string> (),
			    " because it's not specified by the shader and is not given a default value: ", this->m_file
			);
		    }
		}
	    }

	    if (isRequired) {
		// add the new combo to the list
		this->m_discoveredCombos.emplace (*combo, comboValue);
		// textures linked to combos need to be tracked too
		this->m_usedCombos.emplace (*combo, true);

		const auto components = data.find ("components");
		if (textureSlotUsed && components != data.end () && components->is_array ()) {
		    int componentIndex = 0;
		    for (const auto& component : *components) {
			const int thisComponent = componentIndex++;
			const auto componentCombo = component.find ("combo");
			if (componentCombo == component.end () || !componentCombo->is_string ()) {
			    continue;
			}
			if (this->m_combos.contains (*componentCombo)
			    || this->m_overrideCombos.contains (*componentCombo)) {
			    continue;
			}
			const std::string comboName = *componentCombo;
			// a component combo is on only when the mask carries the painted bit for that channel
			const auto flagsIt = this->m_textureFlags.find (index);
			const uint32_t flags = flagsIt != this->m_textureFlags.end () ? flagsIt->second : 0;
			const bool enable = (flags & (1u << (20 + thisComponent))) != 0;
			if (getenv ("LWE_AUDIT") != nullptr) {
			    sLog.out (
				"LWE-AUDIT PBRMASKS component ", comboName, " enable=", enable, " slot=", index,
				" flags=", flags, " shader=", this->m_file
			    );
			}
			if (!enable) {
			    continue;
			}
			this->m_discoveredCombos.emplace (*componentCombo, 1);
			this->m_usedCombos.emplace (*componentCombo, true);
		    }
		}
	    }
	}

	// an empty default is no default: the slot stays unbound, as in Wallpaper Engine (0x14014d970, 0x1401a1d10)
	if (textureName != data.end () && textureName->is_string () && !textureName->get<std::string> ().empty ()) {
	    this->m_defaultTextures.emplace (index, *textureName);
	}

	// samplers are not saved, we can ignore them for now
	return;
    } else {
	sLog.error ("Unknown parameter type: ", type, " for ", name, " in shader ", this->m_file);
	return;
    }

    if (material.has_value () && parameter != nullptr) {
	parameter->setIdentifierName (*material);
	parameter->setName (name);

	this->m_parameters.push_back (parameter);
    } else {
	// nothing binds a parameter without a material, so nothing else would free it
	delete parameter;
    }
}

const ComboMap& ShaderUnit::getCombos () const { return this->m_combos; }

const ComboMap& ShaderUnit::getDiscoveredCombos () const { return this->m_discoveredCombos; }

ShaderUnit::~ShaderUnit () {
    for (const auto* parameter : this->m_parameters) {
	delete parameter;
    }
}

void ShaderUnit::linkToUnit (const ShaderUnit* unit) { this->m_link = unit; }

const ShaderUnit* ShaderUnit::getLinkedUnit () const { return this->m_link; }

const std::string& ShaderUnit::compile () {
    if (!this->m_final.empty ()) {
	return this->m_final;
    }

    this->m_final = SHADER_HEADER (this->m_file);

    if (this->m_type == GLSLContext::UnitType_Fragment) {
	this->m_final += FRAGMENT_SHADER_DEFINES;
    } else {
	this->m_final += VERTEX_SHADER_DEFINES;
    }

    std::map<std::string, bool> addedCombos;

    static const char* s_forceCombo = getenv ("LWE_FORCECOMBO");
    if (s_forceCombo != nullptr) {
	const std::string spec = s_forceCombo;
	if (const auto eq = spec.find ('='); eq != std::string::npos) {
	    std::string uppercase;
	    std::ranges::transform (spec.substr (0, eq), std::back_inserter (uppercase), ::toupper);
	    const int value = atoi (spec.c_str () + eq + 1);
	    this->m_final += DEFINE_COMBO (uppercase, value);
	    addedCombos.emplace (uppercase, true);
	    static bool s_logged = false;
	    if (!s_logged) {
		s_logged = true;
		sLog.out ("LWE-FORCECOMBO forcing ", uppercase, "=", value, " on all shader units");
	    }
	}
    }

    const auto addCombos = [this, &addedCombos] (const ComboMap& combos) {
	for (const auto& [name, value] : combos) {
	    std::string uppercase;
	    std::ranges::transform (name, std::back_inserter (uppercase), ::toupper);

	    if (!addedCombos.contains (uppercase)) {
		this->m_final += DEFINE_COMBO (uppercase, value);
		addedCombos.emplace (uppercase, true);
	    }
	}
    };

    addCombos (this->m_overrideCombos);
    // now add all the combos to the source
    addCombos (this->m_combos);
    addCombos (this->m_discoveredCombos);

    if (this->m_link != nullptr) {
	addCombos (this->m_link->getCombos ());
	addCombos (this->m_link->getDiscoveredCombos ());
    }

    // rename the reserved words this unit uses as names; both units of a pass agree, so varyings still link
    for (const auto word : RESERVED_IDENTIFIERS) {
	if (!containsWord (this->m_preprocessed, word) || declaresInterface (this->m_preprocessed, word)
	    || (this->m_link != nullptr && declaresInterface (this->m_link->m_preprocessed, word))) {
	    continue;
	}

	this->m_final += "#define " + std::string (word) + " _lwe_" + std::string (word) + "\n";
    }

    // this should be the rest of the shader
    this->m_final += "#line 1 0\n";
    this->m_final += this->applyCompatibility ();

    static const char* s_shaderDump = getenv ("LWE_SHADERDUMP_MATCH");
    if (s_shaderDump != nullptr && s_shaderDump[0] != '\0' && this->m_file.find (s_shaderDump) != std::string::npos) {
	const char* home = getenv ("HOME");
	if (home != nullptr) {
	    std::string safeName;
	    for (const char c : this->m_file) {
		safeName += (isalnum (c) != 0 ? c : '_');
	    }
	    const auto dir = WallpaperEngine::State::probesDir ();
	    std::error_code ec;
	    std::filesystem::create_directories (dir, ec);
	    const std::string path
		= (dir
		   / ("shaderdump-" + safeName + (this->m_type == GLSLContext::UnitType_Vertex ? ".vert" : ".frag")
		      + ".glsl"))
		      .string ();
	    std::ofstream out (path, std::ios::trunc);
	    out << this->m_final;
	    sLog.out ("LWE-SHADERDUMP wrote ", path);
	}
    }

    // the pass itself handles shader compilation, the unit doesn't have enough information for this step
    return this->m_final;
}

const std::vector<Variables::ShaderVariable*>& ShaderUnit::getParameters () const { return this->m_parameters; }

void ShaderUnit::retainActiveParameters (const std::set<std::string>& activeUniforms) {
    std::erase_if (this->m_parameters, [&activeUniforms] (const Variables::ShaderVariable* parameter) {
	if (activeUniforms.contains (parameter->getName ())) {
	    return false;
	}

	delete parameter;
	return true;
    });
}
std::vector<ShaderUnit::Error> ShaderUnit::locateErrors (const std::string& log) const {
    static const std::regex located (R"(ERROR: (\d+):(\d+): ([^\n]*))");
    std::vector<Error> errors;

    for (auto it = std::sregex_iterator (log.begin (), log.end (), located); it != std::sregex_iterator (); ++it) {
	const size_t file = std::stoul ((*it)[1]);
	const std::string own = this->m_file + (this->m_type == GLSLContext::UnitType_Vertex ? ".vert" : ".frag");

	if (file <= this->m_includedFiles.size ()) {
	    errors.push_back (
		{ .file = "shaders/" + (file == 0 ? own : this->m_includedFiles[file - 1]),
		  .line = std::stoi ((*it)[2]),
		  .message = (*it)[3] }
	    );
	}
    }

    return errors;
}

const TextureMap& ShaderUnit::getTextures () const { return this->m_defaultTextures; }

const std::map<int, glm::vec4>& ShaderUnit::getPaintDefaultColors () const { return this->m_paintDefaultColors; }

const std::set<int>& ShaderUnit::getFormatComboSlots () const { return this->m_formatComboSlots; }
