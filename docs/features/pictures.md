# Picture files

Any picture on the disk can be the wallpaper, without making a wallpaper of it first. A still
one is drawn once, without the graphics card, and then costs next to nothing.

## Sub-features

| What | Automatic test |
|---|---|
| PNG, JPEG, WebP, BMP and GIF look right, see-through and turned ones too | `pictures.test.ts` |
| Animated GIF and WebP files move | `pictures.test.ts`, their first picture |
| A still picture is drawn once, without OpenGL | `pictures.test.ts` |
| A broken, huge or missing file is refused, and the old wallpaper stays | `engine.tear.ts`, `test/fuzz` |

## How to get to it

- `show` with `path` instead of `id`, the absolute path of a file.
- The path in place of a wallpaper when [starting the engine](../command-line.md#show-a-wallpaper).

## Driving it with tools/verify.ts

```
tools/verify.ts start 640x360
tools/verify.ts show test/engine/files/rotated.jpg | jq -c '.[] | {title, frames}'
tools/verify.ts shot still; sleep 1
tools/verify.ts status | jq -c '[.screens[].frames, .memory_mb]'
tools/verify.ts show README.md; tools/verify.ts shot refused
cmp build/verify/still-HEADLESS-1.png build/verify/refused-HEADLESS-1.png
tools/verify.ts show test/engine/files/moving.webp | jq -c '.[] | {title, frames}'; sleep 1
tools/verify.ts status | jq -c '[.screens[].frames, .memory_mb]'
tools/verify.ts stop
```

- `still` shows red, green, blue and yellow quarters, in that order from the top left.
- `frames` stays the same while the still picture is up, and grows with the moving one.
- The still picture needs far less memory than the moving one.
- `README.md` is refused with a reason, and `cmp` says nothing.

## Gotchas

- The content decides what a file is, not its name: `test/engine/files/video.jpg` is a video.
