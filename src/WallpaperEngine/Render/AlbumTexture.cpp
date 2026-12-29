#include "AlbumTexture.h"

#include "RenderContext.h"

using namespace WallpaperEngine::Render;

AlbumTexture::AlbumTexture (RenderContext& context) : Helpers::ContextAware (context) {
    // setup a basic texture with clamping and no mipmaps
    this->m_resolution = glm::vec4 (1.0f, 1.0f, 1.0f, 1.0f);

    glGenTextures (1, &this->m_textureID);
    glBindTexture (GL_TEXTURE_2D, this->m_textureID);

    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);

    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);

    glTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 8.0f);
}

AlbumTexture::~AlbumTexture () { glDeleteTextures (1, &this->m_textureID); }

GLuint AlbumTexture::getTextureID (uint32_t imageIndex) const { return this->m_textureID; }
uint32_t AlbumTexture::getTextureWidth (uint32_t imageIndex) const { return this->m_width; }
uint32_t AlbumTexture::getTextureHeight (uint32_t imageIndex) const { return this->m_height; }
uint32_t AlbumTexture::getRealWidth () const { return this->m_width; }
uint32_t AlbumTexture::getRealHeight () const { return this->m_height; }
TextureFormat AlbumTexture::getFormat () const { return TextureFormat_ARGB8888; }
uint32_t AlbumTexture::getFlags () const { return TextureFlags_NoFlags; }
const std::vector<FrameSharedPtr>& AlbumTexture::getFrames () const { return this->m_frames; }
const glm::vec4* AlbumTexture::getResolution () const { return &this->m_resolution; }
bool AlbumTexture::isAnimated () const { return false; }
uint32_t AlbumTexture::getSpritesheetCols () const { return 1; }
uint32_t AlbumTexture::getSpritesheetRows () const { return 1; }
uint32_t AlbumTexture::getSpritesheetFrames () const { return 1; }
float AlbumTexture::getSpritesheetDuration () const { return 0.0f; }

void AlbumTexture::incrementUsageCount () const { }
void AlbumTexture::decrementUsageCount () const { }
void AlbumTexture::update () const { }

void AlbumTexture::load (const Media::Cover* cover) const {
    // without one the pass shows the texture its author put there instead
    this->m_width = cover != nullptr ? cover->width : 0;
    this->m_height = cover != nullptr ? cover->height : 0;

    if (cover == nullptr) {
	return;
    }

    this->m_resolution = glm::vec4 (this->m_width, this->m_height, this->m_width, this->m_height);
    glBindTexture (GL_TEXTURE_2D, this->m_textureID);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_RGBA8, cover->width, cover->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, cover->pixels.data ()
    );
}

bool AlbumTexture::isReady () const {
    // these are only ready to be rendered if their content's are present
    return this->m_width > 0 && this->m_height > 0;
}