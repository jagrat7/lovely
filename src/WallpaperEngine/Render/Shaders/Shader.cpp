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

GLSLContext::Translation Shader::translate () {
    try {
	return GLSLContext::get ().toGlsl (this->vertex (), this->fragment ());
    } catch (const std::exception& error) {
	const auto failure = std::current_exception ();
	// before the units place their includes again, which moves their lines
	const auto messages = this->describeErrors (error.what ());

	try {
	    this->m_vertex.placeIncludesAsWritten ();
	    this->m_fragment.placeIncludesAsWritten ();
	    return GLSLContext::get ().toGlsl (this->vertex (), this->fragment ());
	} catch (const std::exception&) {
	    for (const auto& message : messages) {
		sLog.error (message);
	    }
	    std::rethrow_exception (failure);
	}
    }
}

const ShaderUnit& Shader::getVertex () const { return this->m_vertex; }

const ShaderUnit& Shader::getFragment () const { return this->m_fragment; }

const std::map<std::string, int>& Shader::getCombos () const { return this->m_combos; }

std::vector<std::string> Shader::describeErrors (const std::string& log) const {
    const ShaderUnit& unit = log.find ("vertex unit") != std::string::npos ? this->m_vertex : this->m_fragment;
    std::vector<std::string> messages;

    for (const auto& [file, line, message] : unit.locateErrors (log)) {
	messages.push_back ("ShaderError [" + file + ":" + std::to_string (line) + "]: " + message);
    }

    // linking has no line to point at
    if (messages.empty ()) {
	messages.push_back ("ShaderError [shaders/" + this->m_file + "]: " + log.substr (0, log.find ('\n')));
    }

    return messages;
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
