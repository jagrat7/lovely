# Building Lovely

This is for working on the engine. To use Lovely, take the ready-made
[release](installing.md).

## What you need

- CMake 3.30 or newer
- GCC 14 or newer (the code is C++26)
- the libraries the engine uses
- `ispc`, which builds the tool that compresses textures
- to work on the engine: `ninja`, and `ccache`, which keeps what was compiled so that no
  worktree compiles it again

**Arch:**

```
sudo pacman -S --needed base-devel cmake git pkgconf mesa glu glew glfw glm \
    libx11 libxext libxrandr libxi libxmu libsm libice wayland wayland-protocols dbus \
    lz4 freetype2 harfbuzz sdl2-compat ffmpeg mpv libpulse librsvg python ispc \
    ninja ccache
```

**Ubuntu 24.04:** the list is in
[`packaging/release/dependencies.sh`](../packaging/release/dependencies.sh). Run as
root, that script installs them, and puts a newer CMake in `/usr/local` because
Ubuntu's is too old. Tell CMake to use the newer compiler before you build:

```
export CC=gcc-14 CXX=g++-14
```

## Build

```
cmake --preset release
cmake --build --preset release -j$(nproc)
```

The program lands in `build/output/lovely`. The first command downloads
CEF, the browser that draws web wallpapers. It is a large download, once per build
folder. The `dev` and `sanitize` presets share one copy in `~/.cache/lovely/cef`.

To gather the files a release holds into one folder:

```
cmake --install build --prefix ~/.local/lib/lwe-engine --component lwe
```

To check your changes, see [Testing](testing.md).

## Build a release

This makes the same file as a published release, in an Ubuntu 24.04 container, and
leaves it in `dist/`:

```
bash packaging/release/docker-build.sh
```

Pushing a tag named `v<version>` publishes a release. The tag must match the `VERSION`
file. The steps are in
[`.github/workflows/release.yml`](../.github/workflows/release.yml).

## When a build is slow

A change to one file should take seconds, and so should a new worktree of something you
built before. `ccache -s` shows how much was reused.

## When a build goes wrong

- **"The generator does not match."** The build folder was made with `make`, and the presets
  now use `ninja`. Delete that folder once.

- **Videos, sounds or picture files stop working after a system update.** The engine is
  tied to the version of ffmpeg it was built with. When your distribution moves to a new
  major version (8 to 9 changes `libavcodec.so.62` to `.63`, and so on), the engine still
  starts and scenes still play, but whatever needs ffmpeg is refused with
  `Cannot load lwe-video.so`, `lwe-sound.so` or `lwe-picture.so`. An engine that has
  already loaded one of them hides this until it restarts. Run both build commands again.
  Don't skip the first one: CMake remembers the full path of some libraries, SDL2 among
  them, and the build can fail looking for a file that is gone.
- **`undefined vkCreateXlibSurfaceKHR`.** CEF ships its own cut-down `libvulkan.so.1`,
  which can get in the way of the system's when mpv uses Vulkan. The first build command
  deletes that copy, so a normal build needs nothing from you.
- **Building with `RelWithDebInfo`.** CEF ships only Release files. Make a link named
  `RelWithDebInfo` that points to `Release` inside the unpacked CEF folder.
