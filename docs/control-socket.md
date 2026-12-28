# Controlling Lovely while it runs

Other programs can talk to a running engine through a Unix socket, which is a file that
programs send messages through. This is how WallpaperX changes wallpapers.

## Turn it on

The engine only listens when you ask it to:

- `--listen` opens the socket next to a normal launch.
- `--daemon` opens it too, starts with no wallpaper, and waits to be told what to show.
  It also saves its state (below), and frees the screens while an app is fullscreen.

```
linux-wallpaperengine --screen DP-1 --daemon
```

The socket is `$XDG_RUNTIME_DIR/lwe/engine.sock`, or `/tmp/lwe-<uid>/engine.sock` when
that variable is not set. `--socket` moves it. Only programs run by your own user can
connect, at most eight at a time. A second engine won't start on a socket that is in use.

## Send a command

Each command is one line of JSON, with a number of your choice as its `id`. Any program
that can write to a Unix socket will do, such as `socat`:

```
{ printf '{"id":1,"cmd":"status"}\n'; sleep 1; } | socat - "UNIX-CONNECT:$XDG_RUNTIME_DIR/lwe/engine.sock"
{ printf '{"id":2,"cmd":"show","args":{"id":"1311951951"}}\n'; sleep 5; } | socat - "UNIX-CONNECT:$XDG_RUNTIME_DIR/lwe/engine.sock"
```

Answers are lines of JSON with the same `id`. A slow command such as `show` answers
`accepted` first and `done` when the wallpaper is up:

```
{"id":2,"ok":true,"status":"accepted"}
{"id":2,"ok":true,"result":{"path":"..."},"status":"done"}
```

A refused command answers `"ok":false` and says why in `error`.

Keep the connection open until the answer arrives, which is what the `sleep` is for. The
engine drops a program as soon as it stops sending, so a plain `printf | socat` runs the
command but shows no answer.

## Common commands

| `cmd` | `args` | What it does |
|---|---|---|
| `status` | none | Everything the engine is doing, including its `version` and settings |
| `show` | `id`, and optional settings for that wallpaper | Changes the wallpaper |
| `pause`, `resume` | none | Freezes the wallpaper, and starts it again |
| `set-volume` | `volume`, 0 to 128 | Sets the sound volume |
| `set-fps` | `fps`, 1 to 480 | Sets how many frames are drawn each second |
| `set-speed` | `speed`, 0 to 20 | Sets how fast scenes play |
| `set-fullscreen` | `behavior`: `off`, `pause` or `stop` | What to do while an app is fullscreen |
| `set-app-conditions` | `behavior` as above, and `names`, a list of programs | Pauses or stops while one of those programs runs |
| `release-outputs`, `acquire-outputs` | none | Takes the wallpaper off the screens, and puts it back (Wayland desktop only) |
| `quit` | none | Stops the engine |

`show` takes a wallpaper's id, never a path. The engine looks in
`$XDG_DATA_HOME/lwe/wallpapers`, then `~/.local/share/lwe/wallpapers`, then your Steam
Workshop folders.

All 24 commands, with every argument and limit, are in the
[fork map, chapter 8](FORK-MAP.md#3-command-api-verb--argument-vocabulary-srcwallpaperengineapicommanddispatchercpp---fork-only-file);
how they work inside is in [chapter 1](FORK-MAP.md#1-daemon-mode-and-the-command-api). The
message format is written down in
[`CommandDispatcher.h`](../src/WallpaperEngine/Api/CommandDispatcher.h).

## What it remembers

With `--daemon`, the engine saves the wallpaper and the playback settings each time one
changes, and brings them back when it starts again. No other program has to be running.
With `--listen` alone, nothing is saved. Taking the wallpaper off the screens
(`release-outputs`, or `lwe off`) is never saved.

If the last two starts each crashed within 60 seconds, the engine starts with no
wallpaper instead of crashing again. Until a wallpaper is shown:

- the `status` answer, and `lwe status --json`, has `"restore_refused": true`
- the `--playlist` timer waits
- a `show` that a program marked `"automatic": true` is held

A `show` without that mark, once it works, ends this.
