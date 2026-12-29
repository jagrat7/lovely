# How Lovely differs from upstream

Lovely is a fork of a fork:

1. [Almamu/linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine) is the
   original, called "upstream" here.
2. [portghost-dev/linux-wallpaperengine](https://github.com/portghost-dev/linux-wallpaperengine)
   extended it heavily.
3. Lovely builds on that, and adds what WallpaperX and its wallpaper maker need.

## Goals

- Draw scene wallpapers the way they look on Windows.
- Use little enough of the computer to leave running all day.
- Give the community code and ideas it can take, change and use in open-source projects.

How close a wallpaper looks was checked against the real Windows program, one wallpaper
at a time, over several months. It is not finished, but most scenes come remarkably close.

portghost-dev's work was built and tested on CachyOS with Hyprland, a 5000 series NVIDIA
graphics card and a 9000 series AMD processor. It was checked briefly on KDE Plasma in a
virtual machine, and on AMD's built-in graphics.

This project has used AI to help with matching Windows, changes to the engine's design,
and documentation.

[The fork map](FORK-MAP.md) lists each change with where it is in the code, and
[the architecture guide](ARCHITECTURE.md) explains why the design is the way it is.

## What Lovely adds

- **More than Wallpaper Engine's wallpapers.** Your own pictures and plain colors,
  [transitions](control-socket.md#transitions) between wallpapers, and a different
  [wallpaper on each screen](control-socket.md#screens) that can change while it runs.
- **Drawing without a window.** `--headless`, with `--screenshot` for one picture or
  `--frame-stream` for every frame. See
  [Draw without a window](command-line.md#draw-without-a-window).
- **Scene options as Wallpaper Engine 2.8.52 draws them.** Camera shake
  (`camerashake`, `camerashakespeed`, `camerashakeamplitude`,
  `camerashakeroughness`), the `fov` and `perspectiveoverridefov` defaults and
  their clamping, and `zoom`.
- **Effects.** Effect render targets honour `width`, `height`, `fit`, `format` and
  `"uvs": "repeat"`; the effect matrices (`g_EffectModelMatrix`,
  `g_EffectTextureProjectionMatrix`) follow the layer's transform and rotation;
  effect conditions, functions and animated constants are evaluated; and the
  shader translation keeps names and formats Wallpaper Engine's HLSL relies on.
  Captions and particles are placed from the canvas size, not the zoomed view.
- **What Wallpaper Engine 2.9 added.** Layers that follow or bend along a path, particles
  along one, state machines and blends on 3D models, camera layers with their own paths,
  and the material blend modes. A 3D scene has soft shadows, fog, light in the air and
  sprites.
- **The scene API of Wallpaper Engine 2.9.74** for scripts: making, moving and removing
  layers, their timelines and animation layers, effect values, cameras and `engine.animate`.
- **A user's own files.** Pictures, videos and folders picked in a wallpaper's settings, and
  shortcuts a click opens. A page can read only what was picked.
- **Puppets.** Bones are resolved by name, model files are parsed with bounds
  checks so every animation clip loads, and animation layers blend as authored:
  additive and override layers, with their weights.
- **No playlists in the engine.** The client decides what to show and when, so
  the lane system (rotation, schedules, timed advance) and the `lwe-ui` control
  panel are gone, and so are upstream's `--playlist` and `--steamplaylist`.
- **Releases.** Each `v<version>` tag publishes a ready-to-run x86_64 build,
  `lovely-<version>-linux-x86_64.tar.gz`, with its libraries
  bundled and a `.sha256` beside it. See [Installing](installing.md).

## What portghost-dev changed from upstream

### Rendering
- Camera and projection work: orthographic and perspective cameras, parallax, zoom,
  and script-driven view changes now behave much closer to the Windows renderer.
- Particles: playback-rate dilation, start times, event-driven children
  (spawn/death/follow), animated-texture cycle behavior,
  instance overrides, and count-override semantics.
- Puppet skeletal animation for rigged scene objects.
- Scene lighting: light objects, a from-scratch reimplementation of the generated
  lighting shader module, corrected light-direction conventions, and mesh
  winding/chirality fixes. 3D model objects render.
- An HDR bloom ladder (RGBA16F), used when a scene's bloom calls for it.
- Script engine: the module subsystem works, scripts tick values renderers actually
  read, object angles use the documented units, and an audio-response API is
  available to scripts.
- Per-object sound volume applies as playback gain.
- Text objects: placement, point sizing, and width-limit truncation.

Parity is judged wallpaper by wallpaper against the Windows client; plenty of scenes
now look right, and the ones that do not are how the work continues.

### Performance and VRAM
- Roughly half the VRAM of upstream on typical scenes, and on some scenes
  considerably more than half saved. The pieces: ingest-time BC7/BC4/BC5 texture
  compression (visually gated before it was made the default), FBO pooling for layer
  composites, a mip-residency texture pipeline so VRAM tracks what is actually on
  screen, and per-scene fixes found by measuring against the Windows client's
  footprint.

### Architecture
- Two-service design: the wallpaper engine proper and a separate web-content
  service. Chromium (CEF) is spawned only when a web wallpaper is actually in use
  and torn down to zero when it is not.
- A daemon mode with a Unix-socket command API: switch wallpapers, query status,
  pause, and change settings live without restarting anything. Choosing what to
  show and when is the client's job; the engine has no playlists or timers for it.
- With `--daemon`, the engine saves the wallpaper on screen and the playback settings,
  and brings them back when it restarts, so no other program has to look after it. It
  starts empty after two quick crashes. See
  [What it remembers](control-socket.md#what-it-remembers).
- Live property reload, a fullscreen-app policy handled by the engine itself
  (keep playing, pause, or free the outputs until the fullscreen window closes;
  stop frees the outputs only on the Wayland desktop and pauses elsewhere), and a
  running-apps rule: while a listed process is up, for example a local LLM that
  needs the VRAM, the engine pauses or, on the Wayland desktop, stands down on its
  own and comes back when the process exits. A stood-down engine is
  honest about it: VRAM is freed and resident memory drops to roughly 60 MB
  until the outputs come back.
- Console output from a misbehaving wallpaper is rate-limited so it cannot
  drown the engine's own logs.
- Hardened parsers for the binary formats a wallpaper package can carry, and hard
  caps on what a client of the command socket can do.
- Web wallpapers can read only their own folder and the Wallpaper Engine assets,
  never other files on your disk.


## Credits

Fixes and ideas were adopted from the forks by
[ian-vinson](https://github.com/ian-vinson) and [Haberno](https://github.com/Haberno):
CEF startup fixes, live property reload, audio device handling, config parsing, how
packages are looked up, and parts of the shadow and tube-light work that extended this
fork's existing lighting. Their work is credited here rather than in the source.
