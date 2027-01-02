# Scenes and settings

Scenes are Wallpaper Engine's own kind of wallpaper: layers, effects, particles, text and
scripts. The user can change the settings a wallpaper brings with it, and the color, zoom and
speed of any.

## Sub-features

| What | Automatic test |
|---|---|
| Layers, brightness, an effect, solid layers, a script, text and soft blending look right | `pictures.integration.test.ts`, one small scene each |
| Layers that follow a path, layers a script makes and removes, and a scene seen through a camera layer | `pictures.integration.test.ts`, the scenes `made` and `camera` |
| What a scene shows of the music that plays: its cover, title and state | `media.integration.test.ts`, with a player of its own |
| A wallpaper's own settings (`properties`) | none for how it looks; `PropertyParser.cpp` reads them |
| Color, zoom, scaling and edges on a photo | `pictures.integration.test.ts` |
| Volume, speed, mouse and zoom are kept for each screen | `engine.tear.ts` |

## How to get to it

- `show` with `id`, and `properties`, `cc`, `fit`, `speed` or any other
  [setting](../control-socket.md#show-something).
- `set-speed`, `set-fit` and other [commands](../control-socket.md#other-commands) while it runs.
- `--list-properties ID` prints the settings a wallpaper has.

## Driving it with tools/verify.ts

The test scenes have no settings of their own, so this gives a copy of one a color and a switch:

```
mkdir -p build/verify; rm -rf build/verify/boxes; cp -r test/engine/scenes/layers build/verify/boxes
jq '.general.properties = {box: {type: "color", text: "Box", value: "1 0.2 0.2"}, small: {type: "bool", text: "Small", value: true}}' \
  test/engine/scenes/layers/project.json > build/verify/boxes/project.json
jq '.objects[0].color = {user: "box", value: "1 0.2 0.2"} | .objects[3].visible = {user: "small", value: true}' \
  test/engine/scenes/layers/scene.json > build/verify/boxes/scene.json
tools/verify.ts start 640x360
tools/verify.ts show build/verify/boxes | jq -c '.[] | {id}'; tools/verify.ts shot as-made
tools/verify.ts show build/verify/boxes '{"properties":{"box":"0 0.8 1","small":false}}' | jq -c '.[] | {id}'; tools/verify.ts shot set
tools/verify.ts show build/verify/boxes '{"cc":[1,1,0,0],"fit":{"zoom":1.5}}' | jq -c '.[] | {cc, fit}'; tools/verify.ts shot grey
tools/verify.ts show test/engine/scenes/script '{"speed":0}' | jq -c '.[] | {id, speed}'
tools/verify.ts shot frozen-1; sleep 1; tools/verify.ts shot frozen-2
cmp build/verify/frozen-1-HEADLESS-1.png build/verify/frozen-2-HEADLESS-1.png
tools/verify.ts send set-speed '{"speed":0.2}'; sleep 1; tools/verify.ts shot moved
cmp build/verify/frozen-1-HEADLESS-1.png build/verify/moved-HEADLESS-1.png
tools/verify.ts stop
```

- `set` has a light blue box where `as-made` has a red one, and no small yellow one at the right.
- `grey` has no color and is closer.
- The first `cmp` says nothing, and the second finds a difference: at speed 0 the box stands
  still, and then it moves right.

## Gotchas

- Wallpapers from the Workshop also need Wallpaper Engine's own files. Give `start` its `assets`
  folder with `--assets`, and `show` the folder of the wallpaper. Without it, most stay black or
  miss layers.
- Never commit a picture, name or file of a Workshop wallpaper.
