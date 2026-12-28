# Throwaway load benchmark

Use only on this prototype branch. The probes write to stderr on every frame. The worker
knows one generated scene by name and reads its loose files directly. It cannot handle
other content, changes to the files or overlapping commands. Run from the repository root
after a dev build with the web helper and Bun dependencies installed.

```sh
export LOVELY_ENGINE=$PWD/build/dev/output/linux-wallpaperengine
flock ~/.cache/lovely-build.lock bash -ec '
  python3 tools/freeze/generate.py
  RUN=runs N=3 bun tools/freeze/run.ts layers effect bright script pixels mp4 gif video.jpg web large.png big worker
  cmp build/freeze/runs/{big,worker}-0.png
  python3 tools/freeze/report.py build/freeze/runs --all
'
```

Each trial starts a fresh private sway and daemon. The witness is the script fixture with
wrapping motion and a different shader to avoid warming the target shader. Both outputs
are 640×360, with a 30 fps cap. Only web runs start private Xwayland. The worker starts
on a witness swap after warmup. It hands all 16 RGBA buffers back before the harness sends
the same show as the baseline. This tests one possible division of work. It deliberately
omits discovery, cancellation and production command handling.

The log records monotonic microseconds. The report gives milliseconds, except for ready
and end, which are MiB of process RSS at handoff and process high water mark respectively,
both relative to witness RSS. Gap is the longest interval between witness EGL submissions
overlapping preparation through one second after show, including normal frame pacing.
Control is the longest warmup interval after the first 200 ms. Summaries take maxima of
gap, control, workerGap and texMax and medians of other columns. Show covers the synchronous
handler including preflight. Shader includes translation, compile, link and status checks.
Read covers container opens and strings, compressed mip payloads and the picture file read.
Decode includes loading the picture library. Codec is its inner decoder time excluding the
file read. Upload covers raw scene texture calls. First is the first target update after
show. Deferred driver work, including software shader specialization, can land there or
later. None of these timings force a GPU drain. Logs, screenshots and status stay in build.

For a cache check, use `WARM=1 RUN=warm N=2` with the Bun command above. This shares
a Mesa disk cache in build/freeze/mesa across new daemons. The second pass reuses it.
The probe column is file-type detection for video paths, including library loading.
Repeat is the second detection within probe. Resume measures from handler exit to the
next witness submission. VideoMax is the longest player render call in the next second.
The first target update includes its own draw and any player render in that update.

The included results.csv combines one screening run per fixture (smoke and survey),
three repeats for selected cases (cold), and the separate cache check (warm). The first
four runs per selected case used isolated shader caches. The videoRender timer was added
after screening, so those early videoMax cells are blank. The web screenshot was black
in cold/web-1 and warm/web-0. The other web captures showed the blue page. Timing starts
with helper creation even when the page fails to paint. All four isolated-cache worker
pictures matched their baseline files byte for byte. No desktop or hardware GPU results.
