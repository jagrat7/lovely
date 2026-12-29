<p align="center">
  <img src="docs/images/mascot.svg" width="220" alt="Rover, the Lovely mascot: a floppy-eared blue puppy with a starry night coat, carrying the crescent moon in its mouth.">
</p>

<h1 align="center">Lovely</h1>

<p align="center">One program for every wallpaper on your Linux desktop.</p>

Lovely shows pictures, GIFs, videos, plain colors and web pages, and plays Wallpaper
Engine's animated scenes. It takes the place of awww and swaybg, so you don't need a
different program for each kind.

It is the part of [WallpaperX](https://github.com/jagrat7/linux-wallpaper-engine) that
draws the wallpapers. You can also run it on its own.

It grew out of [linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine), the
original engine, and its pictures and transitions are modeled on
[awww](https://codeberg.org/LGFae/awww). See [Credits](#credits).

## What it can do

- **Scenes.** Layers, effects, particles, 3D models, text and scripts, drawn as close to
  Windows as we can get. It is not finished, but most scenes come remarkably close.
- **Web pages.** Wallpapers made as web pages, in a separate program that only runs when
  one is showing.
- **Pictures and videos.** Plays Wallpaper Engine's video wallpapers, and shows your own
  photos, GIFs and videos, including AVIF, JPEG XL and SVG files. A still picture needs no
  graphics card on a Wayland desktop.
- **Plain colors.** A color as the wallpaper, or around a picture that doesn't fill the screen.
- **A wallpaper per screen.** Each with its own volume, speed and pause.
- **Sound.** Wallpapers can play sound and move to your music.
- **Light on your computer.** It pauses or steps aside while a game or app is fullscreen,
  and uses about half the video memory of the original project on typical scenes.
- **Transitions.** A new wallpaper can fade, wipe, wave or grow over the old one, whatever
  kind the two are.
- **Control from other programs.** Change the wallpaper and its settings while it runs.

## Install

If you use WallpaperX, press Install when it asks. There is nothing else to do.

To install it yourself, download `linux-wallpaperengine-<version>-linux-x86_64.tar.gz`
from the [latest release](https://github.com/jagrat7/lovely/releases/latest). The program
is called `linux-wallpaperengine`, because WallpaperX looks for that name.

```
mkdir -p ~/.local/lib/linux-wallpaperengine ~/.local/bin
tar -xzf linux-wallpaperengine-*-linux-x86_64.tar.gz -C ~/.local/lib/linux-wallpaperengine --strip-components=1
ln -s ~/.local/lib/linux-wallpaperengine/linux-wallpaperengine ~/.local/bin/linux-wallpaperengine
```

You need a 64-bit Intel or AMD computer, glibc 2.39 or newer (Arch, Fedora 40, Ubuntu
24.04, Debian 13, or later), and Wallpaper Engine installed through Steam.

On Arch-family systems, `bash install.sh` builds and installs it from this repository
instead. [More about installing and removing](docs/installing.md).

## Run it

Name a screen and a wallpaper, by its Steam Workshop number or its folder:

```
linux-wallpaperengine --screen DP-1 --wallpaper 2317494988
```

A photo works the same way:

```
linux-wallpaperengine --screen DP-1 --wallpaper ~/Pictures/photo.jpg
```

Leave out the screen to try it in a window. `linux-wallpaperengine --help` lists every
option, and [the command line guide](docs/command-line.md) explains them.

## Control it while it runs

Start it with `--daemon`, and it waits for commands:

```
linux-wallpaperengine --daemon
```

Then, from another terminal, tell it what to show:

```
{ printf '{"id":1,"cmd":"show","args":{"id":"2317494988"}}\n'; sleep 5; } | socat - "UNIX-CONNECT:$XDG_RUNTIME_DIR/lwe/engine.sock"
```

[All about the control socket](docs/control-socket.md).

## Build and test

You need CMake 3.30, GCC 14 and [a few libraries](docs/building.md#what-you-need).

```
cmake --preset release
cmake --build --preset release -j$(nproc)
```

To run the unit tests:

```
cmake --preset dev && cmake --build --preset dev -j$(nproc)
ctest --preset dev
```

More in [Building](docs/building.md) and [Testing](docs/testing.md).

## Learn more

[Documentation](docs/README.md) ·
[Troubleshooting](docs/troubleshooting.md) ·
[How it differs from upstream](docs/differences-from-upstream.md) ·
[Architecture](docs/ARCHITECTURE.md)

## Credits

- [Almamu](https://github.com/Almamu/linux-wallpaperengine) and the linux-wallpaperengine
  contributors. Lovely is a fork that stands entirely on their engine. It is a thank-you
  to that work, not a replacement for it.
- [portghost-dev](https://github.com/portghost-dev/linux-wallpaperengine), whose extended
  fork Lovely is built on.
- [LGFae](https://codeberg.org/LGFae/awww) and the awww contributors. Lovely's still pictures
  and transitions follow theirs: the same kinds, timing and defaults.
- [ian-vinson](https://github.com/ian-vinson) and [Haberno](https://github.com/Haberno),
  for [fixes and ideas](docs/differences-from-upstream.md#credits) from their own forks.

## License

GPLv3, the same as upstream. See [LICENSE](LICENSE).
