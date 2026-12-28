# Finding what uses memory and time

heaptrack shows what holds memory. Tracy shows where a frame's time goes. Use the `dev`
build from [Testing](testing.md), which is as fast as a release.

In a new shell, run the engine on a private sway screen, so nothing appears on your desktop:

```
export LAB=$(mktemp -d); mkdir -m 700 $LAB/run; mkdir -p $LAB/data/lwe $LAB/assets
cp -r test/engine/library $LAB/data/lwe/wallpapers; cp -r test/engine/scenes/* $LAB/data/lwe/wallpapers
export HOME=$LAB XDG_RUNTIME_DIR=$LAB/run XDG_DATA_HOME=$LAB/data XDG_SESSION_TYPE=wayland SDL_AUDIODRIVER=dummy
unset XDG_CONFIG_HOME XDG_STATE_HOME XDG_CACHE_HOME DBUS_SESSION_BUS_ADDRESS DISPLAY WAYLAND_DISPLAY SWAYSOCK
echo 'output HEADLESS-1 resolution 1920x1080' > $LAB/sway.conf
WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 sway --unsupported-gpu -c $LAB/sway.conf 2>$LAB/sway.log &
export WAYLAND_DISPLAY=wayland-1 ENGINE=$PWD/build/dev/output/linux-wallpaperengine
run() { "$@" $ENGINE --daemon --screen-root HEADLESS-1 --assets-dir $LAB/assets --fps 30; }
ask() { { echo "{\"id\":1,\"cmd\":\"$1\",\"args\":${2:-{\}}}"; sleep 3; } | socat - UNIX-CONNECT:$LAB/run/lwe/engine.sock; }
```

If sway has no GPU to draw with, add `WLR_RENDERER=pixman` to it and `LIBGL_ALWAYS_SOFTWARE=1` to the engine.

## Memory: heaptrack

Start with the whole process, because most of an idle engine is libraries and the GL driver,
which heaptrack does not count:

```
run env &
ask show '{"id":"script"}'
grep -E '^(Pss|Pss_Anon|Pss_File|Private_Dirty)' /proc/$(pgrep -nf "^$ENGINE")/smaps_rollup
```

`Pss` is the engine's fair share of memory. `/proc/PID/smaps` splits it by library: sort by
`Private_Dirty`, the part no other process shares. A library that isn't needed yet costs that
much for nothing.

Then see what the heap holds. Kill the engine instead of quitting it, so everything still
held is listed as leaked. Build with `-DCMAKE_CXX_FLAGS=-g1` to get function names:

```
run heaptrack -o $LAB/heap &
ask show '{"id":"script"}'; ask release-outputs
kill -9 $(pgrep -nf "^$ENGINE")
heaptrack_print -f $LAB/heap.zst -p 0 -a 0 -T 0 -l 1 | less
```

Compare builds by alternating them, at least five times each. PSS repeats to within about 1 MB.

## Frame time: Tracy

The zones are in the code but are empty unless the build asks for them. The client in the
engine and the tools that read it have to be the same version, v0.13.1:

```
cmake --preset dev -B build/tracy -G Ninja -DLOVELY_TRACY=ON && ninja -C build/tracy linux-wallpaperengine
git clone -b v0.13.1 --depth 1 https://github.com/wolfpld/tracy.git build/tracy-tools
for tool in capture csvexport; do
    cmake -S build/tracy-tools/$tool -B build/tracy-tools/$tool/build -G Ninja -DCMAKE_BUILD_TYPE=Release
    ninja -C build/tracy-tools/$tool/build
done
ENGINE=$PWD/build/tracy/output/linux-wallpaperengine
run env &
ask show '{"id":"layers"}'
build/tracy-tools/capture/build/tracy-capture -a 127.0.0.1 -s 8 -f -o $LAB/frames.tracy
build/tracy-tools/csvexport/build/tracy-csvexport -e $LAB/frames.tracy   # -e: without nested zones
```

It times the CPU, not the GPU. A `screen` is one whole frame. Inside it, `scene` is the wallpaper, `layer` one
image or particle system, `pass` one shader pass, and `swap` the hand-over to the compositor.
To look closer, add a `ZoneScopedN ("name");` from `WallpaperEngine/Profiling.h`.
