# A wallpaper per screen

Each screen can have its own wallpaper, volume, speed and pause, and changing one leaves the
others playing. One wallpaper can also stretch across several screens.

## Sub-features

| What | Automatic test |
|---|---|
| Changing, pausing or clearing one screen leaves the others alone | `screens.test.ts`, `engine.tear.ts` |
| Screens that show the same wallpaper share it | `screens.test.ts` |
| A screen that was unplugged gets its wallpaper back | `screens.test.ts`, `engine.tear.ts` |
| One wallpaper across several screens | `screens.test.ts`, only that other screens leave it alone |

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
tools/verify.ts send resume; tools/verify.ts sway output HEADLESS-2 disable; sleep 1
tools/verify.ts status | jq -c '.screens | map_values(.connected)'
tools/verify.ts sway output HEADLESS-2 enable; sleep 1
tools/verify.ts shot returned
cmp build/verify/both-HEADLESS-2.png build/verify/returned-HEADLESS-2.png
tools/verify.ts stop
```

- `both` shows squares on a dark blue ground on the first screen, and four colors on the second.
- Only the first screen is paused, only the second has volume 9, and their `load` differs.
- The second screen is not `connected` while it is away. `cmp` says nothing.

Across two screens:

```
tools/verify.ts start 640x360 640x360 -- --span HEADLESS-1,HEADLESS-2 --wallpaper test/engine/files/large.png
sleep 1; tools/verify.ts shot span
tools/verify.ts stop
```

- The first screen shows the left half, red over blue. The second shows green over yellow.

## Gotchas

- `status` does not list screens that are part of a span.
- While a wallpaper is paused, the engine does not notice screens that come or go, and one that
  is plugged back in stays black until `resume`. That is why the check resumes first.
