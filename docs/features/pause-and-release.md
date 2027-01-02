# Pause and release

The wallpaper can stand still, or leave the screens and give its memory back. The user does it
by hand, or the engine does it by itself while an app is fullscreen or a listed program runs.

## Sub-features

| What | Automatic test |
|---|---|
| Pause and resume, for all screens or one | `screens.integration.test.ts`, `engine.tear.ts` |
| A pause of over 10 seconds stops the video's player, and its picture stays | `video.integration.test.ts` |
| Release and take back the screens | `screens.integration.test.ts`, `engine.tear.ts` |
| Release while an app is fullscreen | none; `FullscreenPolicy.cpp` covers the choice alone |
| Pause or release while a listed program runs | none |

## How to get to it

- `pause`, `resume`, `release-outputs`, `acquire-outputs`, or `lwe off` and `lwe on`.
- `set-fullscreen` and `set-app-conditions`, or `--fullscreen` when
  [starting the engine](../command-line.md#when-an-app-is-fullscreen).

## Driving it with tools/verify.ts

By hand:

```
tools/verify.ts start 640x360
tools/verify.ts show test/engine/scenes/script '{"speed":0.1}' | jq -c '.[] | {id}'
tools/verify.ts send pause; sleep 1
tools/verify.ts shot paused-1; sleep 1; tools/verify.ts shot paused-2
cmp build/verify/paused-1-HEADLESS-1.png build/verify/paused-2-HEADLESS-1.png
tools/verify.ts send resume; sleep 1; tools/verify.ts shot resumed
cmp build/verify/paused-1-HEADLESS-1.png build/verify/resumed-HEADLESS-1.png
tools/verify.ts status | jq -c '[.outputs, .memory_mb]'
tools/verify.ts send release-outputs; tools/verify.ts shot released
tools/verify.ts status | jq -c '[.outputs, .memory_mb]'
tools/verify.ts send acquire-outputs; sleep 1; tools/verify.ts shot acquired
tools/verify.ts stop
```

- The first `cmp` says nothing, and the second finds a difference.
- `released` is black, `outputs` is `released` because of a `verb`, and the memory has dropped.
- `acquired` shows the wallpaper again.

By itself:

```
tools/verify.ts start 640x360
tools/verify.ts show test/engine/files/photo.jpg | jq -c '.[] | {title}'; tools/verify.ts shot before
tools/verify.ts sway exec foot; sleep 1; tools/verify.ts sway fullscreen enable; sleep 1
tools/verify.ts status | jq -c .outputs
tools/verify.ts sway kill; sleep 3; tools/verify.ts status | jq -c .outputs
tools/verify.ts shot after; cmp build/verify/before-HEADLESS-1.png build/verify/after-HEADLESS-1.png
cp "$(command -v sleep)" build/verify/some-game; build/verify/some-game 5 &
tools/verify.ts send set-app-conditions '{"names":["some-game"],"behavior":"stop"}'; sleep 4
tools/verify.ts status | jq -c '[.outputs, .app_condition]'; sleep 5
tools/verify.ts status | jq -c '[.outputs, .app_condition]'
tools/verify.ts stop
```

- `outputs` is `released` for `fullscreen` and later for `app`, and `live` after each.
- `cmp` says nothing.

## Gotchas

- After a pause of over 10 seconds a video needs up to a second to go on. Its picture stands still
  until then.
- `foot` is a terminal. Any other Wayland program will do.
- Listed programs are looked for every three seconds, among all programs on the computer. Use a
  name nothing else has.
