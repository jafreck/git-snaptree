#!/bin/sh

set -eu

repo_root=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
bin="$repo_root/bin/git-snaptree"
tmpdir=$(mktemp -d)

cleanup() {
    rm -rf "$tmpdir"
}

trap cleanup EXIT INT TERM

pass_count=0

assert_contains() {
    haystack=$1
    needle=$2
    label=$3

    if ! printf '%s' "$haystack" | grep -F "$needle" >/dev/null; then
        printf 'FAIL: %s\n' "$label" >&2
        exit 1
    fi
    pass_count=$((pass_count + 1))
}

assert_not_contains() {
    haystack=$1
    needle=$2
    label=$3

    if printf '%s' "$haystack" | grep -F "$needle" >/dev/null; then
        printf 'FAIL: %s\n' "$label" >&2
        exit 1
    fi
    pass_count=$((pass_count + 1))
}

assert_fail() {
    label=$1
    shift
    if "$@" >/dev/null 2>&1; then
        printf 'FAIL: %s (should have failed)\n' "$label" >&2
        exit 1
    fi
    pass_count=$((pass_count + 1))
}

# --- help & version ---
help_output=$("$bin" help)
assert_contains "$help_output" "git snaptree add [options] <path> [commit-ish]" "help output should mention add"
assert_contains "$help_output" "git-snaptree" "help output should describe git-snaptree"
assert_not_contains "$help_output" "scratch-path" "help output should not mention removed scratch-path"
assert_not_contains "$help_output" "seed publish" "help output should not mention removed seed command"
assert_not_contains "$help_output" "repair" "help output should not mention removed repair command"

version_output=$("$bin" --version)
assert_contains "$version_output" "git-snaptree " "version output should include binary name"

for sub in add list remove prune; do
    sub_help=$("$bin" "$sub" --help)
    assert_contains "$sub_help" "Usage:" "$sub --help should print usage help"
done

# --- set up test repo ---
repo="$tmpdir/repo"
snaptree="$tmpdir/repo.agent-1"
mkdir -p "$repo"
cd "$repo"
git init -q
git config user.name tester
git config user.email tester@example.com
printf 'hello\n' > tracked.txt
git add tracked.txt
git commit -qm 'init'
init_commit=$(git rev-parse HEAD)

# --- bare invocation lists (not help) ---
bare_output=$("$bin")
assert_not_contains "$bare_output" "Usage:" "bare invocation should list, not show help"

# --- add ---
add_output=$("$bin" add "$snaptree" HEAD)
assert_contains "$add_output" "Created snaptree" "add should create a snaptree"
assert_contains "$add_output" "$snaptree" "add output should include path"
assert_contains "$add_output" "commit:" "add output should include commit"

snaptree_id=$(printf '%s' "$add_output" | head -1 | sed 's/^[^`]*`\([^`]*\)`.*/\1/')
if [ ! -d "$repo/.git/worktrees/$snaptree_id" ]; then
    printf 'FAIL: worktree gitdir should exist after add\n' >&2
    exit 1
fi
if [ ! -f "$repo/.git/worktrees/$snaptree_id/snaptree" ]; then
    printf 'FAIL: snaptree sidecar should live at .git/worktrees/<id>/snaptree\n' >&2
    exit 1
fi
if [ -d "$repo/.git/worktrees/$snaptree_id/scratch" ]; then
    printf 'FAIL: add should not create scratch directory\n' >&2
    exit 1
fi
if [ -f "$repo/.git/worktrees/$snaptree_id/config.worktree" ]; then
    printf 'FAIL: add should not create config.worktree\n' >&2
    exit 1
fi
if [ -d "$repo/.git/worktrees/$snaptree_id/hooks-disabled" ]; then
    printf 'FAIL: add should not create hooks-disabled\n' >&2
    exit 1
fi
if git config --get extensions.worktreeConfig >/dev/null 2>&1; then
    printf 'FAIL: add should not enable extensions.worktreeConfig\n' >&2
    exit 1
fi
commondir_val=$(cat "$repo/.git/worktrees/$snaptree_id/commondir")
if [ "$commondir_val" != "../.." ]; then
    printf 'FAIL: commondir should be relative (../..), got: %s\n' "$commondir_val" >&2
    exit 1
fi
sidecar_content=$(cat "$repo/.git/worktrees/$snaptree_id/snaptree")
assert_contains "$sidecar_content" "format=1" "sidecar should use format=1"
assert_contains "$sidecar_content" "creation_commit=" "sidecar should record creation_commit"
assert_contains "$sidecar_content" "created_at=" "sidecar should record created_at"
assert_not_contains "$sidecar_content" "scratch_" "sidecar should not include scratch fields"
assert_not_contains "$sidecar_content" "seed_key=" "sidecar should not include seed_key"
assert_not_contains "$sidecar_content" "repo_gitdir=" "sidecar should not duplicate repo_gitdir"
assert_not_contains "$sidecar_content" "path=" "sidecar should not duplicate path"

if [ ! -f "$snaptree/.git" ]; then
    printf 'FAIL: .git file should exist in snaptree\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- list / bare invocation ---
list_output=$("$bin" list)
assert_contains "$list_output" "$snaptree" "list should include snaptree path"
short_commit=$(printf '%.7s' "$init_commit")
assert_contains "$list_output" "$short_commit" "list should include abbreviated commit"
assert_contains "$list_output" "(detached HEAD)" "list should show detached HEAD"

bare_list=$("$bin")
assert_contains "$bare_list" "$snaptree" "bare invocation should list snaptrees"

# --- standard git commands inside snaptree ---
status_output=$(cd "$snaptree" && git status --porcelain)
if [ -n "$status_output" ]; then
    printf 'FAIL: snaptree should start clean (git status)\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

diff_output=$(cd "$snaptree" && git diff)
if [ -n "$diff_output" ]; then
    printf 'FAIL: snaptree should start with no diff\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

printf 'modified\n' >> "$snaptree/tracked.txt"
(cd "$snaptree" && git add tracked.txt && git commit -qm 'snaptree change')
snaptree_commit=$(cd "$snaptree" && git rev-parse HEAD)
if [ "$snaptree_commit" = "$init_commit" ]; then
    printf 'FAIL: snaptree commit should differ from init commit\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- cherry-pick from main repo (proves shared object store) ---
cd "$repo"
git cherry-pick --no-edit "$snaptree_commit" >/dev/null 2>&1
cherry_result=$(git rev-parse HEAD)
if [ "$cherry_result" = "$init_commit" ]; then
    printf 'FAIL: cherry-pick should advance HEAD\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- remove without --force on dirty snaptree ---
printf 'dirty\n' >> "$snaptree/tracked.txt"
assert_fail "remove should refuse dirty snaptree" "$bin" remove "$snaptree"

# --- remove --force on dirty snaptree ---
remove_output=$("$bin" remove --force "$snaptree")
assert_contains "$remove_output" "Removed snaptree" "remove --force should succeed on dirty snaptree"
if [ -d "$repo/.git/worktrees/$snaptree_id" ]; then
    printf 'FAIL: worktree gitdir should be removed after remove\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- prune ---
snaptree2="$tmpdir/repo.agent-2"
add_output2=$("$bin" add "$snaptree2" HEAD)
assert_contains "$add_output2" "Created snaptree" "second add should create a snaptree"
snaptree2_id=$(printf '%s' "$add_output2" | head -1 | sed 's/^[^`]*`\([^`]*\)`.*/\1/')

rm -rf "$snaptree2"
prune_output=$("$bin" prune --dry-run -v)
assert_contains "$prune_output" "prune orphaned snaptree" "prune --dry-run should detect orphan"

"$bin" prune
if [ -d "$repo/.git/worktrees/$snaptree2_id" ]; then
    printf 'FAIL: prune should remove orphaned worktree gitdir\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- git discovers git-snaptree on PATH ---
PATH="$repo_root/bin:$PATH" git snaptree help >"$tmpdir/git-help.txt"
assert_contains "$(cat "$tmpdir/git-help.txt")" "git-snaptree" "git should discover git-snaptree on PATH"

# --- list --porcelain ---
snaptree4="$tmpdir/repo.agent-4"
add_output4=$("$bin" add --porcelain "$snaptree4" HEAD)
assert_contains "$add_output4" "$snaptree4" "add --porcelain should include path"
# Expect exactly 3 tab-separated fields: id, path, commit
add_fields=$(printf '%s' "$add_output4" | awk -F'\t' '{print NF}')
if [ "$add_fields" -ne 3 ]; then
    printf 'FAIL: add --porcelain should have 3 fields, got %s: %s\n' "$add_fields" "$add_output4" >&2
    exit 1
fi
pass_count=$((pass_count + 1))

porcelain_output=$("$bin" list --porcelain)
assert_contains "$porcelain_output" "worktree" "porcelain output should contain worktree"
assert_contains "$porcelain_output" "HEAD" "porcelain output should contain HEAD"
assert_contains "$porcelain_output" "detached" "porcelain output should contain detached"
assert_not_contains "$porcelain_output" "scratch" "list --porcelain should not contain scratch"
assert_not_contains "$porcelain_output" "seed" "list --porcelain should not contain seed"

# --- prune -n (alias for --dry-run) ---
snaptree5="$tmpdir/repo.agent-5"
add_output5=$("$bin" add "$snaptree5" HEAD)
snaptree5_id=$(printf '%s' "$add_output5" | head -1 | sed 's/^[^`]*`\([^`]*\)`.*/\1/')
rm -rf "$snaptree5"
prune_n_output=$("$bin" prune -n -v)
assert_contains "$prune_n_output" "prune orphaned snaptree" "prune -n should detect orphan (dry-run)"
if [ ! -d "$repo/.git/worktrees/$snaptree5_id" ]; then
    printf 'FAIL: prune -n should not actually remove metadata\n' >&2
    exit 1
fi
"$bin" prune
pass_count=$((pass_count + 1))

# --- remove -f --porcelain ---
snaptree6="$tmpdir/repo.agent-6"
"$bin" add "$snaptree6" HEAD >/dev/null
printf 'dirty\n' >> "$snaptree6/tracked.txt"
remove_f_output=$("$bin" remove -f --porcelain "$snaptree6")
assert_contains "$remove_f_output" "removed" "remove -f --porcelain should succeed on dirty snaptree"
rm_fields=$(printf '%s' "$remove_f_output" | awk -F'\t' '{print NF}')
if [ "$rm_fields" -ne 3 ]; then
    printf 'FAIL: remove --porcelain should have 3 fields, got %s: %s\n' "$rm_fields" "$remove_f_output" >&2
    exit 1
fi
"$bin" remove --force "$snaptree4" >/dev/null 2>&1 || true
pass_count=$((pass_count + 1))

# --- cache directory tests ---
printf 'cache test\n' > tracked.txt
git add tracked.txt
git commit -qm 'cache test commit'
cache_commit=$(git rev-parse HEAD)

snaptree_cache1="$tmpdir/repo.cache-1"
add_cache1=$("$bin" add "$snaptree_cache1" "$cache_commit")
assert_contains "$add_cache1" "Created snaptree" "cache test add should work"

cache_entry="$repo/.git/snaptrees/cache/$cache_commit"
if [ ! -d "$cache_entry/root" ] || [ ! -f "$cache_entry/ready" ] || [ ! -f "$cache_entry/root/tracked.txt" ]; then
    printf 'FAIL: cache entry should be complete after add\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

snaptree_cache2="$tmpdir/repo.cache-2"
add_cache2=$("$bin" add "$snaptree_cache2" "$cache_commit")
assert_contains "$add_cache2" "Created snaptree" "cache-hit add should create snaptree"
if [ ! -f "$snaptree_cache2/tracked.txt" ]; then
    printf 'FAIL: cache-hit snaptree should contain tracked.txt\n' >&2
    exit 1
fi
status_output_c=$(cd "$snaptree_cache2" && git status --porcelain)
if [ -n "$status_output_c" ]; then
    printf 'FAIL: cache-hit snaptree should start clean\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

"$bin" remove --force "$snaptree_cache1" >/dev/null 2>&1 || true
"$bin" remove --force "$snaptree_cache2" >/dev/null 2>&1 || true

prune_cache_output=$("$bin" prune -v)
assert_contains "$prune_cache_output" "prune stale cache" "prune should detect stale cache"
if [ -d "$cache_entry" ]; then
    printf 'FAIL: prune should remove stale cache entry\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

incomplete_cache="$repo/.git/snaptrees/cache/fake-incomplete-commit"
mkdir -p "$incomplete_cache/root"
prune_incomplete_output=$("$bin" prune -v)
assert_contains "$prune_incomplete_output" "prune incomplete cache" "prune should detect incomplete cache"
if [ -d "$incomplete_cache" ]; then
    printf 'FAIL: prune should remove incomplete cache\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- Concurrent cold-commit creation ---
printf 'parallel cold commit\n' > tracked.txt
git add tracked.txt
git commit -qm 'parallel cold commit'
cold_commit=$(git rev-parse HEAD)

p1="$tmpdir/repo.par-1"
p2="$tmpdir/repo.par-2"
p3="$tmpdir/repo.par-3"
p4="$tmpdir/repo.par-4"

"$bin" add "$p1" "$cold_commit" >"$tmpdir/p1.out" 2>"$tmpdir/p1.err" & pid1=$!
"$bin" add "$p2" "$cold_commit" >"$tmpdir/p2.out" 2>"$tmpdir/p2.err" & pid2=$!
"$bin" add "$p3" "$cold_commit" >"$tmpdir/p3.out" 2>"$tmpdir/p3.err" & pid3=$!
"$bin" add "$p4" "$cold_commit" >"$tmpdir/p4.out" 2>"$tmpdir/p4.err" & pid4=$!

par_ok=1
wait "$pid1" || par_ok=0
wait "$pid2" || par_ok=0
wait "$pid3" || par_ok=0
wait "$pid4" || par_ok=0
if [ "$par_ok" -ne 1 ]; then
    printf 'FAIL: all 4 concurrent adds should succeed\n' >&2
    cat "$tmpdir/p1.err" "$tmpdir/p2.err" "$tmpdir/p3.err" "$tmpdir/p4.err" >&2
    exit 1
fi
for pdir in "$p1" "$p2" "$p3" "$p4"; do
    if [ ! -f "$pdir/tracked.txt" ]; then
        printf 'FAIL: concurrent snaptree missing tracked.txt: %s\n' "$pdir" >&2
        exit 1
    fi
    "$bin" remove --force "$pdir" >/dev/null
done
"$bin" prune >/dev/null
pass_count=$((pass_count + 1))

# --- Native git worktree interoperability ---
nat_tree="$tmpdir/repo.native-1"
if [ "$(uname -s)" = "Darwin" ]; then
    nat_add=$("$bin" add --require-cow --porcelain "$nat_tree" HEAD)
elif touch "$tmpdir/.cow-probe-src" && cp --reflink=always "$tmpdir/.cow-probe-src" "$tmpdir/.cow-probe-dst" 2>/dev/null; then
    rm -f "$tmpdir/.cow-probe-src" "$tmpdir/.cow-probe-dst"
    nat_add=$("$bin" add --require-cow --porcelain "$nat_tree" HEAD)
else
    rm -f "$tmpdir/.cow-probe-src" "$tmpdir/.cow-probe-dst"
    assert_fail "add --require-cow should fail on non-CoW filesystem" "$bin" add --require-cow "$tmpdir/repo.no-cow" HEAD
    if [ -e "$tmpdir/repo.no-cow" ]; then
        printf 'FAIL: failed --require-cow add should not leave partial directory\n' >&2
        exit 1
    fi
    nat_add=$("$bin" add --porcelain "$nat_tree" HEAD)
fi
nat_id=$(printf '%s' "$nat_add" | cut -f1)

plain_wt="$tmpdir/repo.plain-wt"
git worktree add --detach -q "$plain_wt" HEAD
nat_list_with_plain=$("$bin" list --porcelain)
assert_contains "$nat_list_with_plain" "$nat_tree" "snaptree list should include snaptree"
assert_not_contains "$nat_list_with_plain" "$plain_wt" "snaptree list should ignore plain git worktrees"
git worktree remove --force "$plain_wt"

nat_moved="$tmpdir/repo.native-moved"
git worktree move "$nat_tree" "$nat_moved"
moved_list=$("$bin" list --porcelain)
assert_contains "$moved_list" "$nat_moved" "list should reflect git worktree move"
assert_not_contains "$moved_list" "$nat_tree" "list should not show old path after move"

git worktree remove --force "$nat_moved"
if [ -d "$repo/.git/worktrees/$nat_id" ]; then
    printf 'FAIL: git worktree remove should delete worktree dir + snaptree sidecar\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- Reject invalid sidecar format or unknown keys ---
bad_fmt_tree="$tmpdir/repo.bad-fmt"
bad_fmt_id=$("$bin" add --porcelain "$bad_fmt_tree" HEAD | cut -f1)
printf 'format=2\ncreation_commit=%s\ncreated_at=2025-01-01T00:00:00Z\n' "$cold_commit" \
    > "$repo/.git/worktrees/$bad_fmt_id/snaptree"
assert_fail "list should reject unsupported format version" "$bin" list
printf 'format=1\ncreation_commit=%s\ncreated_at=2025-01-01T00:00:00Z\nunknown_key=val\n' "$cold_commit" \
    > "$repo/.git/worktrees/$bad_fmt_id/snaptree"
assert_fail "list should reject unknown sidecar key" "$bin" list
printf 'creation_commit=%s\n' "$cold_commit" \
    > "$repo/.git/worktrees/$bad_fmt_id/snaptree"
assert_fail "list should reject sidecar missing format" "$bin" list
rm -rf "$bad_fmt_tree" "$repo/.git/worktrees/$bad_fmt_id"
pass_count=$((pass_count + 1))

# --- Rollback guard: failed add keeps pre-existing directories ---
nonempty_dir="$tmpdir/preexisting-nonempty"
mkdir -p "$nonempty_dir"
printf 'keep me\n' > "$nonempty_dir/keep.txt"
assert_fail "add should fail on non-empty directory" "$bin" add "$nonempty_dir" HEAD
if [ ! -f "$nonempty_dir/keep.txt" ]; then
    printf 'FAIL: add failure must not delete pre-existing non-empty directory\n' >&2
    exit 1
fi
dup_tree="$tmpdir/repo.dup-guard"
"$bin" add "$dup_tree" HEAD >/dev/null
assert_fail "add should fail on already-registered snaptree" "$bin" add "$dup_tree" HEAD
if [ ! -f "$dup_tree/tracked.txt" ]; then
    printf 'FAIL: duplicate add failure must not delete existing snaptree\n' >&2
    exit 1
fi
"$bin" remove --force "$dup_tree" >/dev/null
pass_count=$((pass_count + 1))

# --- Locked worktree: failed remove fails cleanly ---
lock_tree="$tmpdir/repo.locked"
"$bin" add "$lock_tree" HEAD >/dev/null
git worktree lock "$lock_tree"
assert_fail "remove --force should fail on locked worktree" "$bin" remove --force "$lock_tree"
git worktree unlock "$lock_tree"
"$bin" remove --force "$lock_tree" >/dev/null
pass_count=$((pass_count + 1))

# --- Dirty guard: remove refuses untracked and staged files without --force ---
untracked_tree="$tmpdir/repo.untracked"
"$bin" add "$untracked_tree" HEAD >/dev/null
printf 'new work\n' > "$untracked_tree/untracked.txt"
assert_fail "remove should refuse snaptree with untracked files" "$bin" remove "$untracked_tree"
"$bin" remove --force "$untracked_tree" >/dev/null

empty_dir="$tmpdir/repo.empty-reuse"
mkdir -p "$empty_dir"
"$bin" add "$empty_dir" HEAD >/dev/null
if [ ! -f "$empty_dir/tracked.txt" ]; then
    printf 'FAIL: add should reuse empty existing directory\n' >&2
    exit 1
fi
printf 'staged\n' > "$empty_dir/staged.txt"
(cd "$empty_dir" && git add staged.txt)
assert_fail "remove should refuse snaptree with staged changes" "$bin" remove "$empty_dir"
"$bin" remove --force "$empty_dir" >/dev/null
pass_count=$((pass_count + 1))

# --- Prune expiration (--expire) ---
exp_tree="$tmpdir/repo.expire-test"
exp_add=$("$bin" add --porcelain "$exp_tree" HEAD)
exp_id=$(printf '%s' "$exp_add" | cut -f1)
rm -rf "$exp_tree"
exp_out_keep=$("$bin" prune --expire 1h --porcelain)
assert_not_contains "$exp_out_keep" "$exp_id" "prune --expire 1h should keep fresh orphan"
if [ ! -d "$repo/.git/worktrees/$exp_id" ]; then
    printf 'FAIL: prune --expire 1h should not delete fresh orphan\n' >&2
    exit 1
fi
exp_out_drop=$("$bin" prune --expire now --porcelain)
assert_contains "$exp_out_drop" "$exp_id" "prune --expire now should remove orphan"
if [ -d "$repo/.git/worktrees/$exp_id" ]; then
    printf 'FAIL: prune --expire now should delete orphan\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- Prune orphaned .wt-* temp worktree staging dirs ---
wt_orphan="$repo/.git/snaptrees/.wt-12345-deadbeef"
mkdir -p "$wt_orphan/leftover"
wt_dry=$("$bin" prune --dry-run --porcelain)
assert_contains "$wt_dry" "incomplete-worktree-tmp" "prune --dry-run should detect .wt-* orphan"
if [ ! -d "$wt_orphan" ]; then
    printf 'FAIL: prune --dry-run should not remove .wt-* orphan\n' >&2
    exit 1
fi
"$bin" prune >/dev/null
if [ -d "$wt_orphan" ]; then
    printf 'FAIL: prune should remove .wt-* orphan\n' >&2
    exit 1
fi
pass_count=$((pass_count + 1))

# --- Corrupt object aborts cache checkout without writing ready ---
printf 'corrupt test\n' > tracked.txt
git add tracked.txt
git commit -qm 'corrupt blob commit'
corrupt_commit=$(git rev-parse HEAD)
corrupt_blob=$(git rev-parse HEAD:tracked.txt)
corrupt_p1=$(printf '%.2s' "$corrupt_blob")
corrupt_p2=$(printf '%s' "$corrupt_blob" | cut -c3-)
corrupt_obj="$repo/.git/objects/$corrupt_p1/$corrupt_p2"
if [ -f "$corrupt_obj" ]; then
    mv "$corrupt_obj" "$corrupt_obj.bak"
    assert_fail "add should fail when checkout-index hits missing object" "$bin" add "$tmpdir/repo.corrupt" "$corrupt_commit"
    if [ -f "$repo/.git/snaptrees/cache/$corrupt_commit/ready" ]; then
        printf 'FAIL: failed cache checkout must not write ready marker\n' >&2
        mv "$corrupt_obj.bak" "$corrupt_obj"
        exit 1
    fi
    mv "$corrupt_obj.bak" "$corrupt_obj"
    pass_count=$((pass_count + 1))
fi

# --- list -v shows creation commit ---
v_tree="$tmpdir/repo.verbose-check"
"$bin" add "$v_tree" HEAD >/dev/null
(cd "$v_tree" && printf 'v\n' >> tracked.txt && git add tracked.txt && git commit -qm 'advance')
v_list=$("$bin" list -v)
assert_contains "$v_list" "creation commit:" "list -v should show creation commit when HEAD advanced"
"$bin" remove --force "$v_tree" >/dev/null
pass_count=$((pass_count + 1))

# --- Default warming, --include-dirty, and --clean ---
printf '/ignored-dir/\n/.env\n/apps/*/node_modules/\n' > .gitignore
printf 'to-be-deleted\n' > doomed.txt
git add .gitignore doomed.txt
git commit -qm 'setup warm test'
mkdir -p ignored-dir apps/web/node_modules
printf 'built artifact\n' > ignored-dir/out.bin
printf 'SECRET=1\n' > .env
printf 'pkg\n' > apps/web/node_modules/index.js
printf 'note\n' > untracked-note.txt
printf 'dirty edit\n' >> tracked.txt
printf 'staged new\n' > staged-new.txt
git add staged-new.txt
rm -f doomed.txt

# 1. Default add: copies untracked + ignored, leaves tracked clean
warm_def="$tmpdir/repo.warm-default"
"$bin" add "$warm_def" HEAD >/dev/null
if [ ! -f "$warm_def/ignored-dir/out.bin" ] || [ ! -f "$warm_def/.env" ] || \
   [ ! -f "$warm_def/apps/web/node_modules/index.js" ] || [ ! -f "$warm_def/untracked-note.txt" ]; then
    printf 'FAIL: default add should copy untracked and ignored files/dirs\n' >&2
    exit 1
fi
if grep -F 'dirty edit' "$warm_def/tracked.txt" >/dev/null 2>&1; then
    printf 'FAIL: default add should not include dirty tracked edits\n' >&2
    exit 1
fi
if [ ! -f "$warm_def/doomed.txt" ] || [ -e "$warm_def/staged-new.txt" ]; then
    printf 'FAIL: default add should keep tracked files at commit state\n' >&2
    exit 1
fi
"$bin" remove --force "$warm_def" >/dev/null
pass_count=$((pass_count + 1))

# 2. --include-dirty: copies dirty tracked (M, A, D) + untracked + ignored
warm_dirty="$tmpdir/repo.warm-dirty"
"$bin" add --include-dirty "$warm_dirty" HEAD >/dev/null
if ! grep -F 'dirty edit' "$warm_dirty/tracked.txt" >/dev/null 2>&1; then
    printf 'FAIL: --include-dirty should copy modified tracked file\n' >&2
    exit 1
fi
if [ ! -f "$warm_dirty/staged-new.txt" ]; then
    printf 'FAIL: --include-dirty should copy staged new tracked file\n' >&2
    exit 1
fi
if [ -e "$warm_dirty/doomed.txt" ]; then
    printf 'FAIL: --include-dirty should propagate deleted tracked file\n' >&2
    exit 1
fi
if [ ! -f "$warm_dirty/ignored-dir/out.bin" ] || [ ! -f "$warm_dirty/untracked-note.txt" ]; then
    printf 'FAIL: --include-dirty should also copy untracked/ignored files\n' >&2
    exit 1
fi
"$bin" remove --force "$warm_dirty" >/dev/null
pass_count=$((pass_count + 1))

# 3. --clean: copies nothing extra
warm_clean="$tmpdir/repo.warm-clean"
"$bin" add --clean "$warm_clean" HEAD >/dev/null
if [ -e "$warm_clean/ignored-dir" ] || [ -e "$warm_clean/.env" ] || \
   [ -e "$warm_clean/untracked-note.txt" ] || [ -e "$warm_clean/staged-new.txt" ]; then
    printf 'FAIL: --clean should not copy untracked, ignored, or dirty files\n' >&2
    exit 1
fi
"$bin" remove --force "$warm_clean" >/dev/null
pass_count=$((pass_count + 1))

# 4. Failed add preserves pre-existing empty directory and rejects symlink to empty dir
keep_empty="$tmpdir/repo.keep-empty"
mkdir -p "$keep_empty"
assert_fail "add should fail on invalid revision with empty dir" "$bin" add "$keep_empty" no-such-revision-xyz
if [ ! -d "$keep_empty" ]; then
    printf 'FAIL: failed add must preserve pre-existing empty directory\n' >&2
    exit 1
fi
sym_empty="$tmpdir/repo.sym-empty"
ln -s "$keep_empty" "$sym_empty"
assert_fail "add should reject symlink to empty directory" "$bin" add "$sym_empty" HEAD
if [ ! -L "$sym_empty" ] || [ ! -d "$keep_empty" ]; then
    printf 'FAIL: rejected symlink add must leave symlink and target intact\n' >&2
    exit 1
fi
rm -f "$sym_empty"
rmdir "$keep_empty"
pass_count=$((pass_count + 1))

# 4c. Untracked and dangling symlinks are preserved as symlinks (not dereferenced)
ln -s tracked.txt untracked-link
ln -s does-not-exist dangling-link
sym_wt="$tmpdir/repo.sym-preserve"
"$bin" add "$sym_wt" HEAD >/dev/null
if [ ! -L "$sym_wt/untracked-link" ] || [ ! -L "$sym_wt/dangling-link" ]; then
    printf 'FAIL: untracked and dangling symlinks should be cloned as symlinks\n' >&2
    exit 1
fi
"$bin" remove --force "$sym_wt" >/dev/null
rm -f untracked-link dangling-link
pass_count=$((pass_count + 1))

# 5. Creating a snaptree inside the main repo does not recurse into itself
nested_st="$repo/.nested-snaptree-test"
"$bin" add "$nested_st" HEAD >/dev/null
if [ -e "$nested_st/.nested-snaptree-test" ]; then
    printf 'FAIL: nested snaptree should not clone itself\n' >&2
    exit 1
fi
"$bin" remove --force "$nested_st" >/dev/null
pass_count=$((pass_count + 1))

# Restore main repo clean state
git checkout -- tracked.txt doomed.txt
git reset -q HEAD staged-new.txt
rm -rf ignored-dir .env apps untracked-note.txt staged-new.txt

# --- Branch handling (matching git worktree) & list branch reporting ---
def_br_tree="$tmpdir/auto-branch-1"
def_br_out=$("$bin" add "$def_br_tree")
assert_contains "$def_br_out" "branch: auto-branch-1" "default add should report created branch"
def_br_head=$(cd "$def_br_tree" && git symbolic-ref HEAD)
if [ "$def_br_head" != "refs/heads/auto-branch-1" ]; then
    printf 'FAIL: expected refs/heads/auto-branch-1, got %s\n' "$def_br_head" >&2
    exit 1
fi
def_br_list=$("$bin" list)
assert_contains "$def_br_list" "[auto-branch-1]" "list should show attached branch name"
assert_not_contains "$def_br_list" "(detached HEAD)" "list should not show detached HEAD for branch snaptree"
def_br_porc=$("$bin" list --porcelain)
assert_contains "$def_br_porc" "branch refs/heads/auto-branch-1" "list --porcelain should emit branch ref"
assert_not_contains "$def_br_porc" "detached" "list --porcelain should not emit detached for branch snaptree"
assert_fail "default add should fail when basename branch already exists" "$bin" add "$tmpdir/other/auto-branch-1"
if [ -e "$tmpdir/other/auto-branch-1" ]; then
    printf 'FAIL: failed default add should clean up target dir\n' >&2
    exit 1
fi
"$bin" remove --force "$def_br_tree" >/dev/null
git branch -D auto-branch-1 >/dev/null
pass_count=$((pass_count + 1))

b_tree="$tmpdir/wt-b-flag"
"$bin" add -b feat-b "$b_tree" HEAD >/dev/null
if [ "$(cd "$b_tree" && git symbolic-ref --short HEAD)" != "feat-b" ]; then
    printf 'FAIL: -b should check out new branch feat-b\n' >&2
    exit 1
fi
assert_fail "-b should fail when branch already exists" "$bin" add -b feat-b "$tmpdir/wt-b-dup" HEAD
"$bin" remove --force "$b_tree" >/dev/null
b_reset_tree="$tmpdir/wt-B-flag"
"$bin" add -B feat-b "$b_reset_tree" HEAD~1 >/dev/null
if [ "$(cd "$b_reset_tree" && git rev-parse HEAD)" != "$(git rev-parse HEAD~1)" ]; then
    printf 'FAIL: -B should reset branch to requested commit\n' >&2
    exit 1
fi
if [ "$(cd "$b_reset_tree" && git symbolic-ref --short HEAD)" != "feat-b" ]; then
    printf 'FAIL: -B should attach HEAD to feat-b\n' >&2
    exit 1
fi
"$bin" remove --force "$b_reset_tree" >/dev/null
pass_count=$((pass_count + 1))

exist_tree="$tmpdir/wt-existing"
"$bin" add "$exist_tree" feat-b >/dev/null
if [ "$(cd "$exist_tree" && git symbolic-ref --short HEAD)" != "feat-b" ]; then
    printf 'FAIL: add <path> <branch> should check out existing branch\n' >&2
    exit 1
fi
assert_fail "checking out branch already in use should fail without -f" "$bin" add "$tmpdir/wt-existing-dup" feat-b
force_tree="$tmpdir/wt-existing-force"
"$bin" add -f "$force_tree" feat-b >/dev/null
if [ "$(cd "$force_tree" && git symbolic-ref --short HEAD)" != "feat-b" ]; then
    printf 'FAIL: add -f <path> <branch> should force checkout branch\n' >&2
    exit 1
fi
"$bin" remove --force "$force_tree" >/dev/null
"$bin" remove --force "$exist_tree" >/dev/null
git branch -D feat-b >/dev/null
pass_count=$((pass_count + 1))

git branch det-target HEAD >/dev/null
det_tree="$tmpdir/wt-detach"
"$bin" add -d "$det_tree" det-target >/dev/null
if (cd "$det_tree" && git symbolic-ref -q HEAD >/dev/null 2>&1); then
    printf 'FAIL: -d should detach HEAD even when given a branch name\n' >&2
    exit 1
fi
det_list=$("$bin" list)
assert_contains "$det_list" "(detached HEAD)" "list should show detached HEAD after -d"
(cd "$det_tree" && git checkout -qb switched-in-place)
sw_list=$("$bin" list)
assert_contains "$sw_list" "[switched-in-place]" "list should reflect branch created inside snaptree"
sw_porc=$("$bin" list --porcelain)
assert_contains "$sw_porc" "branch refs/heads/switched-in-place" "list --porcelain should reflect branch created inside snaptree"
"$bin" remove --force "$det_tree" >/dev/null
git branch -D det-target switched-in-place >/dev/null
pass_count=$((pass_count + 1))

bare_remote="$tmpdir/origin.git"
git clone -q --bare "$repo" "$bare_remote"
git remote add origin "$bare_remote"
git --git-dir="$bare_remote" branch remote-only HEAD >/dev/null
git fetch -q origin
assert_fail "without --guess-remote, remote-only branch should fail" "$bin" add "$tmpdir/wt-no-dwim" remote-only
assert_fail "--no-guess-remote should not match remote-only branch" "$bin" add --no-guess-remote "$tmpdir/wt-no-dwim" remote-only
dwim_tree="$tmpdir/wt-dwim"
"$bin" add --guess-remote "$dwim_tree" remote-only >/dev/null
if [ "$(cd "$dwim_tree" && git symbolic-ref --short HEAD)" != "remote-only" ]; then
    printf 'FAIL: --guess-remote should create local tracking branch\n' >&2
    exit 1
fi
dwim_up=$(cd "$dwim_tree" && git rev-parse --abbrev-ref --symbolic-full-name '@{upstream}')
if [ "$dwim_up" != "origin/remote-only" ]; then
    printf 'FAIL: --guess-remote should track origin/remote-only, got %s\n' "$dwim_up" >&2
    exit 1
fi
"$bin" remove --force "$dwim_tree" >/dev/null
git branch -D remote-only >/dev/null

nt_tree="$tmpdir/wt-notrack"
"$bin" add -b feat-notrack --no-track "$nt_tree" origin/remote-only >/dev/null
if (cd "$nt_tree" && git rev-parse --abbrev-ref --symbolic-full-name '@{upstream}' >/dev/null 2>&1); then
    printf 'FAIL: --no-track should not configure upstream\n' >&2
    exit 1
fi
"$bin" remove --force "$nt_tree" >/dev/null
git branch -D feat-notrack >/dev/null
git remote remove origin
pass_count=$((pass_count + 1))

# --- Prune --expire=now, corrupt-sidecar cache safety, and remove trailing slash ---
ts_tree="$tmpdir/repo.trailing-slash"
"$bin" add "$ts_tree" HEAD >/dev/null
rm -rf "$ts_tree"
"$bin" remove --force "$ts_tree/" >/dev/null
pass_count=$((pass_count + 1))

eq_tree="$tmpdir/repo.expire-eq"
eq_id=$("$bin" add --porcelain "$eq_tree" HEAD | cut -f1)
rm -rf "$eq_tree"
eq_out=$("$bin" prune --expire=now --porcelain)
assert_contains "$eq_out" "$eq_id" "prune --expire=now should remove orphan"
pass_count=$((pass_count + 1))

safe_commit=$(git rev-parse HEAD)
safe_tree="$tmpdir/repo.safe-cache"
safe_id=$("$bin" add --porcelain "$safe_tree" "$safe_commit" | cut -f1)
printf 'format=99\ncreation_commit=%s\n' "$safe_commit" > "$repo/.git/worktrees/$safe_id/snaptree"
assert_fail "prune should exit non-zero on unreadable/unsupported sidecar" "$bin" prune
if [ ! -d "$repo/.git/snaptrees/cache/$safe_commit" ]; then
    printf 'FAIL: prune must not delete commit cache when a sidecar fails to load\n' >&2
    exit 1
fi
rm -rf "$safe_tree" "$repo/.git/worktrees/$safe_id"
"$bin" prune >/dev/null
pass_count=$((pass_count + 1))

# --- Differing tracked files get mtime bumped to prevent stale builds (t_cache < t_build) ---
printf 'committed-v1\n' > mtime-diff.txt
printf 'unchanged-v1\n' > mtime-same.txt
printf 'hidden-v1\n' > mtime-hidden.txt
git add mtime-diff.txt mtime-same.txt mtime-hidden.txt
git commit -qm 'mtime bump test'
mtime_commit=$(git rev-parse HEAD)

# Populate cache at t_cache
mt_seed="$tmpdir/repo.mt-seed"
"$bin" add "$mt_seed" "$mtime_commit" >/dev/null
"$bin" remove --force "$mt_seed" >/dev/null

# Wait so edits and subsequent add are strictly newer than t_cache
sleep 1
printf 'dirty-v2\n' > mtime-diff.txt
git update-index --assume-unchanged mtime-hidden.txt
printf 'hidden-dirty-v2\n' > mtime-hidden.txt
sleep 1

mt_bump="$tmpdir/repo.mt-bump"
"$bin" add "$mt_bump" "$mtime_commit" >/dev/null
if [ ! "$mt_bump/mtime-diff.txt" -nt "$repo/mtime-diff.txt" ]; then
    printf 'FAIL: differing file mtime should be bumped newer than dirty repo file\n' >&2
    exit 1
fi
if [ ! "$mt_bump/mtime-hidden.txt" -nt "$repo/mtime-hidden.txt" ]; then
    printf 'FAIL: assume-unchanged file mtime should be bumped newer than repo file\n' >&2
    exit 1
fi
if [ "$mt_bump/mtime-same.txt" -nt "$repo/mtime-same.txt" ] && [ "$mt_bump/mtime-same.txt" -nt "$repo/.git/snaptrees/cache/$mtime_commit/root/mtime-same.txt" ]; then
    printf 'FAIL: unchanged file should not be bumped unnecessarily\n' >&2
    exit 1
fi
"$bin" remove --force "$mt_bump" >/dev/null

mt_clean="$tmpdir/repo.mt-clean"
"$bin" add --clean "$mt_clean" "$mtime_commit" >/dev/null
if [ "$mt_clean/mtime-diff.txt" -nt "$repo/mtime-diff.txt" ]; then
    printf 'FAIL: --clean should not bump mtimes from main repo\n' >&2
    exit 1
fi
"$bin" remove --force "$mt_clean" >/dev/null

git update-index --no-assume-unchanged mtime-hidden.txt
git checkout -- mtime-diff.txt mtime-hidden.txt
"$bin" prune >/dev/null
pass_count=$((pass_count + 1))

# --- Unchanged tracked files sync mtime from main repo (cold cache: t_cache > t_build) ---
sleep 1
mt_cold="$tmpdir/repo.mt-cold"
"$bin" add "$mt_cold" "$mtime_commit" >/dev/null
if [ "$mt_cold/mtime-same.txt" -nt "$repo/mtime-same.txt" ] || \
   [ "$repo/mtime-same.txt" -nt "$mt_cold/mtime-same.txt" ]; then
    printf 'FAIL: unchanged file mtime should match main repo on cold cache\n' >&2
    exit 1
fi
if [ ! "$repo/.git/snaptrees/cache/$mtime_commit/root/mtime-same.txt" -nt "$mt_cold/mtime-same.txt" ]; then
    printf 'FAIL: synced file mtime should be older than newly created cache file\n' >&2
    exit 1
fi
"$bin" remove --force "$mt_cold" >/dev/null

mt_cold_clean="$tmpdir/repo.mt-cold-clean"
"$bin" add --clean "$mt_cold_clean" "$mtime_commit" >/dev/null
if [ ! "$mt_cold_clean/mtime-same.txt" -nt "$repo/mtime-same.txt" ]; then
    printf 'FAIL: --clean should keep cache mtime instead of syncing from main repo\n' >&2
    exit 1
fi
"$bin" remove --force "$mt_cold_clean" >/dev/null

printf 'dirty-keep-mtime\n' > mtime-diff.txt
mt_inc_dirty="$tmpdir/repo.mt-inc-dirty"
"$bin" add --include-dirty "$mt_inc_dirty" "$mtime_commit" >/dev/null
if [ "$mt_inc_dirty/mtime-diff.txt" -nt "$repo/mtime-diff.txt" ] || \
   [ "$repo/mtime-diff.txt" -nt "$mt_inc_dirty/mtime-diff.txt" ]; then
    printf 'FAIL: --include-dirty should preserve repo mtime on copied dirty file\n' >&2
    exit 1
fi
"$bin" remove --force "$mt_inc_dirty" >/dev/null
git checkout -- mtime-diff.txt
"$bin" prune >/dev/null
pass_count=$((pass_count + 1))

printf 'All %d smoke tests passed.\n' "$pass_count"
