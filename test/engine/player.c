/* A music player for the tests: player NAME. Each line it reads is what it plays from then on, with tabs between
   state, title, artist and cover address, such as "Playing\tSong\tSinger\tfile:///cover.png". It answers what the
   MPRIS part of the engine asks, on the bus of DBUS_SESSION_BUS_ADDRESS. After the line "hang" it answers nothing
   more, but still says what it plays from then on; after "wake" it answers again and says nothing by itself. */
#include <dbus/dbus.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>

#define PATH "/org/mpris/MediaPlayer2"
#define PLAYER "org.mpris.MediaPlayer2.Player"
#define PROPERTIES "org.freedesktop.DBus.Properties"

static char line[4096] = "Stopped\t\t\t";
static char *field[4] = { line, line, line, line };
static int hangs = 0;

static void variant (DBusMessageIter *to, int type, const char *signature, const void *value) {
    DBusMessageIter inner;
    dbus_message_iter_open_container (to, DBUS_TYPE_VARIANT, signature, &inner);
    dbus_message_iter_append_basic (&inner, type, value);
    dbus_message_iter_close_container (to, &inner);
}

static void entry (DBusMessageIter *to, const char *key, DBusMessageIter *inner) {
    dbus_message_iter_open_container (to, DBUS_TYPE_DICT_ENTRY, NULL, inner);
    dbus_message_iter_append_basic (inner, DBUS_TYPE_STRING, &key);
}

static void metadata (DBusMessageIter *to) {
    DBusMessageIter outer, dict, item, list, names;
    dbus_int64_t length = 200 * 1000000LL;
    dbus_message_iter_open_container (to, DBUS_TYPE_VARIANT, "a{sv}", &outer);
    dbus_message_iter_open_container (&outer, DBUS_TYPE_ARRAY, "{sv}", &dict);
    entry (&dict, "xesam:title", &item);
    variant (&item, DBUS_TYPE_STRING, "s", &field[1]);
    dbus_message_iter_close_container (&dict, &item);
    entry (&dict, "xesam:artist", &item);
    dbus_message_iter_open_container (&item, DBUS_TYPE_VARIANT, "as", &list);
    dbus_message_iter_open_container (&list, DBUS_TYPE_ARRAY, "s", &names);
    dbus_message_iter_append_basic (&names, DBUS_TYPE_STRING, &field[2]);
    dbus_message_iter_close_container (&list, &names);
    dbus_message_iter_close_container (&item, &list);
    dbus_message_iter_close_container (&dict, &item);
    entry (&dict, "mpris:length", &item);
    variant (&item, DBUS_TYPE_INT64, "x", &length);
    dbus_message_iter_close_container (&dict, &item);
    /* a song without a cover has no such key at all; "-" sends an empty one, as some players do */
    if (*field[3]) {
	const char *url = strcmp (field[3], "-") ? field[3] : "";
	entry (&dict, "mpris:artUrl", &item);
	variant (&item, DBUS_TYPE_STRING, "s", &url);
	dbus_message_iter_close_container (&dict, &item);
    }
    dbus_message_iter_close_container (&outer, &dict);
    dbus_message_iter_close_container (to, &outer);
}

static void announce (DBusConnection *bus) {
    DBusMessageIter args, changed, item, gone;
    const char *interface = PLAYER;
    DBusMessage *signal = dbus_message_new_signal (PATH, PROPERTIES, "PropertiesChanged");
    dbus_message_iter_init_append (signal, &args);
    dbus_message_iter_append_basic (&args, DBUS_TYPE_STRING, &interface);
    dbus_message_iter_open_container (&args, DBUS_TYPE_ARRAY, "{sv}", &changed);
    entry (&changed, "Metadata", &item);
    metadata (&item);
    dbus_message_iter_close_container (&changed, &item);
    entry (&changed, "PlaybackStatus", &item);
    variant (&item, DBUS_TYPE_STRING, "s", &field[0]);
    dbus_message_iter_close_container (&changed, &item);
    dbus_message_iter_close_container (&args, &changed);
    dbus_message_iter_open_container (&args, DBUS_TYPE_ARRAY, "s", &gone);
    dbus_message_iter_close_container (&args, &gone);
    dbus_connection_send (bus, signal, NULL);
    dbus_message_unref (signal);
    dbus_connection_flush (bus);
}

static void answer (DBusConnection *bus, DBusMessage *call) {
    const char *interface = "", *property = "";
    dbus_int64_t position = 42 * 1000000LL;
    DBusMessageIter args;
    DBusMessage *reply;
    if (hangs || !dbus_message_is_method_call (call, PROPERTIES, "Get")) return;
    dbus_message_get_args (call, NULL, DBUS_TYPE_STRING, &interface, DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID);
    reply = dbus_message_new_method_return (call);
    dbus_message_iter_init_append (reply, &args);
    if (!strcmp (property, "Metadata")) metadata (&args);
    else if (!strcmp (property, "Position")) variant (&args, DBUS_TYPE_INT64, "x", &position);
    else variant (&args, DBUS_TYPE_STRING, "s", &field[0]);
    dbus_connection_send (bus, reply, NULL);
    dbus_message_unref (reply);
}

/* 0 at the end, 1 for a song and 2 for something else */
static int next (void) {
    static char read[sizeof line];
    char *at = line;
    int i;
    if (!fgets (read, sizeof read, stdin)) return 0;
    read[strcspn (read, "\n")] = 0;
    if (!strcmp (read, "hang") || !strcmp (read, "wake")) {
	hangs = *read == 'h';
	return 2;
    }
    strcpy (line, read);
    for (i = 0; i < 4; i++) {
	field[i] = at;
	at += strcspn (at, "\t");
	if (*at) *at++ = 0;
    }
    return 1;
}

int main (int argc, char **argv) {
    char name[256];
    int fd;
    struct pollfd wait[2] = { { 0, POLLIN, 0 }, { 0, POLLIN, 0 } };
    DBusConnection *bus = dbus_bus_get_private (DBUS_BUS_SESSION, NULL);
    if (!bus || argc < 2 || !next ()) return 1;
    setvbuf (stdin, NULL, _IONBF, 0);
    snprintf (name, sizeof name, "org.mpris.MediaPlayer2.%s", argv[1]);
    if (dbus_bus_request_name (bus, name, 0, NULL) != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) return 1;
    puts ("ready");
    fflush (stdout);
    dbus_connection_get_unix_fd (bus, &fd);
    wait[1].fd = fd;
    for (;;) {
	DBusMessage *message;
	while ((message = dbus_connection_pop_message (bus))) {
	    answer (bus, message);
	    dbus_message_unref (message);
	}
	dbus_connection_flush (bus);
	poll (wait, 2, 100);
	if (wait[0].revents) {
	    const int what = next ();
	    if (!what) return 0;
	    if (what == 1) announce (bus);
	}
	if (!dbus_connection_read_write (bus, 0)) return 0;
    }
}
