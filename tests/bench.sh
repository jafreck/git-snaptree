#!/bin/sh
# Thin wrapper that ensures bin/git-snaptree is built and delegates to bench.py.
set -eu

script_dir=$(CDPATH='' cd -- "$(dirname "$0")" && pwd)
repo_root=$(CDPATH='' cd -- "$script_dir/.." && pwd)

if ! command -v python3 >/dev/null 2>&1; then
    printf 'error: python3 is required for timing and graph rendering\n' >&2
    exit 1
fi

need_build=1
for arg in "$@"; do
    case "$arg" in
        --render-only|--render-only=*|-h|--help) need_build=0 ;;
    esac
done

if [ "$need_build" -eq 1 ] && [ ! -x "$repo_root/bin/git-snaptree" ]; then
    make -C "$repo_root" all >/dev/null
fi

exec python3 "$script_dir/bench.py" "$@"
