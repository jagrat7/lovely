# Video

Wallpaper Engine's video wallpapers, and any video file, play in a loop.

## Sub-features

| What | Automatic test |
|---|---|
| Video wallpapers play | `frames.test.ts`, `screens.test.ts` |
| Video files play by their path | `pictures.test.ts`, their first picture; `engine.tear.ts` |
| One screen plays a video while the other stands still | `pictures.test.ts` |
| Volume | `engine.tear.ts`, only that it is kept |

## How to get to it

- `show` with the `id` of a video wallpaper, or the `path` of a video file.

## Driving it with tools/verify.ts

`mp4` blinks between green and light blue, `gif` between red and yellow, and `video.jpg` is the
same video as `mp4` under a misleading name.

```
tools/verify.ts start 640x360
for video in mp4 gif test/engine/files/video.jpg; do
  tools/verify.ts show $video '{"volume":40}' | jq -c '.[] | {title, volume}'; sleep 1
  tools/verify.ts status | jq -c '[.screens[].frames, .memory_mb]'
  tools/verify.ts shot $(basename $video)
done
sleep 1; tools/verify.ts status | jq -c '[.screens[].frames]'
tools/verify.ts stop
```

- Each picture is filled with one of the colors above.
- `frames` keeps growing.

## Gotchas

- A video loads after `show` is done. The first picture can still be black, so wait a second.
- There is no sound to hear: the engine plays into nothing here.
- Videos are decoded without the graphics card, so this says nothing about `--videodecode auto`.
