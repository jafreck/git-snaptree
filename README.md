# git-snaptree

Tired of bloated worktrees driving up disk usage and slowing builds? Try `git snaptree`, a lighter weight worktree alternative.

A snaptree is a copy-on-write Git worktree that creates an isolated workspace for your source code and build artifacts. Across a variety of repos and toolchains, `git snaptree` averages **3.2× faster builds and 98% less disk space** compared to `git worktree`.

## Install

```bash
curl -fsSL https://raw.githubusercontent.com/jafreck/git-snaptree/main/install.sh | sh
```
<details>
  Installs a verified prebuilt binary for macOS (`arm64`/`amd64`) or Linux (`amd64`/`arm64`) to `/usr/local/bin` or `~/.local/bin` (override with `PREFIX=/path` or `GIT_SNAPTREE_VERSION=v0.1.0`).
</details>

## Quick start

```bash
# Create an isolated workspace on a new branch with CoW-cloned build artifacts
# Pass --include-dirty to also copy uncommitted tracked edits
git snaptree add ../agent-1

# Work and commit as you would with native Git worktrees
cd ../agent-1 && git add . && git commit -m "implement feature"

# Merge into the main repo and clean up
cd ../my-repo && git merge agent-1
git snaptree remove ../agent-1
git snaptree prune
```

## Benchmarks

<!-- BENCHMARKS:START -->
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/disk-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/disk-light.svg">
  <img alt="Composite real disk usage vs. git worktree" src="docs/benchmarks/disk-light.svg" width="780">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/time-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/time-light.svg">
  <img alt="Composite setup and build time vs. git worktree" src="docs/benchmarks/time-light.svg" width="780">
</picture>

<details>
<summary><b>TypeScript</b> (parse5, datasource-rest, apollo-server)</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/ts-disk-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/ts-disk-light.svg">
  <img alt="TypeScript real disk usage vs. git worktree" src="docs/benchmarks/ts-disk-light.svg" width="780">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/ts-time-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/ts-time-light.svg">
  <img alt="TypeScript setup and build time vs. git worktree" src="docs/benchmarks/ts-time-light.svg" width="780">
</picture>

</details>

<details>
<summary><b>C (Make)</b> (zstd, lz4, xxHash)</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/c-disk-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/c-disk-light.svg">
  <img alt="C (Make) real disk usage vs. git worktree" src="docs/benchmarks/c-disk-light.svg" width="780">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/c-time-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/c-time-light.svg">
  <img alt="C (Make) setup and build time vs. git worktree" src="docs/benchmarks/c-time-light.svg" width="780">
</picture>

</details>

<details>
<summary><b>Rust</b> (ripgrep, fd, hyperfine)</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/rust-disk-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/rust-disk-light.svg">
  <img alt="Rust real disk usage vs. git worktree" src="docs/benchmarks/rust-disk-light.svg" width="780">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/benchmarks/rust-time-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/benchmarks/rust-time-light.svg">
  <img alt="Rust setup and build time vs. git worktree" src="docs/benchmarks/rust-time-light.svg" width="780">
</picture>

</details>
<!-- BENCHMARKS:END -->

## Commands

| Command | Description |
| --- | --- |
| `git snaptree [list] [--porcelain] [-v]` | List snaptrees |
| `git snaptree add [-b <branch>] [-B <branch>] [-d] [-f] [--[no-]track] [--[no-]guess-remote] [--clean] [--include-dirty] [--require-cow] [--porcelain] <path> [commit-ish]` | Create a snaptree (same branch rules as `git worktree add`) |
| `git snaptree remove [-f] [--porcelain] <path>` | Remove a snaptree |
| `git snaptree prune [-n] [-v] [--porcelain] [--expire <dur>]` | Clean stale caches, temp dirs, and orphaned snaptrees |

## Build from source & development

Requires `git`, `make`, and a C11 compiler (`cc`):

```bash
make              # build bin/git-snaptree
make test         # run unit tests and smoke suite
sudo make install # install to /usr/local/bin/git-snaptree
sh tests/bench.sh # run TypeScript, C, and Rust benchmarks
```

Architecture, on-disk layout, and `--porcelain` details live in [docs/design.md](docs/design.md).

## License

Licensed under the [GNU General Public License v2.0](LICENSE).
