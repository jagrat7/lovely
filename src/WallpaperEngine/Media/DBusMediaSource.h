#pragma once

#include "MediaSource.h"
#include <atomic>
#include <dbus/dbus.h>
#include <thread>

namespace WallpaperEngine::Media {
class DBusMediaSource : public MediaSource {
public:
    explicit DBusMediaSource (std::chrono::milliseconds updateInterval);
    ~DBusMediaSource () override;

    void parseMetadata (DBusMessageIter& variant);
    void parsePlaybackStatus (DBusMessageIter& variant, const char* sender);
    void parsePosition (DBusMessageIter& variant);

    void update () override;

protected:
    void performUpdate () override;
    void initialStatusFetch ();
    void detectPlayer ();

    DBusMessage* dbusMessage (
	const char* bus_name, const char* path, const char* interface, const char* method, const char* iface = nullptr,
	const char* prop = nullptr
    );

    void collectPositionReply ();
    /** Asks the current player what it plays; collectMetadataReply reads the answer */
    void requestMetadata ();
    void collectMetadataReply ();

    /** Loads the picture at an address, or drops the one on show for an empty one */
    void requestCover (const std::string& url);
    void collectCover ();

    std::optional<std::string> m_currentPlayer = std::nullopt;

    DBusConnection* m_connection = nullptr;
    DBusPendingCall* m_positionCall = nullptr;
    DBusPendingCall* m_metadataCall = nullptr;

    struct CoverLoad {
	std::shared_ptr<const Cover> cover;
	std::atomic<bool> done = false;
	/** ended first, as it writes to the two above */
	std::jthread thread;
    };
    std::unique_ptr<CoverLoad> m_coverLoad;
    std::string m_coverUrl;
    int m_errorsLogged = 0;
};
}