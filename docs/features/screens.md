# A wallpaper per screen

Each screen can have its own wallpaper, volume, speed and pause, and changing one leaves the
others playing. One wallpaper can also stretch across several screens.

## Sub-features

| What | Automatic test |
|---|---|
| Changing, pausing or clearing one screen leaves the others alone | `screens.integration.test.ts`, `engine.tear.ts` |
| Screens that show the same wallpaper share it | `screens.integration.test.ts` |
| A screen with nothing to show is left to other programs, and never black in between | `screens.integration.test.ts` |
| A daemon without `--screen` takes every screen, and a `show` can name one that comes later | `screens.integration.test.ts` |
| A screen that was unplugged gets its wallpaper back | `screens.integration.test.ts`, `engine.tear.ts` |
| One that returns or changes size while paused gets the picture the pause kept, drawn once | `screens.integration.test.ts` |
| One wallpaper across several screens | `screens.integration.test.ts`, only that other screens leave it alone |

## How to get to it

- Commands with `screens`, a list of screen names. Without it a command is for all of them.
- `--screen NAME --wallpaper ID` for each screen, or `--span A,B`, when
  [starting the engine](../command-line.md#show-a-wallpaper).

## Driving it with tools/verify.ts

```
tools/verify.ts start 640x360 480x640
tools/verify.ts show test/engine/scenes/script '{"screens":["HEADLESS-1"]}' | jq -c 'map_values(.id)'
tools/verify.ts show test/engine/files/photo.jpg '{"screens":["HEADLESS-2"],"volume":9}' | jq -c 'map_values(.id)'
tools/verify.ts shot both
tools/verify.ts send pause '{"screens":["HEADLESS-1"]}'
tools/verify.ts status | jq -c '.screens[] | {id, volume, paused, load}'
tools/verify.ts sway output HEADLESS-2 disable; sleep 1
tools/verify.ts status | jq -c '.screens | map_values(.connected)'
tools/verify.ts sway output HEADLESS-2 enable; sleep 1
tools/verify.ts shot returned
cmp build/verify/both-HEADLESS-2.png build/verify/returned-HEADLESS-2.png
tools/verify.ts stop
```

- `both` shows squares on a dark blue ground on the first screen, and four colors on the second.
- Only the first screen is paused, only the second has volume 9, and their `load` differs.
- The second screen is not `connected` while it is away. `cmp` says nothing.

While everything is paused, first by hand and then for an app that is fullscreen on the first screen:

```
tools/verify.ts start 640x360 480x640
tools/verify.ts show test/engine/scenes/script '{"speed":0.1}' | jq -c 'map_values(.id)'
replug() { tools/verify.ts sway output HEADLESS-2 disable; sleep 1; tools/verify.ts sway output HEADLESS-2 enable; sleep 1; }
tools/verify.ts send pause; sleep 1; tools/verify.ts shot paused; tools/verify.ts status | jq .frames
replug; tools/verify.ts shot paused-back; tools/verify.ts status | jq .frames
tools/verify.ts send resume; tools/verify.ts send set-fullscreen '{"behavior":"pause"}'
tools/verify.ts sway focus output HEADLESS-1; tools/verify.ts sway exec foot; sleep 1
tools/verify.ts sway fullscreen enable; sleep 1; tools/verify.ts shot covered; tools/verify.ts status | jq .frames
replug; tools/verify.ts shot covered-back; tools/verify.ts status | jq .frames
cmp build/verify/covered-HEADLESS-2.png build/verify/covered-back-HEADLESS-2.png
tools/verify.ts stop
```

- On the second screen `paused-back` shows the squares where `paused` has them. The last bit of a
  color may differ, because a pause by hand keeps a copy.
- `covered-back` is the same as `covered`: `cmp` says nothing. `frames` stays the same over each
  unplug.

Across two screens:

```
tools/verify.ts start 640x360 640x360 -- --span HEADLESS-1,HEADLESS-2 --wallpaper test/engine/files/large.png
sleep 1; tools/verify.ts shot span
tools/verify.ts stop
```

- The first screen shows the left half, red over blue. The second shows green over yellow.

## Gotchas

- `status` does not list screens that are part of a span.
- On the Wayland desktop a paused engine still notices screens that come, go, or change size or
  scale. No other driver does.
- A paused picture is stretched over a new size, and sharp again after `resume`.
