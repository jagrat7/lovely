# Troubleshooting

Start the engine from a terminal to see its messages. They are also kept in
`~/.local/state/lwe/logs/engine/engine.log`. If you run it as a systemd user
service called `lwe-engine.service`, they are in
`journalctl --user -u lwe-engine.service`.

## A wallpaper looks blurry

Two limits cap the size scenes are drawn at: `--resclamp` limits the whole scene, and
`--effectclamp` its glow and blur layers. Each value is a share of your screen's
resolution. 1.0, the default, is 100%, and 2.0 is 200%. Values below 1 save video memory
but lose quality quickly. 0 turns the limit off, and the scene is drawn at its own full
size. Both accept values up to 4.

A scene made for a bigger screen can look soft under the default limit. To turn both
limits off, start the engine with `--resclamp 0 --effectclamp 0`, or set
`LWE_SSFACTOR=0` and `LWE_CLAMPCOMPOSITES=0` in its environment. A `show` command can
also carry its own `ssfactor` and `clampcomposites` for one wallpaper.

Pixel art that looks smeared is something else: it is enlarged with blending. Use
`--filter nearest`, or `"filter": "nearest"` in a `show` command.

## The program no longer starts after a system update

If you built it yourself, [build it again](building.md#when-a-build-goes-wrong).

## A video stutters, has wrong colors or uses a lot of processor

Lovely lets the graphics card decode videos. If that goes wrong on yours, start the engine with
`--videodecode software`.

If the processor does all the work, look at `video_decoding` in the answer to
[`status`](control-socket.md#status). `fallback` means that the graphics card can't decode this
kind of video, or that its video driver is not installed. That is a package of its own on most
systems: `intel-media-driver` for Intel and `mesa` for AMD on Arch Linux.

## Web wallpapers are slow

On a computer with no usable graphics card, web wallpapers are drawn by the processor
instead. They still run, but slowly. This is a fallback, not a supported setup.

## The wallpaper disappears on KDE Plasma

The Peek at Desktop shortcut (Meta+D by default) hides the wallpaper along with the
windows, because the wallpaper is a surface on the desktop layer. Press it again to bring
the wallpaper back.

## A wallpaper is missing

At startup the engine skips a wallpaper folder whose `project.json` it can't use: not a
regular file, larger than 4 MiB, unreadable, or not valid JSON. It starts with the rest,
and prints one line naming the folder and the reason.

## "Dependency cycle among scene objects"

Some objects in the scene depend on each other in a loop. The scene still loads, and the
message names the objects.
