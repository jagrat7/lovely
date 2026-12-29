#include "UserTexture.h"

#include "RenderContext.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <stb_image.h>
#include <utility>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::VideoPlayback::MPV;

UserTexture::UserTexture (RenderContext& context, PropertySharedPtr property, const float aspect) :
    Helpers::ContextAware (context), m_property (std::move (property)), m_aspect (aspect) {
    glGenTextures (1, &this->m_textureID);
    glBindTexture (GL_TEXTURE_2D, this->m_textureID);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);

    this->m_unlisten = this->m_property->listen ([this] (const DynamicValue&, DynamicValue::UpdateSource) {
	this->m_changed = true;
    });
    this->load ();
}

UserTexture::~UserTexture () {
    this->m_unlisten ();
    // before the texture it draws to
    this->m_player.reset ();
    glDeleteTextures (1, &this->m_textureID);
}

bool UserTexture::shows (const PropertySharedPtr& property, const float aspect) const {
    return this->m_property == property && this->m_aspect == aspect;
}

bool UserTexture::belongsTo (const Project& project) const {
    const auto found = project.properties.find (this->m_property->name);
    return found != project.properties.end () && found->second == this->m_property;
}

void UserTexture::setPaused (const bool paused) const {
    this->m_paused = paused;

    if (this->m_player != nullptr) {
	paused ? this->m_player->setPaused () : this->m_player->clearPaused ();
    }
}

void UserTexture::setResting (const bool resting) const {
    if (resting == std::exchange (this->m_resting, resting) || this->m_player == nullptr) {
	return;
    }

    resting ? this->m_player->decrementUsageCount () : this->m_player->incrementUsageCount ();
}

void UserTexture::setSize (const uint32_t width, const uint32_t height) const {
    this->m_resolution = { width, height, width, height };
}

void UserTexture::load () const {
    this->m_changed = false;
    this->m_player.reset ();
    this->setSize (0, 0);

    const auto* shortcut = dynamic_cast<const PropertyUserShortcut*> (this->m_property.get ());
    const std::filesystem::path file = shortcut != nullptr
	? shortcut->getShortcut ().value_or (UserShortcut {}).icon
	: this->m_property->getString ();
    std::error_code error;

    // a path from the user's own disk, never an address
    if (!file.is_absolute () || !std::filesystem::is_regular_file (file, error)) {
	if (!file.empty ()) {
	    sLog.error ("Cannot find the file picked for ", this->m_property->name, ": ", file.string ());
	}
	return;
    }

    std::string extension = file.extension ().string ();
    std::ranges::transform (extension, extension.begin (), [] (const unsigned char c) { return std::tolower (c); });

    if (extension == ".mp4" || extension == ".webm" || extension == ".gif") {
	this->m_player = createPlayer (this->getContext (), this->m_textureID, file, 1, 1);
	if (this->m_aspect > 0.0f) {
	    this->m_player->setAspect (this->m_aspect);
	}
	this->m_player->setMuted ();
	this->m_player->setUntimed ();
	const glm::ivec2 screen = this->getContext ().getOutput ().largestScreenSize ();
	this->m_player->setTargetCap (screen.x, screen.y);
	if (this->m_paused) {
	    this->m_player->setPaused ();
	}
	if (!this->m_resting) {
	    this->m_player->incrementUsageCount ();
	}
	return;
    }

    int width = 0, height = 0, channels = 0;
    auto* pixels = stbi_load (file.c_str (), &width, &height, &channels, 4);

    if (pixels == nullptr) {
	sLog.error ("Cannot read the picture picked for ", this->m_property->name, ": ", stbi_failure_reason ());
	return;
    }

    ScopeGuard guard ([pixels] { stbi_image_free (pixels); });

    // the middle of the picture, in the shape of what it replaces
    int shownWidth = width, shownHeight = height;
    if (this->m_aspect > 0.0f) {
	shownWidth = std::clamp (static_cast<int> (std::lround (height * this->m_aspect)), 1, width);
	shownHeight = std::clamp (static_cast<int> (std::lround (width / this->m_aspect)), 1, height);
    }

    glBindTexture (GL_TEXTURE_2D, this->m_textureID);
    glPixelStorei (GL_UNPACK_ROW_LENGTH, width);
    glPixelStorei (GL_UNPACK_SKIP_PIXELS, (width - shownWidth) / 2);
    glPixelStorei (GL_UNPACK_SKIP_ROWS, (height - shownHeight) / 2);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, shownWidth, shownHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glPixelStorei (GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei (GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei (GL_UNPACK_SKIP_ROWS, 0);
    this->setSize (shownWidth, shownHeight);
}

void UserTexture::update () const {
    if (this->m_changed) {
	this->load ();
    }

    if (this->m_player != nullptr) {
	this->m_player->render ();
	if (this->m_player->hasPicture ()) {
	    this->setSize (this->m_player->getWidth (), this->m_player->getHeight ());
	}
    }
}

GLuint UserTexture::getTextureID (uint32_t) const { return this->m_textureID; }
uint32_t UserTexture::getTextureWidth (uint32_t) const { return static_cast<uint32_t> (this->m_resolution.x); }
uint32_t UserTexture::getTextureHeight (uint32_t) const { return static_cast<uint32_t> (this->m_resolution.y); }
uint32_t UserTexture::getRealWidth () const { return static_cast<uint32_t> (this->m_resolution.z); }
uint32_t UserTexture::getRealHeight () const { return static_cast<uint32_t> (this->m_resolution.w); }
TextureFormat UserTexture::getFormat () const { return TextureFormat_ARGB8888; }
uint32_t UserTexture::getFlags () const { return TextureFlags_ClampUVs; }
const std::vector<FrameSharedPtr>& UserTexture::getFrames () const { return this->m_frames; }
const glm::vec4* UserTexture::getResolution () const { return &this->m_resolution; }
bool UserTexture::isAnimated () const { return false; }
uint32_t UserTexture::getSpritesheetCols () const { return 0; }
uint32_t UserTexture::getSpritesheetRows () const { return 0; }
uint32_t UserTexture::getSpritesheetFrames () const { return 0; }
float UserTexture::getSpritesheetDuration () const { return 0.0f; }
bool UserTexture::isReady () const { return this->m_resolution.x > 0.0f; }
void UserTexture::incrementUsageCount () const { }
void UserTexture::decrementUsageCount () const { }
