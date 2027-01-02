# After a restart

An engine started with `--daemon` comes back with the wallpaper and settings it had, after a
restart or a crash, without any other program. If it keeps crashing, it starts empty instead.

## Sub-features

| What | Automatic test |
|---|---|
| Each screen's wallpaper and settings come back | `engine.tear.ts`, `screens.integration.test.ts` |
| A screen that is away at the restart keeps its wallpaper | `screens.integration.test.ts` |
| State files of older versions still load | `screens.integration.test.ts` |
| After two crashes in a row it starts empty, until something is shown | `BootGuard.cpp` |

## How to get to it

- `--daemon`. [What it remembers](../control-socket.md#what-it-remembers) has the rules.

## Driving it with tools/verify.ts

```
tools/verify.ts start 640x360 480x640
tools/verify.ts show test/engine/scenes/layers '{"screens":["HEADLESS-1"],"fit":{"zoom":1.5}}' | jq -c 'map_values(.id)'
tools/verify.ts show test/engine/files/photo.jpg '{"screens":["HEADLESS-2"],"volume":9}' | jq -c 'map_values(.id)'
tools/verify.ts shot before
tools/verify.ts restart | jq -c '.[] | {id, volume, fit}'
tools/verify.ts shot after
for n in 1 2; do cmp build/verify/before-HEADLESS-$n.png build/verify/after-HEADLESS-$n.png; done
tools/verify.ts restart --crash | jq -c '.[] | {id}'
tools/verify.ts restart --crash | jq -c '.[] | {id}'
tools/verify.ts status | jq .restore_refused
tools/verify.ts show gif | jq -c '.[] | {id}'
tools/verify.ts status | jq .restore_refused
tools/verify.ts stop
```

- After the restart, both screens have their wallpaper, zoom and volume, and `cmp` says nothing.
- The first crash changes nothing. After the second, `id` is empty and `restore_refused` is
  true, until the `show`.

## Gotchas

- Only a start that ended within 60 seconds counts as a crash.
- The saved state is `engine-state.json`, in `state/lwe/engine` under `build/verify/session`.
