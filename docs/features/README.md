# What Lovely can do, and how to check it

One page for each thing the engine does for its user: what it is, how a user gets to it, how
to see it work in the real engine, and which automatic tests cover it. The checks run on
private screens, with `tools/verify.ts`.

| Page | What it covers |
|---|---|
| [A wallpaper per screen](screens.md) | different wallpapers and settings, one across several screens, unplugging |
| [Pictures and colors](pictures.md) | picture files, plain colors, the color around a wallpaper, sharp pixels |
| [Fractional scaling](scaling.md) | sharp at any scale, and the pointer in the right place |
| [Transitions](transitions.md) | fade, wipe, wave and grow |
| [Scenes and settings](scenes.md) | drawing a scene, its own settings, color, zoom and speed |
| [Video](video.md) | video wallpapers and video files |
| [Web wallpapers](web.md) | pages, and the browser that comes and goes with them |
| [Pause and release](pause-and-release.md) | stopping by hand, for a fullscreen app, or for a listed program |
| [After a restart](restore.md) | what comes back, and what happens after crashes |

## Before a check

[Build the engine](../testing.md#build-and-run-the-tests), then name it once in your shell:

```
export LOVELY_ENGINE=build/dev/output/linux-wallpaperengine
```

Run each check from the root of the repository, in Bash. It starts an engine of its own and
stops it at the end. `tools/verify.ts help` lists every command, and
[the control socket guide](../control-socket.md) every setting that `show` and `send` take.
The checks also use `jq`, and `cmp`, which says nothing when two pictures are the same.

Look at the pictures, in `build/verify`. A `status` that says a wallpaper is shown is not
proof that it looks right.

## Adding a page

Keep the four headings the pages share, and run the check before you commit it. When a check
stops working, find out whether the engine or the page is wrong before you change either.
