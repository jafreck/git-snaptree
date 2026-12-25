# git-snaptree Design

## Overview

`git-snaptree` is a minimal, dependency-free C11 Git plumbing binary that creates isolated, copy-on-write working trees on top of native Git linked worktrees.

### Scope boundary

- **In scope:** immutable commit snapshot caching, `mtime`-safe CoW cloning, native linked worktree registration, untracked/ignored (and optional dirty tracked) warming, and machine-readable `--porcelain` output.
- **Out of scope (caller / orchestrator):** scratch directory redirection, warm build seed management, trust policy, secret scanning, container mounting, and background daemons.

## Architecture

1. **Shared commit snapshot cache**
   - First `add` for a commit materializes tracked files once via `git read-tree` + `git checkout-index --all` (writing `GIT_INDEX_FILE` to `index`) into a unique sibling staging directory `.git/snaptrees/cache/.tmp-<commit>-<pid>-<rand>/`.
   - After writing `ready`, the directory is atomically `rename()`d into `.git/snaptrees/cache/<commit>/` (preserving both `root/` and the pre-built `index`).
   - Concurrent `add` calls on the same cold commit race safely: if `rename()` hits `EEXIST`/`ENOTEMPTY` and `<commit>/ready` exists, the loser discards its staging dir and reuses the winner.
   - Fatal `checkout-index` errors (missing/corrupt objects, `ENOSPC`, permission errors, I/O errors) abort without writing `ready`, while still tolerating benign case-collision warnings on case-insensitive filesystems.

2. **`mtime`-safe CoW cloning**
   - **macOS (APFS):** `clonefile()` syscall (preserves timestamps), falling back to `cp -p -cR`.
   - **Linux (btrfs/xfs):** `cp -a --reflink=auto` (or `--reflink=always` when `--require-cow` is passed).
   - Passing `--require-cow` on `add` fails fast instead of falling back to a full copy across filesystems.

3. **Native linked worktrees**
   - `add` CoW-clones the cached snapshot to `<path>`, registers a linked worktree via `git worktree add --no-checkout` in a temporary directory under `.git/snaptrees/.wt-<pid>-<rand>/` (matching `git worktree add` branch semantics: new branch from path basename by default, existing branch checkout, detached HEAD for commit/tag/`HEAD`, plus `-b`, `-B`, `-d`/`--detach`, `-f`/`--force`, `--[no-]track`, and `--[no-]guess-remote`), moves its `.git` linkage to `<path>/.git`, runs `git worktree repair <path>`, and CoW-clones the cached `index` into `.git/worktrees/<id>/index` (falling back to `read-tree` + `update-index -q --refresh` if needed).
   - Git owns `.git/worktrees/<id>/` (relative `commondir` `../..`, `gitdir` back-pointer, `HEAD`, `index`, `refs/`, locks, and GC reachability for `HEAD`, `index`, `ORIG_HEAD`, and reflogs).
   - `git-snaptree` does not mutate `.git/config`, enable `extensions.worktreeConfig`, or disable repository hooks.
   - `git worktree move` updates `.git/worktrees/<id>/gitdir` automatically; `git-snaptree` derives `path` directly from that file, eliminating metadata drift.
   - `git worktree remove` deletes `.git/worktrees/<id>/` along with the co-located `snaptree` sidecar; `git snaptree list` ignores plain `git worktree` entries that lack a `snaptree` sidecar.
   - Use standard `git worktree repair` to fix broken worktree linkage.

## On-disk layout

```text
.git/
  snaptrees/
    cache/
      <commit>/
        root/                <- materialized tracked tree (immutable once ready)
        index                <- pre-built Git index (CoW-cloned into each worktree)
        ready                <- completeness marker
  worktrees/
    <snaptree-id>/
      HEAD, index, refs/     <- standard Git worktree state
      commondir              <- relative "../.."
      gitdir                 <- points back to <snaptree>/.git
      snaptree               <- sidecar metadata (format=1)
```

### Sidecar format (`.git/worktrees/<id>/snaptree`)

Plain-text `key=value` lines written atomically via temp-file-then-`rename()`:

- `format=1` (any other version or unknown key is rejected)
- `creation_commit`
- `created_at` (UTC ISO-8601)

`id`, `path`, and `repo_gitdir` are derived from Git's worktree directory and never duplicated in the sidecar.

## Warming behavior

- **Default:** tracked files come cleanly from the commit cache, and all untracked/ignored files and directories from the main repo (enumerated via `git ls-files --others --directory --no-empty-directory -z`) are CoW-cloned directly into the new snaptree, with no symlinks, no hardcoded path list, and protection against self-nesting when the snaptree lives inside the repo.
  - Before applying dirty files or copying untracked/ignored files, `git-snaptree` syncs tracked regular file `mtime`s against the main repo (comparing via `git diff <base_commit>` plus non-normal index flags from `git ls-files -v`): files matching the main repo copy the repo's `mtime` (preventing false rebuilds when the commit cache is newer than warmed artifacts like `target/`), while differing or missing files are bumped to `now` (preventing stale builds when the commit cache is older than warmed artifacts). Note that unchanged build artifacts may still embed the main repo's absolute path (e.g. Rust `env!("CARGO_MANIFEST_DIR")`, `OUT_DIR`, or debuginfo).
- **`--clean`:** copies no untracked or ignored files from the main repo and skips `mtime` syncing.
- **`--include-dirty`:** applies `git diff --name-status --no-renames -z HEAD` on top of the cloned commit snapshot (CoW-cloning modified/staged-new files and removing deleted files) so the new snaptree carries the main repo's uncommitted edits while preserving the same untracked/ignored warming behavior.

## `--porcelain` contract

| Command | Output format |
| --- | --- |
| `add --porcelain` | `<id>\t<path>\t<commit>` |
| `list --porcelain` | `git worktree`-style stanza: `worktree`, `HEAD`, `branch <ref>` or `detached` |
| `remove --porcelain` | `removed\t<id>\t<path>` |
| `prune --porcelain` | `<kind>\t<would-prune\|pruned>\t<name>\t<detail>` |

Exit codes: `0` success, `1` runtime/operational error, `2` usage/argument error.

## Lifecycle guarantees

- **`add`** only deletes `snaptree_dir` on rollback if this invocation created it; pre-existing directories are never removed on failure.
- **`remove`** checks unstaged, staged, and untracked files (unless `-f`) and delegates removal to `git worktree remove --force`.
- **`prune`** cleans orphaned `.wt-*` temp dirs, orphaned snaptree worktrees, incomplete caches, and stale (unreferenced) caches. Honors `--expire <dur>` (`now`, `0`, `s`, `m`, `h`, `d`, `w`).

## Concurrency

- Concurrent `add` calls on the same cold commit (different paths) are safe (staged cache + atomic `rename()`).
- Commands in different snaptrees are safe concurrently.
- Mutating commands targeting the *same* snaptree, or running `prune` concurrently with `add`/`remove`, should be serialized by the caller.
