# Fractional scaling

On a screen set to 125% or 150% a wallpaper is drawn at the screen's real pixels, so it is as
sharp as at 100%. It stays so when the scale, size or rotation changes.

## Sub-features

| What | Automatic test |
|---|---|
| Sharp at 1, 1.25, 1.5 and 2, for scenes and photos | `scaling.integration.test.ts` |
| Still sharp after the scale, size or rotation changes | `scaling.integration.test.ts` |
| Screens with different scales side by side | `scaling.integration.test.ts` |
| The wallpaper knows where the pointer is | `scaling.integration.test.ts` |

## How to get to it

- The user changes the scale in the settings of their desktop. The engine has no setting for it.

## Driving it with tools/verify.ts

`pixels` is a test scene with a different color in every pixel, so a picture of it changes if it
is drawn at any other size. It turns the pixel under the pointer white.

```
tools/verify.ts start 360x180
tools/verify.ts show pixels | jq -c '.[] | {id}'; sleep 1; tools/verify.ts shot scale-1
for scale in 1.25 1.5 2; do
  tools/verify.ts sway output HEADLESS-1 scale $scale; sleep 1; tools/verify.ts shot scale-$scale
  cmp build/verify/scale-1-HEADLESS-1.png build/verify/scale-$scale-HEADLESS-1.png
done
tools/verify.ts pointer 0.25 0.5; sleep 1; tools/verify.ts shot pointer
cmp build/verify/scale-1-HEADLESS-1.png build/verify/pointer-HEADLESS-1.png
tools/verify.ts stop
```

- The first three `cmp` say nothing: the picture is the same at every scale.
- The last one finds a difference, because the white pixel moved to a quarter of the way across.

## Gotchas

- Use sizes the scale divides evenly, such as 360x180 or 1920x1080. grim blurs its pictures of
  other sizes, and that is not the engine's doing.
