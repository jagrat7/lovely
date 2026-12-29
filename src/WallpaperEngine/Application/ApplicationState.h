#pragma once

#include "ApplicationContext.h"

#include <atomic>

namespace WallpaperEngine::Application {
/**
 * Represents current application state
 */
class ApplicationState {
public:
    struct {
	std::atomic<bool> keepRunning;
    } general {};
};
} // namespace WallpaperEngine::Application