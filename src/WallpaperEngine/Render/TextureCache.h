#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "TextureProvider.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/RenderContext.h"

using namespace WallpaperEngine::Render;

namespace WallpaperEngine::Render {
class AlbumTexture;
class UserTexture;
namespace Helpers {
    class ContextAware;
}

class RenderContext;

class TextureCache final : Helpers::ContextAware {
public:
    explicit TextureCache (RenderContext& context);
    ~TextureCache () override;

    /**
     * Checks if the given texture was already loaded and returns it
     * If the texture was not loaded yet, it tries to load it from the container
     *
     * @param filename
     * @return
     */
    std::shared_ptr<const TextureProvider> resolve (const std::string& filename);

    /** cache key under the show's quality choices; names beginning with $ keep their plain name */
    [[nodiscard]] static std::string cacheKey (const std::string& filename, bool texcomp, bool detailAuto);

    /**
     * Registers a texture in the cache
     *
     * @param name
     * @param texture
     */
    void store (const std::string& name, std::shared_ptr<const TextureProvider> texture);

    size_t evictUnused ();

    /**
     * The picture or video a user picked for a texture, kept up to date as they pick another
     *
     * @param property A scene texture, or a shortcut, whose icon it shows
     * @param aspect Width over height to crop it to, or 0 for its own
     */
    std::shared_ptr<const TextureProvider>
    resolveUser (const Data::Model::PropertySharedPtr& property, float aspect);
    /** Loads what was picked since the last frame, and plays the videos */
    void updateUserTextures ();

private:
    /** The previous album thumbnail texture */
    std::shared_ptr<const AlbumTexture> m_previousThumbnail = nullptr;
    /** The current album thumbnail texture */
    std::shared_ptr<const AlbumTexture> m_currentThumbnail = nullptr;
    /** Cached textures */
    std::map<std::string, std::shared_ptr<const TextureProvider>> m_textureCache = {};
    /** Those in use; the passes that show them own them */
    std::vector<std::weak_ptr<const UserTexture>> m_userTextures = {};
    /** The callback to de-register media events */
    std::function<void ()> m_mediaCallback;
};
} // namespace WallpaperEngine::Render
