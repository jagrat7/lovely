# Running Lovely from the command line

`linux-wallpaperengine --help` lists every option with its values and default. This page
covers the common ones, and the rules that don't fit there.

## Show a wallpaper

A wallpaper is a Steam Workshop number, a folder, a picture or video file, or a plain color.
Name a screen, then its wallpaper:

```
linux-wallpaperengine --screen DP-1 --wallpaper 2317494988
```

Your desktop names the screens. `hyprctl monitors`, `swaymsg -t get_outputs` or, on X11,
`xrandr` lists them.

| To do this | Run |
|---|---|
| Try a wallpaper in a window | `linux-wallpaperengine 2317494988` |
| Show a photo | `linux-wallpaperengine --screen DP-1 --wallpaper ~/Pictures/photo.jpg` |
| Show a plain color | `linux-wallpaperengine --screen DP-1 --wallpaper "#1e2a3b"` |
| Show all of a picture, with black around it | add `--scaling fit --padding-color "#000000"` after the wallpaper |
| Use a different wallpaper on each screen | `linux-wallpaperengine --screen DP-1 --wallpaper 2317494988 --screen HDMI-A-1 --wallpaper 1108150151` |
| Stretch one wallpaper across two screens | `linux-wallpaperengine --span DP-1,HDMI-A-1 --wallpaper 2317494988` |
| Play a playlist saved in Wallpaper Engine | `linux-wallpaperengine --screen DP-1 --steamplaylist "My playlist"` |
| Wait for commands from another program | `linux-wallpaperengine --screen DP-1 --daemon` |
| See which settings a wallpaper has | `linux-wallpaperengine --list-properties 2317494988` |
| Print the version alone and exit | `linux-wallpaperengine --version` |

Files can be JPG, PNG, BMP, GIF, WebP, AVIF, JPEG XL, SVG or video. On a Wayland desktop a
still picture or a color is drawn without the graphics card.

`--daemon` keeps the engine running in the background of your desktop and remembers what
it showed. See [Controlling it while it runs](control-socket.md).

## Draw without a window

`--headless` draws at the `--window` size without any screen or desktop. It needs
`--screenshot`, `--frame-stream` or both, and can't be used with `--daemon`.

Save one picture and exit:

```
linux-wallpaperengine --headless --window 0x0x1280x720 --screenshot picture.png 2317494988
```

`--frame-stream <file>` keeps drawing at the `--fps` rate and writes every frame to
`<file>`. A pipe or `/dev/fd/N` works too. Each frame is a 16-byte header, then the
pixels:

- the letters `LWEF`, then the width, height and frame number, each a little-endian
  32-bit whole number
- the pixels as RGBA, top row first

The engine waits while the reader is behind, and exits when the reader goes away.
WallpaperX uses this for previews and thumbnails in its wallpaper maker.

## The `lwe` command

`install.sh` links the engine a second time as `lwe`. Under that name it answers four
commands about an engine that is already running:

| Command | What it does |
|---|---|
| `lwe status` | Prints what is on the first screen ("last shown" while the screens are off), whether the screens are on and why not, the running version, and the settings |
| `lwe off` | Takes the wallpaper off every screen, on the Wayland desktop only |
| `lwe on` | Puts it back |
| `lwe --version` | Prints the installed version |

`lwe status --json` prints the engine's full reply. Anything else is refused with exit
code 3. The engine must have been started with `--daemon` or `--listen`.

The release does not make this link. To add it:

```
ln -s ~/.local/lib/linux-wallpaperengine/linux-wallpaperengine ~/.local/bin/lwe
```

## Settings

The engine takes thirteen settings. Give each one as a launch flag, or as the
environment variable beside it; when both are set, the flag wins. A flag's value
is checked when the engine starts, and a bad value stops it with a message that
names the flag. The `status` reply's `config` block shows each setting's value
and whether it came from a flag, the environment or the default.

| Flag | Variable | Takes | Default | What it does |
|---|---|---|---|---|
| `--resclamp` | `LWE_SSFACTOR` | a number up to 4; 0 or below is no cap | 1 | Caps the size a scene is drawn at, as a multiple of your largest screen. Lower saves video memory. It never enlarges anything, and turning it off can remove blur this cap caused. |
| `--effectclamp` | `LWE_CLAMPCOMPOSITES` | a number up to 4; 0 or below is no cap | 1 | The same cap for glow, blur and the other effect layers, set on its own. |
| `--texturecache` | `LWE_TEXCOMP` | on or off | on | Uses the compressed textures built at import; off loads the originals and deletes nothing. |
| `--texturedetail` | `LWE_TEXDETAIL` | auto or full | auto | auto loads smaller textures when your screen does not need the full size; full always loads everything. |
| `--videodecode` | `LWE_HWDEC` | software or auto | auto | How video wallpapers are decoded; auto uses the graphics card when it can. |
| `--color` | `LWE_CC` | "brightness contrast saturation hue" | "1 1 1 0" | The color correction every wallpaper starts with. Brightness, contrast and saturation go from 0 to 4. The flag takes the hue in degrees, -180 to 180; the variable takes radians. |
| `--speed` | `LWE_TIMESCALE` | a number from 0 to 10 | 1 | How fast scene animation runs; 0 freezes it. |
| `--watchdog` | `LWE_DEADMAN` | whole seconds, or a whole number with s, m or h, up to 24h; 0 is off | 300 | Once a client has pinged the engine, if the engine then draws nothing and hears nothing for this long, it frees your screens (on the Wayland desktop; elsewhere it only logs). It restarts nothing. |
| `--lightdimming` | `LWE_CLASSICK` | 0.01 to 1000 | 16 | Overall brightness of the lights inside scenes; higher is dimmer. |
| `--lightfalloff` | `LWE_CLASSICEXP` | 0.5 to 6 | 2 | How quickly scene lights fade with distance. |
| `--audiogain` | `LWE_AUDIOGAIN` | 0.1 to 20 | 1 | How strongly wallpapers react to sound. |
| `--audiosmoothing` | `LWE_AUDIOSMOOTH` | 0 to 500 milliseconds, as 90 or 90ms | 90 | How smoothly the sound levels wallpapers react to change. |
| `--socket` | `LWE_SOCKET` | a path | `$XDG_RUNTIME_DIR/lwe/engine.sock`, else `/tmp/lwe-<uid>/engine.sock` | Where the engine listens for commands. |

Apart from `--watchdog`, number flags take plain decimal numbers: a sign, a
decimal point and an exponent such as 1e3 are fine, but not hex, inf or nan, and
-0 means 0.

Good to know:
- A client that starts the engine passes its own settings, so change them in
  that client. The flags are for an engine you start yourself: from a shell, a
  compositor config or your own unit.
- The variables keep their old forms: `LWE_CC` takes the hue in radians,
  `LWE_DEADMAN` plain seconds, `LWE_TIMESCALE` any speed up to 20, and
  `LWE_HWDEC` any of mpv's hardware decoding modes. `auto` is Lovely's own: VA-API or, with
  NVIDIA's driver, NVDEC.
- With `--daemon`, a saved state brings back light dimming, light falloff and
  sound strength right after launch and shows the wallpaper that was on screen,
  with its own speed and color or else these flags' values. A wallpaper on the
  command line (`--wallpaper`, alone or after `--screen` or `--span`, or
  `--steamplaylist` after `--screen`) skips the saved state. The `config` block
  shows the flags' values. Two engines started with different `--socket` paths
  still share one saved state; give each its own `XDG_STATE_HOME`.
- A `show` command that carries its own caps or texture choices keeps them for
  that wallpaper, whatever the flags say.
- A value that starts with a dash can't be given unless it is a plain number
  such as -1; write a path that starts with a dash as `./-name`.

```
linux-wallpaperengine --screen DP-1 --wallpaper 2317494988 --resclamp 0 --texturedetail full --speed 0.5 --color "1.1 1 1.2 15" --watchdog 10m
```

A wallpaper that looks soft is often the `--resclamp` limit; see
[A blurry wallpaper](troubleshooting.md#a-wallpaper-looks-blurry).

## Plainer flag names

Every flag keeps its old spelling. Sixteen also have a plainer name. Both
spellings are the same flag, so giving both for a flag that can appear only once
is refused.

| Plainer name | Old name |
|---|---|
| `--screen` | `-r`, `--screen-root` |
| `--span` | `--screen-span` |
| `--wallpaper` | `-b`, `--bg` |
| `--steamplaylist` | `--playlist` |
| `--edge` | `--clamp` |
| `--mute` | `-s`, `--silent` |
| `--no-automute` | `--noautomute` |
| `--no-audioreactive` | `--no-audio-processing` |
| `--listen` | `--api-socket` |
| `--assetsfolder` | `--assets-dir` |
| `--no-particles` | `--disable-particles` |
| `--no-mouse` | `--disable-mouse` |
| `--no-parallax` | `--disable-parallax` |
| `--property` | `--set-property` |
| `--fullscreen-active-only` | `--fullscreen-pause-only-active` |
| `--fullscreen-ignore` | `--fullscreen-pause-ignore-appid` |

## Edges

`--edge` takes extend, blank or tile, the same as the old words clamp, border
and repeat, which still work. The default is extend. It applies to the screen
named just before it; given before any screen, it sets the window and the
starting value for the screens named after it.

`--padding-color "#1e2a3b"` colors what the wallpaper leaves empty, as with
`--scaling fit`. It is placed like `--edge` and sets `--edge blank`; an `--edge` after
it wins. `--filter nearest`, placed the same way, keeps the pixels of pixel art
sharp.

## When an app is fullscreen

`--fullscreen keep`, `pause` or `stop` sets what happens while a game or app is
fullscreen: keep playing, pause, or stop and free the screens (stop frees the
screens only on the Wayland desktop and pauses elsewhere). Without it the engine
pauses, or stops with `--daemon`; `--fullscreen` wins over `--daemon` in either
order. `--no-fullscreen-pause` does the same as `keep`, unless a later
`--daemon` sets stop. `--fullscreen` and `--no-fullscreen-pause` can't be given
together. With `--daemon`, a restored state also brings back its saved
fullscreen choice. With automute on, as it is by default, an engine started with
`--listen` (or `--api-socket`) and `--fullscreen keep` (or
`--no-fullscreen-pause`) mutes the wallpaper's sound while an app is fullscreen,
as it does with `--daemon`; `--no-automute` turns this off.

## Debugging switches

The engine also has about eighty debugging switches for diagnosing problems.
They are unsupported and can change or disappear in any release.
`linux-wallpaperengine --help-debug` lists them, and `--debug switch=value` sets
one, for example `--debug audit=on`. Each name is an alias for an engine
variable, which still works.

