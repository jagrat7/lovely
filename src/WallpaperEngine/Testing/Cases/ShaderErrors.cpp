#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unistd.h>

#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Render/Shaders/GLSLContext.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Shaders/ShaderUnit.h"

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::Render::Shaders;

namespace {
struct ShaderFolder {
    ShaderFolder () :
	root (std::filesystem::temp_directory_path () / ("lwe-shader-errors-" + std::to_string (::getpid ()))) {
	std::filesystem::remove_all (this->root);
	std::filesystem::create_directories (this->root / "shaders");
	this->write (
	    "glow.vert", "attribute vec3 a_Position;\nvoid main() {\n\tgl_Position = vec4(a_Position, 1.0);\n}\n"
	);
    }
    ~ShaderFolder () { std::filesystem::remove_all (this->root); }

    void write (const std::string& name, const std::string& text) const {
	std::ofstream (this->root / "shaders" / name) << text;
    }

    /** What stops glow.frag from compiling */
    [[nodiscard]] std::vector<ShaderUnit::Error> errors () const {
	auto container = std::make_unique<Container> ();
	container->mount (this->root, "/");
	const AssetLocator locator (std::move (container));
	const ComboMap combos;
	const TextureMap textures;
	const ShaderConstantMap constants;
	Shader shader (locator, "glow", combos, combos, textures, textures, constants, constants);
	try {
	    (void)GLSLContext::get ().toGlsl (shader.vertex (), shader.fragment ());
	} catch (const std::exception& error) {
	    return shader.getFragment ().locateErrors (error.what ());
	}
	return {};
    }

    const std::filesystem::path root;
};
} // namespace

TEST_CASE ("a shader error is found on the line it was written on", "[shaders]") {
    const ShaderFolder folder;
    folder.write ("inner.h", "float inner(float x) {\n\treturn x;\n}\n");
    folder.write ("outer.h", "\n#include \"inner.h\"\nfloat outer(float x) {\n\treturn inner(x);\n}\n");

    SECTION ("in the shader itself, after its includes") {
	folder.write (
	    "glow.frag",
	    "#include \"outer.h\"\n"
	    "varying vec2 v_TexCoord;\n"
	    "#if 1\n"
	    "uniform float u_Amount;\n"
	    "#endif\n"
	    "\n"
	    "void main() {\n"
	    "\tfloat a = outer(u_Amount);\n"
	    "\tfloat b = missing;\n"
	    "\tgl_FragColor = vec4(a + b);\n"
	    "}\n"
	);
	const auto errors = folder.errors ();
	REQUIRE_FALSE (errors.empty ());
	CHECK (errors[0].file == "shaders/glow.frag");
	CHECK (errors[0].line == 9);
	CHECK (errors[0].message.find ("missing") != std::string::npos);
    }

    SECTION ("before its includes") {
	folder.write (
	    "glow.frag",
	    "#include \"outer.h\"\n"
	    "varying vec2 v_TexCoord\n"
	    "uniform float u_Amount;\n"
	    "void main() {\n"
	    "\tgl_FragColor = vec4(outer(u_Amount));\n"
	    "}\n"
	);
	const auto errors = folder.errors ();
	REQUIRE_FALSE (errors.empty ());
	CHECK (errors[0].file == "shaders/glow.frag");
	CHECK (errors[0].line == 3);
    }

    SECTION ("in a file an include includes, and after it") {
	folder.write ("glow.frag", "#include \"outer.h\"\nvoid main() {\n\tgl_FragColor = vec4(outer(1.0));\n}\n");
	CHECK (folder.errors ().empty ());

	folder.write ("inner.h", "float inner(float x) {\n\treturn y;\n}\n");
	auto errors = folder.errors ();
	REQUIRE_FALSE (errors.empty ());
	CHECK (errors[0].file == "shaders/inner.h");
	CHECK (errors[0].line == 2);

	folder.write ("inner.h", "float inner(float x) {\n\treturn x;\n}\n");
	folder.write ("outer.h", "\n#include \"inner.h\"\nfloat outer(float x) {\n\treturn z;\n}\n");
	errors = folder.errors ();
	REQUIRE_FALSE (errors.empty ());
	CHECK (errors[0].file == "shaders/outer.h");
	CHECK (errors[0].line == 4);
    }
}
