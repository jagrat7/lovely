# Testing Lovely

First [install what building needs](building.md#what-you-need). The engine tests also
need [Bun](https://bun.sh), sway, grim and dbus-daemon.

## Build and run the tests

```
cmake --preset dev
cmake --build --preset dev -j$(nproc)
ctest --preset dev
```

Those are the unit tests, which check the code piece by piece (to skip the 3-second CLI
timeout check while iterating, run `./build/dev/output/tests '~[slow]'`). The engine tests start
the real program on a private screen you won't see, so your own wallpaper is left alone:

```
cd test/engine
bun install
bun run test:fast
LOVELY_ENGINE=../../build/dev/output/lovely bun run test
```

`bun run test:fast` runs only the pure TypeScript property tests (`*.test.ts`). `bun run test`
runs `test:fast` first and then schedules the real-engine suites (`*.integration.test.ts`) and
sharded Tear model checks (`engine.tear.ts`) in parallel under `LOVELY_TEST_JOBS` (default `4`
locally, `2` in CI). Run `bun run settings` for the sharded Tear suite alone.

## See it for yourself

`tools/verify.ts` starts the same private screens and leaves them running, so you can show
something, change it, and look at a picture of the result. [The feature pages](features/README.md)
have a check to run for each thing the engine does.

## Pictures

The engine tests also draw the scenes in `test/engine/scenes`, the picture files in
`test/engine/files`, and each kind of transition halfway, and compare them to the approved
pictures in `test/engine/pictures`. When one differs, the new picture and a marked copy are
saved in `test/engine/changed`.

If you changed how something looks on purpose, approve the new pictures from
`test/engine`, and look at them before you commit them:

```
LOVELY_APPROVE=1 LOVELY_ENGINE=../../build/dev/output/lovely bun run pictures
```

For the transitions it is `bun run frames`.

## Memory errors

The `sanitize` preset runs the unit tests with extra checks for memory errors:

```
cmake --preset sanitize
cmake --build --preset sanitize -j$(nproc)
ctest --preset sanitize
```

## Broken files

`test/fuzz` feeds damaged files to the code that reads wallpapers, looking for crashes.
It needs clang and ninja, and builds without most of the engine's libraries. The
commands are at the top of [`test/fuzz/CMakeLists.txt`](../test/fuzz/CMakeLists.txt).

## On GitHub

Every pull request runs all of the above, and builds the release file and tries it on a
clean Arch system. New damaged files are also tried every night. See
[`.github/workflows`](../.github/workflows).
