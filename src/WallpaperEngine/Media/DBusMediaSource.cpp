#include "DBusMediaSource.h"

#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Media;

// bound on the synchronous startup calls. the running poll never waits
constexpr int REPLY_TIMEOUT_MS = 1000;
constexpr int ERROR_LOG_LIMIT = 3;
/** A player that answers nothing for this long hangs. Measured here, as libdbus only times out with a main loop */
constexpr std::chrono::seconds HANGS_AFTER { 5 };

static void drop (DBusPendingCall*& call) {
    if (call != nullptr) {
	dbus_pending_call_cancel (call);
	dbus_pending_call_unref (call);
	call = nullptr;
    }
}

/** MPRIS counts in microseconds, Wallpaper Engine's scripts in whole seconds */
static double wholeSeconds (DBusMessageIter& value) {
    int64_t microseconds = 0;

    if (const int type = dbus_message_iter_get_arg_type (&value); type == DBUS_TYPE_INT64 || type == DBUS_TYPE_UINT64) {
	dbus_message_iter_get_basic (&value, &microseconds);
    }

    return static_cast<double> (microseconds / 1'000'000);
}

DBusHandlerResult dbus_message_filter (DBusConnection* connection, DBusMessage* message, void* user_data) {
    const auto mediaSource = static_cast<DBusMediaSource*> (user_data);

    if (!dbus_message_is_signal (message, "org.freedesktop.DBus.Properties", "PropertiesChanged")) {
	return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    const char* interface = nullptr;
    DBusMessageIter iter;

    dbus_message_iter_init (message, &iter);
    dbus_message_iter_get_basic (&iter, &interface);

    std::string iface = interface ?: "";

    if (iface != "org.mpris.MediaPlayer2.Player") {
	return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    DBusMessageIter changed;

    dbus_message_iter_next (&iter);
    dbus_message_iter_recurse (&iter, &changed);

    while (dbus_message_iter_get_arg_type (&changed) == DBUS_TYPE_DICT_ENTRY) {
	DBusMessageIter entry;
	dbus_message_iter_recurse (&changed, &entry);

	const char* key = nullptr;
	dbus_message_iter_get_basic (&entry, &key);

	std::string keyStr = key ?: "";

	DBusMessageIter value;
	dbus_message_iter_next (&entry);
	dbus_message_iter_recurse (&entry, &value);

	if (keyStr == "Metadata") {
	    mediaSource->parseMetadata (value);
	} else if (keyStr == "PlaybackStatus") {
	    mediaSource->parsePlaybackStatus (value, dbus_message_get_sender (message));
	}

	dbus_message_iter_next (&changed);
    }

    return DBUS_HANDLER_RESULT_HANDLED;
}

DBusMediaSource::DBusMediaSource (std::chrono::milliseconds updateInterval) : MediaSource (updateInterval) {
    DBusError err;

    dbus_error_init (&err);

    this->m_connection = dbus_bus_get (DBUS_BUS_SESSION, &err);

    // Without a session bus (a service, a container, a test) wallpapers still play, with no media info
    if (!this->m_connection) {
	sLog.error ("Could not connect to DBus, so wallpapers get no media info: ", err.message);
	dbus_error_free (&err);
	return;
    }

    dbus_connection_add_filter (this->m_connection, dbus_message_filter, this, nullptr);

    dbus_bus_add_match (
	this->m_connection, "type='signal',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
	nullptr
    );

    dbus_connection_flush (this->m_connection);

    this->detectPlayer ();
    this->initialStatusFetch ();
}

DBusMediaSource::~DBusMediaSource () {
    if (this->m_connection == nullptr) {
	return;
    }

    drop (this->m_positionCall);
    drop (this->m_metadataCall);
    dbus_connection_remove_filter (this->m_connection, dbus_message_filter, this);

    dbus_connection_unref (this->m_connection);
}

void DBusMediaSource::parseMetadata (DBusMessageIter& variant) {
    DBusMessageIter dict;
    dbus_message_iter_recurse (&variant, &dict);

    // a player always sends everything it knows, so what it leaves out this song doesn't have
    std::string title, artist, album, artUrl;
    double duration = 0.0;
    const auto text = [] (DBusMessageIter& value) -> std::string {
	const char* read = nullptr;
	if (dbus_message_iter_get_arg_type (&value) == DBUS_TYPE_STRING) {
	    dbus_message_iter_get_basic (&value, &read);
	}
	return read ?: "";
    };

    while (dbus_message_iter_get_arg_type (&dict) == DBUS_TYPE_DICT_ENTRY) {
	DBusMessageIter entry;
	dbus_message_iter_recurse (&dict, &entry);

	const std::string key = text (entry);

	DBusMessageIter value;
	dbus_message_iter_next (&entry);
	dbus_message_iter_recurse (&entry, &value);

	if (key == "xesam:title") {
	    title = text (value);
	} else if (key == "xesam:artist" && dbus_message_iter_get_arg_type (&value) == DBUS_TYPE_ARRAY) {
	    DBusMessageIter first;
	    dbus_message_iter_recurse (&value, &first);
	    artist = text (first);
	} else if (key == "xesam:album") {
	    album = text (value);
	} else if (key == "mpris:artUrl") {
	    artUrl = text (value);
	} else if (key == "mpris:length") {
	    duration = wholeSeconds (value);
	}

	dbus_message_iter_next (&dict);
    }

    auto& info = this->m_mediaInfo;
    const bool changed
	= info.title != title || info.artist != artist || info.album != album || info.duration != duration;
    info.title = title;
    info.artist = artist;
    info.album = album;
    info.duration = duration;

    sLog.debug ("Player metadata received: title=", title, ",artist=", artist, ",album=", album, ",url=", artUrl);

    if (changed) {
	this->fireMetadataListeners ();
    }

    this->requestCover (artUrl);
}

void DBusMediaSource::requestCover (const std::string& url) {
    if (url == this->m_coverUrl) {
	return;
    }

    this->m_coverUrl = url;

    // a download ends early, a picture that is being decoded only when it is done
    if (this->m_coverLoad != nullptr) {
	this->m_coverLoad->thread.request_stop ();
    }

    if (url.empty ()) {
	if (this->m_mediaInfo.cover != nullptr) {
	    this->m_mediaInfo.cover = nullptr;
	    this->fireAlbumArtListeners ();
	}
	return;
    }

    // the last one stays until this one is there
    if (this->m_coverLoad == nullptr) {
	this->loadWantedCover ();
    }
}

void DBusMediaSource::loadWantedCover () {
    this->m_coverLoad = std::make_unique<CoverLoad> ();
    this->m_coverLoad->thread
	= std::jthread ([load = this->m_coverLoad.get (), url = this->m_coverUrl] (const std::stop_token& stop) {
	      load->cover = loadCover (url, stop);
	      load->done = true;
	  });
}

void DBusMediaSource::collectCover () {
    if (this->m_coverLoad == nullptr || !this->m_coverLoad->done) {
	return;
    }

    const auto load = std::move (this->m_coverLoad);
    const bool outdated = load->thread.get_stop_token ().stop_requested ();
    load->thread.join ();

    if (outdated) {
	if (!this->m_coverUrl.empty ()) {
	    this->loadWantedCover ();
	}
	return;
    }

    if (load->cover != this->m_mediaInfo.cover) {
	this->m_mediaInfo.cover = load->cover;
	this->fireAlbumArtListeners ();
    }
}

void DBusMediaSource::forgetSong () {
    auto& info = this->m_mediaInfo;

    if (info.playbackState != PlaybackState::Stopped || !info.title.empty ()) {
	info = { .playbackState = PlaybackState::Stopped, .cover = std::move (info.cover) };
	this->fireMetadataListeners ();
    }

    this->requestCover ("");
}

void DBusMediaSource::parsePlaybackStatus (DBusMessageIter& variant, const char* sender) {
    const char* status = nullptr;
    dbus_message_iter_get_basic (&variant, &status);
    std::string statusStr = status ?: "";
    PlaybackState newState = this->m_mediaInfo.playbackState;

    if (sender != nullptr
	&& ((statusStr == "Playing" && this->m_currentPlayer != sender) || (this->m_hangs && statusStr != "Stopped"))) {
	this->m_currentPlayer = sender;
	this->m_hangs = false;
	this->m_unansweredSince.reset ();
	// the last player can still owe an answer
	drop (this->m_positionCall);
	this->requestMetadata ();
    }

    if (statusStr == "Playing") {
	newState = PlaybackState::Playing;
    } else if (statusStr == "Paused") {
	newState = PlaybackState::Paused;
    } else {
	newState = PlaybackState::Stopped;
    }

    if (newState != this->m_mediaInfo.playbackState) {
	this->m_mediaInfo.playbackState = newState;
	this->fireMetadataListeners ();
    }
}

void DBusMediaSource::parsePosition (DBusMessageIter& variant) {
    const double position = wholeSeconds (variant);

    if (this->m_mediaInfo.position != position) {
	this->m_mediaInfo.position = position;
	this->fireMetadataListeners ();
    }
}

void DBusMediaSource::update () {
    this->MediaSource::update ();

    if (this->m_connection == nullptr) {
	return;
    }

    // drain any dbus events
    dbus_connection_read_write (this->m_connection, 0);

    while (dbus_connection_dispatch (this->m_connection) == DBUS_DISPATCH_DATA_REMAINS)
	;

    this->collectPositionReply ();
    this->forgetHangingPlayer ();
    this->collectMetadataReply ();
    this->collectCover ();
}

DBusMessage* DBusMediaSource::dbusMessage (
    const char* bus_name, const char* path, const char* interface, const char* method, const char* iface,
    const char* prop
) {
    if (this->m_connection == nullptr) {
	return nullptr;
    }

    DBusError err;
    dbus_error_init (&err);

    DBusMessage* msg = dbus_message_new_method_call (bus_name, path, interface, method);
    Data::Utils::ScopeGuard guard ([msg] { dbus_message_unref (msg); });

    if (iface != nullptr && prop != nullptr) {
	dbus_message_append_args (msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    }

    DBusMessage* reply = dbus_connection_send_with_reply_and_block (m_connection, msg, REPLY_TIMEOUT_MS, &err);

    if (reply == nullptr) {
	sLog.error ("DBus error: ", err.message, " (", err.name, ")");
	return nullptr;
    }

    return reply;
}

void DBusMediaSource::detectPlayer () {
    DBusMessage* reply
	= this->dbusMessage ("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames");

    if (reply == nullptr) {
	return;
    }

    Data::Utils::ScopeGuard guard ([reply] { dbus_message_unref (reply); });
    std::vector<std::string> players;
    DBusMessageIter iter;
    dbus_message_iter_init (reply, &iter);

    if (dbus_message_iter_get_arg_type (&iter) != DBUS_TYPE_ARRAY) {
	return;
    }

    DBusMessageIter array;
    dbus_message_iter_recurse (&iter, &array);

    while (dbus_message_iter_get_arg_type (&array) != DBUS_TYPE_INVALID) {
	char* name;
	dbus_message_iter_get_basic (&array, &name);

	std::string service = name;

	if (service.starts_with ("org.mpris.MediaPlayer2.")) {
	    players.push_back (service);
	}

	dbus_message_iter_next (&array);
    }

    if (players.empty ()) {
	return;
    }

    // one that plays, or else one that is paused, whose song and cover are still what is on
    for (const auto& player : players) {
	DBusMessage* status = this->dbusMessage (
	    player.c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get",
	    "org.mpris.MediaPlayer2.Player", "PlaybackStatus"
	);

	if (status == nullptr) {
	    continue;
	}

	Data::Utils::ScopeGuard guard2 ([status] { dbus_message_unref (status); });

	DBusMessageIter outer;
	DBusMessageIter variant;

	if (!dbus_message_iter_init (status, &outer) || dbus_message_iter_get_arg_type (&outer) != DBUS_TYPE_VARIANT) {
	    continue;
	}

	dbus_message_iter_recurse (&outer, &variant);
	const char* text = "";

	if (dbus_message_iter_get_arg_type (&variant) == DBUS_TYPE_STRING) {
	    dbus_message_iter_get_basic (&variant, &text);
	}

	const std::string state = text;

	if (state == "Playing" || (state == "Paused" && !this->m_currentPlayer.has_value ())) {
	    this->m_currentPlayer = player;
	    this->m_mediaInfo.playbackState = state == "Playing" ? PlaybackState::Playing : PlaybackState::Paused;
	}

	if (state == "Playing") {
	    break;
	}
    }
}

void DBusMediaSource::initialStatusFetch () {
    if (this->m_currentPlayer.has_value () == false) {
	return;
    }

    DBusMessage* reply = this->dbusMessage (
	this->m_currentPlayer.value ().c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get",
	"org.mpris.MediaPlayer2.Player", "Metadata"
    );

    if (reply == nullptr) {
	return;
    }

    Data::Utils::ScopeGuard guard ([reply] { dbus_message_unref (reply); });
    DBusMessageIter outer;
    dbus_message_iter_init (reply, &outer);

    DBusMessageIter variant;
    dbus_message_iter_recurse (&outer, &variant);

    this->parseMetadata (variant);
}

void DBusMediaSource::performUpdate () {
    // nothing to do if no player is detected, or the last question is still out
    if (!this->m_currentPlayer.has_value () || this->m_positionCall != nullptr) {
	return;
    }

    const char* iface = "org.mpris.MediaPlayer2.Player";
    // one that hung may play something else by the time it answers
    const char* prop = this->m_hangs ? "PlaybackStatus" : "Position";

    DBusMessage* msg = dbus_message_new_method_call (
	this->m_currentPlayer.value ().c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get"
    );
    Data::Utils::ScopeGuard guard ([msg] { dbus_message_unref (msg); });

    dbus_message_append_args (msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);

    if (!dbus_connection_send_with_reply (this->m_connection, msg, &this->m_positionCall, REPLY_TIMEOUT_MS)) {
	this->m_positionCall = nullptr;
    }

    if (!this->m_unansweredSince.has_value ()) {
	this->m_unansweredSince = std::chrono::steady_clock::now ();
    }
}

void DBusMediaSource::forgetHangingPlayer () {
    if (!this->m_unansweredSince.has_value ()
	|| std::chrono::steady_clock::now () - *this->m_unansweredSince < HANGS_AFTER) {
	return;
    }

    // it may have lost the question, so it gets another one
    drop (this->m_positionCall);
    this->m_unansweredSince.reset ();

    if (!this->m_hangs) {
	sLog.out ("The music player ", this->m_currentPlayer.value (), " does not answer any more");
	this->m_hangs = true;
	this->forgetSong ();
    }
}

void DBusMediaSource::requestMetadata () {
    drop (this->m_metadataCall);

    const char* iface = "org.mpris.MediaPlayer2.Player";
    const char* prop = "Metadata";
    DBusMessage* msg = dbus_message_new_method_call (
	this->m_currentPlayer->c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get"
    );
    Data::Utils::ScopeGuard guard ([msg] { dbus_message_unref (msg); });
    dbus_message_append_args (msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);

    if (!dbus_connection_send_with_reply (this->m_connection, msg, &this->m_metadataCall, REPLY_TIMEOUT_MS)) {
	this->m_metadataCall = nullptr;
    }
}

void DBusMediaSource::collectMetadataReply () {
    if (this->m_metadataCall == nullptr || !dbus_pending_call_get_completed (this->m_metadataCall)) {
	return;
    }

    DBusMessage* reply = dbus_pending_call_steal_reply (this->m_metadataCall);
    dbus_pending_call_unref (this->m_metadataCall);
    this->m_metadataCall = nullptr;

    if (reply == nullptr) {
	return;
    }

    Data::Utils::ScopeGuard guard ([reply] { dbus_message_unref (reply); });
    DBusMessageIter outer;

    if (dbus_message_get_type (reply) != DBUS_MESSAGE_TYPE_ERROR && dbus_message_iter_init (reply, &outer)
	&& dbus_message_iter_get_arg_type (&outer) == DBUS_TYPE_VARIANT) {
	DBusMessageIter variant;
	dbus_message_iter_recurse (&outer, &variant);
	this->parseMetadata (variant);
    }
}

void DBusMediaSource::collectPositionReply () {
    if (this->m_positionCall == nullptr || !dbus_pending_call_get_completed (this->m_positionCall)) {
	return;
    }

    DBusMessage* reply = dbus_pending_call_steal_reply (this->m_positionCall);
    dbus_pending_call_unref (this->m_positionCall);
    this->m_positionCall = nullptr;

    if (reply == nullptr) {
	return;
    }

    Data::Utils::ScopeGuard guard ([reply] { dbus_message_unref (reply); });

    if (dbus_message_get_type (reply) == DBUS_MESSAGE_TYPE_ERROR) {
	const char* name = dbus_message_get_error_name (reply);
	const std::string error = name ?: "";

	if (this->m_errorsLogged < ERROR_LOG_LIMIT) {
	    this->m_errorsLogged++;
	    sLog.error ("DBus error: ", error, " from player ", this->m_currentPlayer.value ());
	}

	// a slow player keeps its slot. one that is gone is forgotten until a player
	// announces itself again through PropertiesChanged
	if (error != DBUS_ERROR_NO_REPLY) {
	    this->m_currentPlayer.reset ();
	    this->m_hangs = false;
	    this->m_unansweredSince.reset ();
	    this->forgetSong ();
	}

	return;
    }

    this->m_errorsLogged = 0;
    this->m_unansweredSince.reset ();

    DBusMessageIter outer;

    if (!dbus_message_iter_init (reply, &outer) || dbus_message_iter_get_arg_type (&outer) != DBUS_TYPE_VARIANT) {
	return;
    }

    DBusMessageIter variant;
    dbus_message_iter_recurse (&outer, &variant);

    // what performUpdate asks one that hung
    if (this->m_hangs && dbus_message_iter_get_arg_type (&variant) == DBUS_TYPE_STRING) {
	this->m_hangs = false;
	this->parsePlaybackStatus (variant, nullptr);
	this->requestMetadata ();
	return;
    }

    if (dbus_message_iter_get_arg_type (&variant) != DBUS_TYPE_INT64) {
	return;
    }

    this->parsePosition (variant);
}
