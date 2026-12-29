# Working on Lovely

## Building

```
cmake --preset dev
cmake --build --preset dev -j8
ctest --preset dev
```

- T3 Code gets a new worktree ready with `tools/setup-worktree.sh`. After a plain `git worktree add`, run it yourself.
- ccache shares what was compiled between worktrees. The build sets it up by itself, so don't set any `CCACHE_*`
  variables.
- Don't delete `build/dev` to fix a build. Run `cmake --preset dev` again.
- Keep heavy `#include`s out of headers. Put them in the `.cpp` where you can.
- If a build is slow, look at `ccache -s` before you wait.

More in [docs/building.md](docs/building.md) and [docs/testing.md](docs/testing.md).
