---
name: verify-lovely
description: Prove a change to Lovely (linux-wallpaperengine) works by running the real engine on private screens, showing it wallpapers, and looking at pictures of the result. Use after changing the engine, when asked to reproduce or check how a wallpaper, screen, transition or setting behaves, or to screenshot the engine.
---

# Verify Lovely

`tools/verify.ts` runs the real engine as WallpaperX does, a daemon driven over its control
socket, on a private headless sway. Never start the engine or send commands any other way: that
could reach the user's real screen or running engine. Every feature has a page in
[docs/features](../../../docs/features/README.md) with a check to run and what it must show.

## Build once

```
cmake --preset dev
cmake --build --preset dev -j$(nproc)
export LOVELY_ENGINE=build/dev/output/linux-wallpaperengine
```

Only `start` reads `LOVELY_ENGINE`. Follow the computer's own rules for heavy work, such as a build lock. What to install is in
[docs/building.md](../../../docs/building.md#what-you-need), plus Bun, sway, grim and jq; Xwayland
for web pages and foot for the fullscreen check. `start` warns if the source is newer than the build.

## Start, show, look

Run from the root of the repository. `tools/verify.ts help` has every command.

```
tools/verify.ts start 1920x1080@1.25 1080x1920            # screens HEADLESS-1 and HEADLESS-2
tools/verify.ts status | jq '{version, engine, memory_mb}' # is it up, and the build you mean?
tools/verify.ts show test/engine/files/photo.jpg           # a file, a wallpaper's folder, or an id
tools/verify.ts show gif '{"screens":["HEADLESS-2"],"volume":0}'
tools/verify.ts shot my-change                             # build/verify/my-change-HEADLESS-1.png, ...
tools/verify.ts send set-fit '{"zoom":1.5}'                # any command of the control socket
tools/verify.ts restart                                    # comes back on its saved state
tools/verify.ts stop
```

`start` returns when the engine answers, and `show` once it has drawn. Videos and web pages load
after that, so wait a second before `shot`. Open the pictures and look at them.

For a Workshop wallpaper, give `start` the `assets` folder of Wallpaper Engine with `--assets`, and
`show` the wallpaper's folder. Both are only read.

To compare with the engine before your change, build that in another worktree and start it from
here beside this one, with its own `LOVELY_ENGINE` and `LOVELY_VERIFY=build/verify-before`.

## Prove a change

1. Find the page for what you changed, and run its check. Look for every place in the page that
   your change can reach, not only the easiest.
2. Do what a user would do to see your change, and take a picture before and after.
3. Run the [automatic tests](../../../docs/testing.md) the page names.
4. If the feature is new or works differently now, update its page.

If something looks wrong, run `status`, then read `engine.log` and `sway.log` in
`build/verify/session`. If the engine is gone, `restart` starts it again.

## Report

- The commands you ran, and the lines of `status` that show the result.
- The pictures, with their paths, and what you saw in them.
- Memory before and after, if you could have changed it. Compare like with like: same screens,
  same wallpaper, same wait, and no second engine, which would share the libraries' part.
- What you could not check. This setup draws on the processor and plays no sound, so it says
  nothing about graphics card memory, speed on a real card, video decoding on the card, sound, or
  desktops other than sway.

## Clean up

`stop` ends the engine, its browser and its sway, and removes their temporary folder. The pictures
and `engine.log` stay in `build/verify`, which git ignores. A forgotten engine stops an hour after
its last command. Never stop an engine by name: the user's own has the same one.

Keep Workshop pictures, names and files, and paths in home folders, out of commits.
