#include "TextureCache.h"
#include <cstring>
#include <map>

#include "AlbumTexture.h"
#include "WallpaperEngine/FileSystem/Container.h"

#include "CTexture.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/LoadQuality.h"
#include "WallpaperEngine/Render/MipResidency.h"

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Parsers/TextureParser.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Assets;

#include "WallpaperEngine/FreezeProbe.h"
#include <future>
#include <stb_image.h>

// Benchmark only. Exactly the generated, single-mip PNG fixture, once per fresh daemon.
// The harness signals after warmup and waits for ready before sending the real show.
namespace freeze {
using Batch = std::map<std::string, TextureUniquePtr>;
static Batch prepared;
static Batch prepare (std::filesystem::path dir) {
    Span all { "worker" };
    Batch batch;
    for (int i = 0; i < 16; ++i) {
	auto key = "bench" + std::to_string (i);
	auto file = std::make_shared<std::ifstream> (dir / (key + ".tex"), std::ios::binary);
	auto texture = TextureParser::parse (BinaryReader (file));
	auto& mip = *texture->images.at (0).at (0);
	int w, h, c;
	std::unique_ptr<unsigned char, decltype (&stbi_image_free)> pixels (
	    stbi_load_from_memory (
		reinterpret_cast<unsigned char*> (mip.uncompressedData.get ()), mip.uncompressedSize, &w, &h, &c, 4
	    ),
	    stbi_image_free
	);
	if (!pixels || w != 2048 || h != 2048) {
	    throw std::runtime_error ("wrong benchmark fixture");
	}
	mip.compression = 0;
	mip.compressedData.reset ();
	mip.uncompressedSize = mip.compressedSize = w * h * 4;
	mip.uncompressedData = std::make_unique_for_overwrite<char[]> (mip.uncompressedSize);
	std::memcpy (mip.uncompressedData.get (), pixels.get (), mip.uncompressedSize);
	texture->freeImageFormat = FIF_UNKNOWN;
	batch.emplace (key, std::move (texture));
    }
    return batch;
}
void tick () {
    static const char* path = getenv ("FREEZE_FIXTURE");
    if (!path) {
	return;
    }
    static std::future<Batch> job;
    static bool started = false;
    if (!started && std::filesystem::exists (std::filesystem::path (getenv ("HOME")) / "begin")) {
	started = true;
	job = std::async (std::launch::async, prepare, path);
    }
    if (job.valid () && job.wait_for (std::chrono::seconds (0)) == std::future_status::ready) {
	prepared = job.get ();
	std::ofstream (std::filesystem::path (getenv ("HOME")) / "ready") << "ready";
    }
}
}

TextureCache::TextureCache (RenderContext& context) : Helpers::ContextAware (context) {
    // these textures are special cases, so make sure they're created only upon request
    this->m_currentThumbnail = std::make_shared<AlbumTexture> (this->getContext ());

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_currentThumbnail->getTextureID (0), -1, "$mediaThumbnail");
#endif

    this->m_previousThumbnail = std::make_shared<AlbumTexture> (this->getContext ());

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_previousThumbnail->getTextureID (0), -1, "$mediaPreviousThumbnail");
#endif

    // load the latest texture (if available)
    this->m_currentThumbnail->load ();

    // add these to the cache and return the right one
    this->m_textureCache.insert_or_assign ({ nullptr, "$mediaThumbnail" }, this->m_currentThumbnail);
    this->m_textureCache.insert_or_assign ({ nullptr, "$mediaPreviousThumbnail" }, this->m_previousThumbnail);

    this->m_mediaCallback = this->getContext ().getMediaSource ().addAlbumArtListener (
	[this] (const Media::MediaSource::MediaInfo& data) {
	    if (this->m_currentThumbnail->isReady ()) {
		// copy over pixel data and setup the new texture with the new data
		this->m_previousThumbnail->copyContents (*this->m_currentThumbnail);
	    }

	    // load the next image
	    this->m_currentThumbnail->load ();
	}
    );
}

TextureCache::~TextureCache () { this->m_mediaCallback (); }

std::shared_ptr<const TextureProvider> TextureCache::resolve (const Project& project, const std::string& filename) {
    // one texture per form: a show that asks for raw uploads or the authored chain is not
    // handed the compressed or capped texture another show loaded under the same name
    const auto& quality = this->getContext ().getApp ().getContext ().settings.render.quality;
    const Key key {
	filename.starts_with ('$') ? nullptr : &project,
	cacheKey (filename, LoadQuality::texcomp (quality.texcomp), LoadQuality::texdetailAuto (quality.texdetail)),
    };

    if (const auto found = this->m_textureCache.find (key); found != this->m_textureCache.end ()) {
	return found->second;
    }

    freeze::Span resolveSpan { "texture" };
    auto parsedTexture = [&] {
	if (auto entry = freeze::prepared.extract (filename); !entry.empty ()) {
	    return std::move (entry.mapped ());
	}
	const auto contents = project.assetLocator->texture (filename);
	auto stream = BinaryReader (contents);

	// Create metadata loader lambda that captures the assetLocator
	// so we need to construct the full path here
	auto metadataLoader = [&project] (const std::string& metaFilename) -> std::string {
	    std::filesystem::path fullPath = std::filesystem::path ("materials") / metaFilename;
	    return project.assetLocator->readString (fullPath);
	};

	return TextureParser::parse (stream, filename, metadataLoader);
    }();
    // mip residency: the scene-load reference map decided this texture's
    // cappability before anything resolved; the cap itself resolves LIVE from
    // the current outputs at this moment (hotplug-fresh, never launch-cached);
    // 0 = full chain (default path)
    const int capDim = MipResidency::cappable (filename)
	? MipResidency::capDimension (MipResidency::largestOutputDimension (this->getContext ()))
	: 0;
    auto texture = std::make_shared<CTexture> (this->getContext (), std::move (parsedTexture), capDim);

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, texture->getTextureID (0), -1, filename.c_str ());
#endif

    if (getenv ("LWE_AUDIT") != nullptr) {
	sLog.out ("LWE-AUDIT texture resolve '", filename, "' -> texid=", texture->getTextureID (0));
    }
    this->m_textureCache.insert_or_assign (key, texture);

    return texture;
}

std::string TextureCache::cacheKey (const std::string& filename, const bool texcomp, const bool detailAuto) {
    if (!filename.empty () && filename[0] == '$') {
	return filename;
    }
    return filename + (texcomp ? "" : "|raw") + (detailAuto ? "" : "|full");
}

size_t TextureCache::evictUnused () {
    static const bool dump = getenv ("LWE_TEXCACHEDUMP") != nullptr;
    size_t evicted = 0;

    for (auto it = this->m_textureCache.begin (); it != this->m_textureCache.end ();) {
	if (it->second.use_count () == 1) {
	    it = this->m_textureCache.erase (it);
	    evicted++;
	} else {
	    if (dump) {
		sLog.out ("LWE-TEXCACHE survivor ", it->first.second, " refs=", it->second.use_count ());
	    }
	    ++it;
	}
    }

    return evicted;
}
