#include "SvgPicture.h"

#include <cmath>
#include <dlfcn.h>
#include <stdexcept>

using namespace WallpaperEngine::Data::Assets;

namespace {
// what the engine uses of librsvg, cairo and GLib, whose headers would bring a desktop's worth of
// packages to the build; none of it has changed since librsvg 2.52
struct Error {
    uint32_t domain;
    int code;
    char* message;
};
struct Length {
    double value;
    int unit;
};
struct Rectangle {
    double x, y, width, height;
};
constexpr int CAIRO_FORMAT_ARGB32 = 0;

struct Library {
    // kept for good: GLib knows its types by their addresses, so once used it can't be loaded anew
    void* library = dlopen ("librsvg-2.so.2", RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    bool complete = this->library != nullptr;

    void* (*newFromData) (const uint8_t*, size_t, Error**) = this->find ("rsvg_handle_new_from_data");
    int (*sizeInPixels) (void*, double*, double*) = this->find ("rsvg_handle_get_intrinsic_size_in_pixels");
    void (*dimensions) (void*, int*, Length*, int*, Length*, int*, Rectangle*)
	= this->find ("rsvg_handle_get_intrinsic_dimensions");
    int (*render) (void*, void*, const Rectangle*, Error**) = this->find ("rsvg_handle_render_document");
    // these are in libraries that librsvg needs, where dlsym looks too
    void (*unref) (void*) = this->find ("g_object_unref");
    void (*freeError) (Error*) = this->find ("g_error_free");
    void* (*newSurface) (uint8_t*, int, int, int, int) = this->find ("cairo_image_surface_create_for_data");
    void (*freeSurface) (void*) = this->find ("cairo_surface_destroy");
    void* (*newCairo) (void*) = this->find ("cairo_create");
    void (*freeCairo) (void*) = this->find ("cairo_destroy");
    int (*status) (void*) = this->find ("cairo_status");
    void (*scale) (void*, double, double) = this->find ("cairo_scale");
    void (*translate) (void*, double, double) = this->find ("cairo_translate");

    /** the symbol as whatever function it is assigned to */
    struct Symbol {
	void* address;
	template <typename Function> operator Function*() const { return reinterpret_cast<Function*> (this->address); }
    };

    Symbol find (const char* name) {
	void* symbol = this->library != nullptr ? dlsym (this->library, name) : nullptr;
	this->complete = this->complete && symbol != nullptr;
	return { symbol };
    }

    /** The message of the error, which it frees */
    std::string take (Error* error) const {
	std::string message = error != nullptr ? error->message : "unknown error";
	message.erase (message.find_last_not_of (" \n") + 1);

	if (error != nullptr) {
	    this->freeError (error);
	}

	return message;
    }
};

const Library& library () {
    static const Library loaded;
    return loaded;
}
} // namespace

std::expected<std::unique_ptr<SvgPicture>, std::string> SvgPicture::read (const std::span<const uint8_t> file) {
    const auto& rsvg = library ();

    if (!rsvg.complete) {
	return std::unexpected ("an SVG needs librsvg 2.52 or newer, which this system doesn't have");
    }

    Error* error = nullptr;
    void* handle = rsvg.newFromData (file.data (), file.size (), &error);

    if (handle == nullptr) {
	return std::unexpected ("the file is broken: " + rsvg.take (error));
    }

    std::unique_ptr<SvgPicture> svg (new SvgPicture (handle));

    if (rsvg.sizeInPixels (handle, &svg->m_width, &svg->m_height) == 0) {
	int hasWidth = 0, hasHeight = 0, hasBox = 0;
	Length width {}, height {};
	Rectangle box {};
	rsvg.dimensions (handle, &hasWidth, &width, &hasHeight, &height, &hasBox, &box);
	// without either, the size browsers give it
	svg->m_width = hasBox != 0 ? box.width : 300.0;
	svg->m_height = hasBox != 0 ? box.height : 150.0;
    }

    if (!std::isfinite (svg->m_width) || !std::isfinite (svg->m_height) || svg->m_width <= 0.0
	|| svg->m_height <= 0.0) {
	return std::unexpected ("the picture is empty");
    }

    return svg;
}

SvgPicture::~SvgPicture () { library ().unref (this->m_handle); }

void SvgPicture::draw (const Part& part, const std::span<uint32_t> pixels, const int width, const int height) const {
    const auto& rsvg = library ();
    void* surface = rsvg.newSurface (
	reinterpret_cast<uint8_t*> (pixels.data ()), CAIRO_FORMAT_ARGB32, width, height,
	width * static_cast<int> (sizeof (uint32_t))
    );
    void* cairo = rsvg.newCairo (surface);
    Error* error = nullptr;
    rsvg.scale (cairo, width / part.width, height / part.height);
    rsvg.translate (cairo, -part.x, -part.y);
    const Rectangle whole { .x = 0, .y = 0, .width = this->m_width, .height = this->m_height };
    const bool drawn = rsvg.render (this->m_handle, cairo, &whole, &error) != 0 && rsvg.status (cairo) == 0;
    rsvg.freeCairo (cairo);
    rsvg.freeSurface (surface);

    if (!drawn) {
	throw std::runtime_error ("it can't be drawn: " + rsvg.take (error));
    }
}
