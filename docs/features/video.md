# Video

Wallpaper Engine's video wallpapers, and any video file, play in a loop.

## Sub-features

| What | Automatic test |
|---|---|
| Video wallpapers play | `frames.integration.test.ts`, `screens.integration.test.ts` |
| Video files play by their path | `pictures.integration.test.ts`, their first picture; `engine.tear.ts` |
| The old picture stays until a video has one, without a black gap | `frames.integration.test.ts`, `pictures.integration.test.ts` |
| One screen plays a video while the other stands still | `pictures.integration.test.ts` |
| Volume | `engine.tear.ts`, only that it is kept |
| A video plays without the graphics card's decoder, and `status` says so | `routing.integration.test.ts` |
| A video goes on after the graphics driver was reset | `routing.integration.test.ts` |
| A video goes on where it was after a long pause, which stops its player | `video.integration.test.ts` |
| A video sized to the screen stays sharp under zoom, spans and on a larger screen | `video.integration.test.ts` |
| A video in a paused scene stands still | `video.integration.test.ts` |
| Decoding on the graphics card, and the memory it takes | `graphics-memory.integration.test.ts`, on a computer with an NVIDIA or AMD card; the check below |

## How to get to it

- `show` with the `id` of a video wallpaper, or the `path` of a video file.
- `--videodecode`, when [starting the engine](../command-line.md#settings): `auto` lets the
  graphics card decode when it can, `software` never does.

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

On the graphics card, without any screen:

```
$LOVELY_ENGINE --headless --window 0x0x640x360 --silent --no-audio-processing --assets-dir . \
  --screenshot build/verify/decoded.png test/engine/library/mp4 | grep 'Video decoding'
```

- It says `vaapi (auto)`, or with NVIDIA's driver `cuda (auto)` or `nvdec (auto)`: the same decoder,
  by the name mpv could open it with. `software (fallback)` means that this computer can't.
- `decoded.png` is filled with one of the colors above.

## Gotchas

- A video loads after `show` is done. The first picture can still be black, so wait a second.
- There is no sound to hear: the engine plays into nothing here.
- These screens are drawn without the graphics card, so `video_decoding` in `status` is
  `software`, with `fallback`.
