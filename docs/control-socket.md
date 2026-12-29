# Controlling Lovely while it runs

Other programs can talk to a running engine through a Unix socket, which is a file that
programs send messages through. This is how WallpaperX changes wallpapers.

## Turn it on

The engine only listens when you ask it to:

- `--listen` opens the socket next to a normal launch.
- `--daemon` opens it too, starts with no wallpaper, and waits to be told what to show.
  It also saves its state (below), and frees the screens while an app is fullscreen.

```
linux-wallpaperengine --daemon
```

On the Wayland desktop that is for every screen that is plugged in, now or later. With
`--screen DP-1` it starts with only that one, as it always does on X11.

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

A refused command answers `"ok":false` and says why in `error`. A line longer than 1 MiB
ends the connection.

Keep the connection open until the answer arrives, which is what the `sleep` is for. The
engine drops a program as soon as it stops sending, so a plain `printf | socat` runs the
command but shows no answer.

## Screens

Each screen can have its own wallpaper, volume, speed and pause. Add `screens`, a list of
screen names, to say which ones a command is for. The others stay as they are. Without
`screens`, the command is for all of them.

The names are the ones the engine was started with (`--screen`), or `default` in a window.
A list holds 1 to 32 names. An unknown name is refused, and nothing changes. Screens joined
with `--span` can't be named, and a `show` leaves them with the wallpaper they started with.

With `--daemon` on the Wayland desktop, a `show` can also name a screen the engine doesn't
know yet, up to 64 in all. If it isn't plugged in, the answer is `done` all the same, and the
wallpaper is loaded when it is. The same goes for a known screen that is away.

There, a screen with nothing to show is left alone: before the first `show`, and after
`clear`, you see what other programs draw on it. A new wallpaper covers it with its first
picture, or after five seconds without one. A plain color is something to show.

## Show something

`show` takes exactly one of these:

| In `args` | Takes |
|---|---|
| `id` | a wallpaper's Workshop number or folder name: up to 64 letters, digits, `_` and `-` |
| `path` | the full path of a JPG, PNG, BMP, GIF, WebP, AVIF, JPEG XL, SVG or video file, or of a wallpaper's folder, the one with its `project.json` |
| `color` | a plain color, such as `"#1e2a3b"` |

An `id` is looked up in `$XDG_DATA_HOME/lwe/wallpapers`, then
`~/.local/share/lwe/wallpapers`, then your Steam Workshop folders. A file is known by what
is in it, not by its name. See-through parts of a picture show `padding_color` (black without one).

```
{"id":2,"cmd":"show","args":{"path":"/path/to/photo.avif","scaling":"fit","padding_color":"#1e2a3b"}}
{"id":3,"cmd":"show","args":{"path":"/path/to/pixel-art.png","filter":"nearest"}}
{"id":4,"cmd":"show","args":{"color":"#1e2a3b","screens":["DP-1"]}}
```

The rest is optional. Each `show` starts over: what you leave out goes back to how the
engine was started, not to what the last `show` said.

| In `args` | Takes | Without it |
|---|---|---|
| `screens` | a list of screen names | all screens |
| `scaling` | `stretch`, `fit` (all of it shows, with bars: it sets `clamp` to `border` unless you give one), `fill` (covers the screen) or `default`, the same as `fill` | `--scaling`, else `default` |
| `clamp` | what is past the wallpaper's edge: `clamp` stretches the edge out, `border` leaves it empty, `repeat` tiles | `--edge`, else `clamp` |
| `padding_color` | the color of what is left empty and behind see-through parts of a picture, as `#rrggbb`. It sets `clamp` to `border` unless you give one | `--padding-color`, else black |
| `filter` | `linear`, or `nearest` to keep pixel art sharp (no effect on SVG) | `--filter`, else `linear` |
| `fit` | `{"zoom": 1 to 2, "pan_x": -1 to 1, "pan_y": -1 to 1}` | no zoom, centered |
| `cc` | `[brightness, contrast, saturation, hue]`: the first three 0 to 4, hue in radians from -6.4 to 6.4 | `--color`, else `[1,1,1,0]` |
| `speed` | 0 to 20; 0 stands still | `--speed`, else 1 |
| `volume` | a whole number from 0 to 128 | `--volume`, else 15 |
| `mouse` | true or false: whether it follows the mouse | on, unless `--no-mouse` |
| `parallax` | true or false: whether layers shift with the mouse | on, unless `--no-parallax` |
| `particles` | true or false: whether particles are drawn | on, unless `--no-particles` |
| `audio_processing` | true or false: whether it moves to sound | on, unless `--no-audioreactive` |
| `properties` | the wallpaper's own settings, at most 1024: names up to 256 bytes long; values a number, true, false or text up to 64 KiB, which can also hold what `--set-property` takes: `"1"` or `"true"`, `"0.5 0.2 1"` | the wallpaper's own values |
| `ssfactor`, `clampcomposites` | the [size caps](command-line.md#settings) for this wallpaper, up to 4; 0 is no cap | as launched |
| `texcomp` | true or false: compressed textures | as launched |
| `texdetail` | `auto` or `full` | as launched |
| `transition` | [how it comes on](#transitions) | it just changes, for a video or a web page once it has a picture |
| `automute` | true or false: mute while another app plays sound | the last `set-automute`, else on, unless `--no-automute` |
| `fullscreen_behavior` | `off`, `pause` or `stop` while an app is fullscreen | the last `set-fullscreen`, else `--fullscreen`, else `pause` (`stop` with `--daemon`) |
| `fullscreen_pause` | the older form: true is `pause`, false is `off` | |

`automute`, `fullscreen_behavior` and `fullscreen_pause` are for every screen, so a `show`
with `screens` refuses them. A `show` on a paused screen puts up the first picture and stays
paused. `ui_id`, `automatic`, `skip_objects` and `skip_effects` are for programs and
debugging; the [fork map](FORK-MAP.md#3-command-api-verb--argument-vocabulary-srcwallpaperengineapicommanddispatchercpp---fork-only-file)
has them.

## Transitions

A `show` can bring the new wallpaper on with a `fade`, `wipe`, `wave` or `grow`, as
[awww](https://codeberg.org/LGFae/awww) does:

```
{"id":5,"cmd":"show","args":{"id":"1311951951","transition":{"type":"wipe","duration_ms":600,"angle":30}}}
```

| In `transition` | Takes | Without it |
|---|---|---|
| `type` | `none`, `fade`, `wipe`, `wave` or `grow` | it is needed |
| `duration_ms` | 0 to 60000 | 3000 |
| `angle` | degrees from -360 to 360, for `wipe` and `wave`: 0 comes in from the right, 90 from the top | 45 |
| `position` | `[x, y]`, for `grow`: where it starts, from `[0, 0]` at the top left to `[1, 1]` | `[0.5, 0.5]` |

It starts once the new wallpaper has something to show. A restart never plays one again, and
on a screen that showed nothing the wallpaper just appears.
`transition` under each screen in `status` is true while one runs.

With or without one, the old picture stays until a video or a web page has something to
show, for five seconds at most.

## Other commands

The last column says which commands take [`screens`](#screens).

| `cmd` | `args` | What it does | `screens` |
|---|---|---|---|
| `status` | none | Says [what the engine is doing](#status) | no |
| `show` | see [above](#show-something) | Changes the wallpaper | yes |
| `clear` | none | Takes the wallpaper away, which gives the screen back to what else draws there, or leaves it black in a window and on X11 | yes |
| `pause`, `resume` | none | Freezes the wallpaper, and starts it again | yes |
| `set-volume` | `volume`, 0 to 128 | Sets the sound volume | yes |
| `set-speed` | `speed`, 0 to 20 | Sets how fast it plays | yes |
| `set-fit` | at least one of `zoom` (1 to 2), `pan_x`, `pan_y` (-1 to 1); `id` to change it only where that wallpaper shows | Zooms and moves the wallpaper | yes |
| `set-mouse` | `enabled`, true or false | Whether it follows the mouse | yes |
| `set-audio` | `enabled` | Whether it moves to sound | yes |
| `set-parallax` | `enabled` | Whether layers shift with the mouse | yes |
| `set-particles` | `enabled` | Turns particles on or off; a scene loads again | yes |
| `set-automute` | `enabled` | Whether to mute while another app plays sound | no |
| `set-fps` | `fps`, 1 to 480 | Sets how many frames are drawn each second; web pages draw at most 60 | no |
| `set-fullscreen` | `behavior`: `off`, `pause` or `stop` | What to do while an app is fullscreen | no |
| `set-fullscreen-ignore` | `app_ids`, up to 128 names | Apps whose fullscreen windows don't count (Wayland only) | no |
| `set-app-conditions` | `behavior` as above, and `names`, up to 128 programs | Pauses or stops while one of those programs runs | no |
| `release-outputs`, `acquire-outputs` | none | Takes the wallpaper off the screens, and puts it back (Wayland desktop only) | no |
| `set-overlay` | at least one of `text` (up to 512 ASCII characters), `corner` (`top-left`, `top-right`, `bottom-left` or `bottom-right`), `visible` | Writes a label on the wallpaper | no |
| `ping` | none | Says the program is still there, for [`--watchdog`](command-line.md#settings) | no |
| `quit` | none | Stops the engine | no |
| `set-skip` | `ids`, up to 256 object numbers | Debugging: hides parts of a scene | yes |
| `list-objects` | none | Debugging: lists the parts of a scene | no |
| `set-instrument` | `name`, `enabled` | Debugging: turns a kind of log message on or off | no |
| `set-tuning` | `classic_k`, `classic_exp`, `audio_gain`, `audio_smooth` | Debugging: tunes lights and sound reaction | no |

All 26 commands, with every argument and limit, are also in the
[fork map, chapter 8](FORK-MAP.md#3-command-api-verb--argument-vocabulary-srcwallpaperengineapicommanddispatchercpp---fork-only-file);
how they work inside is in [chapter 1](FORK-MAP.md#1-daemon-mode-and-the-command-api). The
message format is written down in
[`CommandDispatcher.h`](../src/WallpaperEngine/Api/CommandDispatcher.h).

## Status

The `status` answer has, among other things:

- `version`, the running engine's
- `screens`: for each screen, what it shows (`id`, `path`, `color`, `title`), its settings
  (`paused`, `volume`, `speed`, `scaling`, `clamp`, `filter`, `padding_color`, `fit`, `cc`,
  `mouse`, `parallax`, `particles`, `audio_processing`), whether it is `connected`,
  `covered`, `transition`, `video_decoding`, and `web_helper`. Screens joined with `--span` are not listed.
  - `covered` is true while the engine hides what is behind it: from the first picture on
  - `web_helper` is `null` unless a web page is shown, else how its browser is, for example
    `{"state": "Connected", "deaths": 0, "last_exit": ""}`. `deaths` counts the times it ended
    by itself. After several in a short time `state` is `Cooldown`: pages stay black until it is
    tried again, half a minute later.
- `outputs`: whether the wallpaper is on the screens (`live` or `released`), and why not
  - `video_decoding` is `null` unless a video plays, else for example
    `{"using": "vaapi", "why": "auto"}`. `using` is `software` when the processor decodes it, or
    mpv's name for the graphics card's decoder. `why` is `auto`, `explicit` when a setting asked
    for it, or `fallback` when the graphics card can't.
- `graphics`: what draws, for example
  `{"using": "gpu", "why": "auto", "renderer": "Mesa Intel(R) Graphics"}`, or `null` while
  nothing needs OpenGL. `using` is `software-gl` when the processor draws, with `fallback`.
- `fps`, `automute` and `fullscreen_behavior`, which are for every screen
- `config`: each [setting](command-line.md#settings) and where it came from

Settings outside `screens`, such as `volume`, describe the first screen by name.

## What it remembers

With `--daemon`, the engine saves each screen's wallpaper and playback settings each time
one changes, and brings them back when it starts again. No other program has to be running.
With `--listen` alone, nothing is saved. Taking the wallpaper off the screens
(`release-outputs`, or `lwe off`) is never saved.

If the last two starts each crashed within 60 seconds, the engine starts with no
wallpaper instead of crashing again. Until a wallpaper is shown:

- the `status` answer, and `lwe status --json`, has `"restore_refused": true`
- a `show` that a program marked `"automatic": true` is held

A `show` without that mark, once it works, ends this.
