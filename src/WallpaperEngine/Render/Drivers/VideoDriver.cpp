#include "VideoDriver.h"

#include <ranges>

using namespace WallpaperEngine::Input;
using namespace WallpaperEngine::Render::Drivers;

VideoDriver::VideoDriver (WallpaperApplication& app, MouseInput& mouseInput) :
    m_app (app), m_inputContext (mouseInput) { }

WallpaperApplication& VideoDriver::getApp () const { return this->m_app; }

InputContext& VideoDriver::getInputContext () { return this->m_inputContext; }

std::set<std::string> VideoDriver::connectedOutputs () {
    return this->getOutput ().getViewports () | std::views::keys | std::ranges::to<std::set<std::string>> ();
}
