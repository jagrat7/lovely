#!/usr/bin/env bash
# Gets a new worktree ready: ccache, the dev build's settings and the engine tests' packages. T3 Code runs it when it
# makes a worktree (t3.json); after a plain `git worktree add`, run it yourself. It can be run again at any time.
set -euo pipefail
cd "$(dirname "$0")/.."

if ! command -v ccache > /dev/null; then
    if command -v mise > /dev/null; then
        mise use -g ccache
        export PATH="$HOME/.local/share/mise/shims:$PATH"
    else
        echo "Install ccache with your package manager, or every build here starts from nothing."
    fi
fi

cmake --preset dev -Wno-dev
if command -v bun > /dev/null; then
    (cd test/engine && bun install --frozen-lockfile)
fi
