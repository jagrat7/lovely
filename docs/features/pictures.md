# Pictures and colors

Any picture on the disk can be the wallpaper, without making a wallpaper of it first. So can
a plain color. On a Wayland desktop a still one is drawn once, without the graphics card, and
then costs next to nothing.

## Sub-features

| What | Automatic test |
|---|---|
| PNG, JPEG, WebP, BMP, GIF, AVIF, JPEG XL and SVG look right, see-through and turned ones too | `pictures.integration.test.ts` |
| Animated GIF, WebP and AVIF files move | `pictures.integration.test.ts`, their first picture |
| A still picture is drawn once, without OpenGL | `pictures.integration.test.ts` |
| An SVG is sharp at any zoom, and can't load other files or anything from the network | `pictures.integration.test.ts` |
| A plain color fills a screen | `pictures.integration.test.ts` |
| The padding color fills what any wallpaper leaves empty, and shows behind see-through parts of a picture | `pictures.integration.test.ts` |
| `nearest` keeps the pixels of pixel art sharp | `pictures.integration.test.ts` |
| A broken, huge or missing file is refused, and the old wallpaper stays | `engine.tear.ts`, `test/fuzz` |

## How to get to it

- `show` with `path`, the absolute path of a file, or `color`, instead of `id`.
- `show` with [`padding_color` and `filter`](../control-socket.md#show-something).
- A file or a color in place of a wallpaper, `--padding-color` and `--filter` when
  [starting the engine](../command-line.md#show-a-wallpaper).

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

AVIF, JPEG XL and SVG:

```
tools/verify.ts start 640x360
for name in photo.avif photo.jxl photo.svg rotated.avif rotated.jxl see-through.svg; do
  tools/verify.ts show test/engine/files/$name | jq -c '.[] | {title}'; tools/verify.ts shot $name
done
tools/verify.ts show test/engine/files/moving.avif | jq -c '.[] | {title}'; sleep 1
tools/verify.ts status | jq -c '[.screens[].frames]'; sleep 1
tools/verify.ts status | jq -c '[.screens[].frames]'
tools/verify.ts stop
```

- The `photo` and `rotated` pictures all show the four quarters as `still` does.
- `see-through.svg` shows its shapes on black, or on `padding_color` when given.
- `frames` of `moving.avif` grows.

Colors and sharp pixels, on a tall screen so there is room left around a picture:

```
tools/verify.ts start 360x480
tools/verify.ts send show '{"color":"#c04020"}'; sleep 1; tools/verify.ts shot color
tools/verify.ts show test/engine/files/photo.jpg '{"scaling":"fit","padding_color":"#1e2a3b"}' | jq -c '.[] | {padding_color, clamp}'
tools/verify.ts shot padding-photo
tools/verify.ts show gif '{"scaling":"fit","padding_color":"#1e2a3b"}' | jq -c '.[] | {title}'; sleep 1
tools/verify.ts shot padding-video
tools/verify.ts show test/engine/files/pixels.png '{"scaling":"fit","filter":"nearest"}' | jq -c '.[] | {filter}'
tools/verify.ts shot sharp
tools/verify.ts show test/engine/files/pixels.png '{"scaling":"fit"}' | jq -c '.[] | {filter}'
tools/verify.ts shot smooth
cmp build/verify/sharp-HEADLESS-1.png build/verify/smooth-HEADLESS-1.png
tools/verify.ts stop
```

- `color` is one brick red from edge to edge.
- `padding-photo` and `padding-video` have dark blue above and below.
- `sharp` is hard-edged blocks, `smooth` blends them, and `cmp` finds a difference. With no padding
  color, the top and bottom rows stretch to the edges of the screen.

## Gotchas

- The content decides what a file is, not its name: `test/engine/files/video.jpg` is a video.
- A moving AVIF plays as a video. An animated JPEG XL shows its first picture only.
