# Installing and removing Lovely

Lovely's program is called `linux-wallpaperengine`, because that is the name
[WallpaperX](https://github.com/jagrat7/linux-wallpaper-engine) looks for.

## What you need

- A 64-bit Intel or AMD computer (x86-64). Nothing else is supported.
- glibc 2.39 or newer, for the ready-made release: Arch, Fedora 40 or newer,
  Ubuntu 24.04 or newer, or Debian 13. The release is built on Ubuntu 24.04.
- Wallpaper Engine, installed through Steam, for its wallpapers. Most use files that come
  with it. If yours are somewhere else, point to them with `--assetsfolder`. Your own
  pictures, videos and plain colors work without it.
- A Wayland desktop that lets programs draw the background (it must support
  `wlr-layer-shell`, as Hyprland, sway and KDE Plasma do), or X11.

## With WallpaperX

WallpaperX installs Lovely for you. Open Settings → Providers and press Install next
to Steam Wallpaper Engine, or apply a wallpaper and press Install in the dialog. It
downloads the latest release into its own folder, with no password and no package
manager. It then runs that copy ahead of any other `linux-wallpaperengine` on your
PATH, so most people never install Lovely by hand.

## From a release

Download `linux-wallpaperengine-<version>-linux-x86_64.tar.gz` from the
[latest release](https://github.com/jagrat7/lovely/releases/latest). The `.sha256`
file beside it lets you check the download:

```
sha256sum -c linux-wallpaperengine-*-linux-x86_64.tar.gz.sha256
```

Then unpack it and link it into your PATH:

```
mkdir -p ~/.local/lib/linux-wallpaperengine ~/.local/bin
tar -xzf linux-wallpaperengine-*-linux-x86_64.tar.gz -C ~/.local/lib/linux-wallpaperengine --strip-components=1
ln -s ~/.local/lib/linux-wallpaperengine/linux-wallpaperengine ~/.local/bin/linux-wallpaperengine
linux-wallpaperengine --help
```

You can unpack it anywhere. The libraries it needs are inside, apart from the
system's own graphics, audio and desktop ones, and it finds its files from wherever
it is linked.

## With install.sh (Arch-family systems)

This builds Lovely on your computer:

```
git clone https://github.com/jagrat7/lovely
cd lovely
bash install.sh
```

`install.sh` installs what it needs through pacman, builds the engine into
`~/.local/lib/lwe-engine`, and links the commands into `~/.local/bin`. It says what it
is doing at each step, and pacman asks before installing anything. The first run
downloads a few hundred megabytes, for the browser that draws web wallpapers.

On other distributions, use the release or [build it by hand](building.md).

## Removing it

**A release you unpacked** goes with its folder and link:

```
rm -rf ~/.local/lib/linux-wallpaperengine ~/.local/bin/linux-wallpaperengine
```

**The copy WallpaperX downloaded** is in
`~/.config/Linux Wallpaper Engine/backends/linux-wallpaperengine/`. Removing the app's
data removes it.

**A build from `install.sh`** is under your home folder. If you set the engine up as a
systemd user service called `lwe-engine.service`, stop it first:

```
systemctl --user disable --now lwe-engine.service
rm -f ~/.config/systemd/user/lwe-engine.service
```

Then remove the program:

```
rm -f ~/.local/bin/linux-wallpaperengine ~/.local/bin/lwe ~/.local/bin/lwe-web-service
rm -f ~/.local/bin/lwe_bc7enc
rm -rf ~/.local/lib/lwe-engine
```

The packages pacman installed are ordinary system packages and stay. Remove them with
pacman if nothing else uses them.

### Saved data

However you installed it, the engine keeps its data in these folders:

| Folder | What is in it |
|---|---|
| `~/.local/state/lwe` | The saved wallpaper and playback settings, the compressed textures, and logs |
| `~/.local/share/lwe` | What wallpapers saved for themselves, and any wallpapers you put in its `wallpapers` folder |
| `~/.config/lwe` | Settings from the old control panel; the engine itself never writes here |

Skip this if you plan to reinstall, and look in `~/.local/share/lwe/wallpapers` first
if you keep wallpapers there:

```
rm -rf ~/.config/lwe ~/.local/state/lwe ~/.local/share/lwe
```

An install from before the control panel was removed also left `~/.local/bin/lwe-ui`,
`~/.local/share/lwe-ui`, `~/.local/share/applications/lwe-ui.desktop` and
`~/.config/autostart/lwe-ui.desktop`. Delete them too.
