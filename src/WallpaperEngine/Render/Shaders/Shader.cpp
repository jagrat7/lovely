#include <fstream>
#include <string>
#include <utility>

// shader compiler
#include <WallpaperEngine/Render/Shaders/Shader.h>
#include <regex>

#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"

#include "GLSLContext.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Assets;

namespace WallpaperEngine::Render::Shaders {
Shader::Shader (
    const AssetLocator& assetLocator, std::string filename, const ComboMap& combos, const ComboMap& overrideCombos,
    const TextureMap& textures, const TextureMap& overrideTextures, const ShaderConstantMap& constants,
    const ShaderConstantMap& materialConstants, const std::map<int, uint32_t>& textureFlags
) :
    m_vertex (
	GLSLContext::UnitType_Vertex, filename, assetLocator.vertexShader (filename), assetLocator, constants, textures,
	overrideTextures, combos, overrideCombos, materialConstants, textureFlags
    ),
    m_fragment (
	GLSLContext::UnitType_Fragment, filename, assetLocator.fragmentShader (filename), assetLocator, constants,
	textures, overrideTextures, combos, overrideCombos, materialConstants, textureFlags
    ),
    m_file (std::move (filename)), m_combos (combos), m_passTextures (textures) {
    // link shaders between them
    this->m_vertex.linkToUnit (&this->m_fragment);
    this->m_fragment.linkToUnit (&this->m_vertex);
}

const std::string& Shader::vertex () { return this->m_vertex.compile (); }

const std::string& Shader::fragment () { return this->m_fragment.compile (); }

const ShaderUnit& Shader::getVertex () const { return this->m_vertex; }

const ShaderUnit& Shader::getFragment () const { return this->m_fragment; }

const std::map<std::string, int>& Shader::getCombos () const { return this->m_combos; }

void Shader::logErrors (const std::string& log) const {
    const ShaderUnit& unit = log.find ("vertex unit") != std::string::npos ? this->m_vertex : this->m_fragment;
    const auto errors = unit.locateErrors (log);

    for (const auto& error : errors) {
	sLog.error ("ShaderError [", error.file, ":", error.line, "]: ", error.message);
    }

    // linking has no line to point at
    if (errors.empty ()) {
	sLog.error ("ShaderError [shaders/", this->m_file, "]: ", log.substr (0, log.find ('\n')));
    }
}

void Shader::retainActiveParameters (const GLSLContext::Translation& translation) {
    this->m_vertex.retainActiveParameters (translation.vertexUniforms);
    this->m_fragment.retainActiveParameters (translation.fragmentUniforms);
}

Shader::ParameterSearchResult Shader::findParameter (const std::string& name) const {
    Variables::ShaderVariable* vertex = nullptr;
    Variables::ShaderVariable* fragment = nullptr;

    for (const auto& cur : this->m_vertex.getParameters ()) {
	if (cur->getIdentifierName () == name) {
	    vertex = cur;
	    break;
	}
    }

    for (const auto& cur : this->m_fragment.getParameters ()) {
	if (cur->getIdentifierName () == name) {
	    fragment = cur;
	    break;
	}
    }

    return {
	.vertex = vertex,
	.fragment = fragment,
    };
}
} // namespace WallpaperEngine::Render::Shaders
