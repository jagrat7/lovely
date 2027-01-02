# Transitions

A new wallpaper can fade in, wipe or wave across, or grow over the old one, whatever kind the
two are. It waits until the new one has something to show, so nothing flashes black.

## Sub-features

| What | Automatic test |
|---|---|
| Fade, wipe, wave and grow look right, and no frame has a color of neither wallpaper | `frames.integration.test.ts` |
| From and to photos, scenes, videos and web pages | `pictures.integration.test.ts`, `frames.integration.test.ts` |
| A new `show` in the middle goes on from what is on the screen | `frames.integration.test.ts` |
| Pausing, unplugging, releasing or restarting in the middle leaves nothing behind | `screens.integration.test.ts`, `engine.tear.ts` |

## How to get to it

- `show` with [`transition`](../control-socket.md#transitions).

## Driving it with tools/verify.ts

Make it long, to have the time for a picture in the middle:

```
tools/verify.ts start 640x360
for type in fade wipe wave grow; do
  tools/verify.ts show test/engine/files/photo.jpg >/dev/null
  tools/verify.ts show test/engine/scenes/layers '{"transition":{"type":"'$type'","duration_ms":4000}}' | jq -c '.[] | {id, transition}'
  sleep 1.5; tools/verify.ts shot $type
done
sleep 4; tools/verify.ts status | jq -c '.screens[] | {id, transition}'
tools/verify.ts shot after
tools/verify.ts show test/engine/scenes/layers >/dev/null; tools/verify.ts shot cut
cmp build/verify/after-HEADLESS-1.png build/verify/cut-HEADLESS-1.png
tools/verify.ts stop
```

- `transition` is true right after each `show`, and false at the end.
- `fade` is a mix of both pictures. `wipe` has a slanted edge between them, `wave` a wavy one,
  and `grow` shows the new one in a circle in the middle.
- `cmp` says nothing: a transition ends on what a plain `show` gives.

## Gotchas

- The pictures are taken at about the middle, not exactly. `frames.integration.test.ts` stops the clock to
  compare them to approved ones.
