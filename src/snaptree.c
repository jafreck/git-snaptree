#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "cli.h"
#include "git.h"
#include "state.h"
#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int snaptree_add(const struct snaptree_command *command, FILE *out, FILE *err);
static int snaptree_list(const struct snaptree_command *command, FILE *out, FILE *err);
static int snaptree_remove(const struct snaptree_command *command, FILE *out, FILE *err);
static int snaptree_prune(const struct snaptree_command *command, FILE *out, FILE *err);

static const char *strip_heads_prefix(const char *ref) {
    if (ref != NULL && strncmp(ref, "refs/heads/", 11) == 0) {
        return ref + 11;
    }
    return ref;
}

/* --- snaptree_execute --- */

int snaptree_execute(const struct snaptree_command *command, FILE *out, FILE *err) {
    switch (command->type) {
        case SNAPTREE_COMMAND_HELP:
            snaptree_print_help(out);
            return 0;
        case SNAPTREE_COMMAND_VERSION:
            snaptree_print_version(out);
            return 0;
        case SNAPTREE_COMMAND_ADD:
            return snaptree_add(command, out, err);
        case SNAPTREE_COMMAND_LIST:
            return snaptree_list(command, out, err);
        case SNAPTREE_COMMAND_REMOVE:
            return snaptree_remove(command, out, err);
        case SNAPTREE_COMMAND_PRUNE:
            return snaptree_prune(command, out, err);
    }

    fprintf(err, "unsupported command\n");
    return 1;
}

/* --- snaptree_add --- */

static int snaptree_add(const struct snaptree_command *command, FILE *out, FILE *err) {
    struct repo_context repo;
    struct snaptree_state state;
    struct worktree_branch_opts branch_opts;
    char *base_commit = NULL;
    char *snaptree_dir = NULL;
    char *snaptree_id = NULL;
    char *wt_gitdir = NULL;
    char *branch_ref = NULL;
    char *check_branch_name = NULL;
    char *sidecar_path = NULL;
    char *cache_root = NULL;
    char *cache_index = NULL;
    int warm_ignored = 1;
    int include_dirty = 0;
    int dwim_matched = 0;
    int remove_empty_before_clone = 0;
    int rollback_delete_branch = 0;
    int worktree_created = 0;
    int snaptree_dir_created = 0;
    int status = 1;

    memset(&repo, 0, sizeof(repo));
    memset(&branch_opts, 0, sizeof(branch_opts));
    init_snaptree_state(&state);

    if (read_control_repo_context(&repo, err) != 0) {
        goto cleanup;
    }

    if (command->base != NULL && !command->detach &&
        command->new_branch == NULL && command->reset_branch == NULL &&
        command->guess_remote >= 0) {
        if (resolve_commit_or_dwim(repo.root, command->base, command->guess_remote,
                                   &base_commit, &dwim_matched, err) != 0) {
            goto cleanup;
        }
    } else if (resolve_commit(repo.root, command->base != NULL ? command->base : "HEAD", &base_commit, err) != 0) {
        goto cleanup;
    }

    {
        char *trimmed_path = xstrdup(command->path);
        if (trimmed_path != NULL) {
            size_t tlen = strlen(trimmed_path);
            while (tlen > 1 && trimmed_path[tlen - 1] == '/') {
                trimmed_path[--tlen] = '\0';
            }
            if (is_symlink(trimmed_path)) {
                fprintf(err, "snaptree path `%s` must not be a symbolic link\n", command->path);
                free(trimmed_path);
                goto cleanup;
            }
            free(trimmed_path);
        }
    }

    snaptree_dir = absolute_path(command->path);
    if (snaptree_dir == NULL) {
        fprintf(err, "failed to resolve snaptree path\n");
        goto cleanup;
    }

    if (load_state_by_path(repo.gitdir, snaptree_dir, &state, NULL) == 0) {
        fprintf(err, "snaptree already exists at `%s`\n", snaptree_dir);
        goto cleanup;
    }
    free_snaptree_state(&state);
    init_snaptree_state(&state);

    if (path_exists(snaptree_dir)) {
        if (!is_real_directory(snaptree_dir) || !is_empty_directory(snaptree_dir)) {
            fprintf(err, "snaptree path `%s` must not already contain files\n", snaptree_dir);
            goto cleanup;
        }
        /* Defer removing the empty directory until config and cache succeed */
        remove_empty_before_clone = 1;
    }

    include_dirty = command->include_dirty;
    warm_ignored = !command->clean;

    if (ensure_cache_snapshot(repo.gitdir, base_commit, &cache_root, &cache_index, err) != 0) {
        goto cleanup;
    }

    if (remove_empty_before_clone) {
        /* Remove empty directory so clone_tree() can create it via clonefile */
        if (rmdir(snaptree_dir) != 0) {
            fprintf(err, "failed to prepare snaptree path `%s`: %s\n", snaptree_dir, strerror(errno));
            goto cleanup;
        }
    }

    if (clone_tree(cache_root, snaptree_dir, command->require_cow, err) != 0) {
        goto cleanup;
    }
    snaptree_dir_created = 1;

    branch_opts.base_spec = command->base;
    branch_opts.new_branch = command->new_branch;
    branch_opts.reset_branch = command->reset_branch;
    branch_opts.detach = command->detach;
    branch_opts.force = command->force;
    branch_opts.track = command->track;
    branch_opts.guess_remote = command->guess_remote;

    if (command->new_branch != NULL) {
        check_branch_name = xstrdup(command->new_branch);
    } else if (command->base == NULL && command->reset_branch == NULL && !command->detach) {
        check_branch_name = path_basename(snaptree_dir);
    } else if (dwim_matched) {
        check_branch_name = xstrdup(command->base);
    }
    if (check_branch_name != NULL && !branch_ref_exists(repo.root, check_branch_name)) {
        rollback_delete_branch = 1;
    }

    if (create_native_worktree(repo.root,
                               repo.gitdir,
                               snaptree_dir,
                               base_commit,
                               cache_index,
                               &branch_opts,
                               rollback_delete_branch,
                               &snaptree_id,
                               &wt_gitdir,
                               err) != 0) {
        goto cleanup;
    }
    worktree_created = 1;
    (void) read_head_branch_from_gitdir(wt_gitdir, &branch_ref);

    sidecar_path = join_path(wt_gitdir, "snaptree");
    if (sidecar_path == NULL) {
        fprintf(err, "failed to allocate snaptree paths\n");
        goto cleanup;
    }

    if (warm_ignored) {
        if (sync_mtimes_from_repo(repo.root, snaptree_dir, base_commit, err) != 0) {
            goto cleanup;
        }
    }

    if (include_dirty) {
        if (apply_dirty_from_repo(repo.root, snaptree_dir, command->require_cow, err) != 0) {
            goto cleanup;
        }
    }

    if (warm_ignored) {
        if (copy_untracked_from_repo(repo.root, snaptree_dir, command->require_cow, err) != 0) {
            goto cleanup;
        }
    }

    state.id = xstrdup(snaptree_id);
    state.path = xstrdup(snaptree_dir);
    state.repo_gitdir = xstrdup(repo.gitdir);
    state.creation_commit = xstrdup(base_commit);
    if (state.id == NULL || state.path == NULL || state.repo_gitdir == NULL ||
        state.creation_commit == NULL) {
        fprintf(err, "failed to allocate snaptree metadata\n");
        goto cleanup;
    }

    if (write_state_file(sidecar_path, &state, err) != 0) {
        goto cleanup;
    }

    if (command->porcelain) {
        fprintf(out, "%s\t%s\t%s\n",
                snaptree_id,
                snaptree_dir,
                base_commit);
    } else {
        fprintf(out,
                "Created snaptree `%s` at `%s`.\n"
                "  commit: %s\n",
                snaptree_id,
                snaptree_dir,
                base_commit);
        if (branch_ref != NULL) {
            fprintf(out, "  branch: %s\n", strip_heads_prefix(branch_ref));
        }
    }
    status = 0;

cleanup:
    if (status != 0) {
        if (worktree_created && snaptree_dir != NULL && path_exists(snaptree_dir)) {
            struct command_result rm_res;
            char *rm_argv[] = { "git", "-C", repo.root, "worktree", "remove", "--force", snaptree_dir, NULL };
            memset(&rm_res, 0, sizeof(rm_res));
            (void) run_command_capture(NULL, NULL, 0, rm_argv, &rm_res);
            free(rm_res.output);
        }
        if (worktree_created && wt_gitdir != NULL && path_exists(wt_gitdir)) {
            remove_tree(wt_gitdir);
        }
        if (worktree_created && rollback_delete_branch && branch_ref != NULL) {
            (void) delete_branch_ref(repo.root, branch_ref);
        }
        if (snaptree_dir_created && snaptree_dir != NULL && path_exists(snaptree_dir)) {
            remove_tree(snaptree_dir);
        }
    }
    free(base_commit);
    free(cache_root);
    free(cache_index);
    free(snaptree_dir);
    free(snaptree_id);
    free(wt_gitdir);
    free(branch_ref);
    free(check_branch_name);
    free(sidecar_path);
    free_repo_context(&repo);
    free_snaptree_state(&state);
    return status;
}

/* --- snaptree_list --- */

struct list_entry {
    struct snaptree_state state;
    char *head;
    char *branch;
};

static int snaptree_list(const struct snaptree_command *command, FILE *out, FILE *err) {
    struct repo_context repo;
    struct strlist ids;
    struct list_entry *rows = NULL;
    size_t count = 0;
    size_t i;
    int status = 1;

    memset(&repo, 0, sizeof(repo));
    strlist_init(&ids);

    if (read_control_repo_context(&repo, err) != 0) {
        goto cleanup;
    }

    if (list_snaptree_ids(repo.gitdir, &ids, err) != 0) {
        goto cleanup;
    }

    if (ids.count > 0) {
        rows = calloc(ids.count, sizeof(*rows));
        if (rows == NULL) {
            fprintf(err, "failed to allocate list buffers\n");
            goto cleanup;
        }
    }

    for (i = 0; i < ids.count; i++) {
        init_snaptree_state(&rows[count].state);
        if (load_snaptree_by_id(repo.gitdir, ids.items[i], &rows[count].state, err) != 0) {
            free_snaptree_state(&rows[count].state);
            goto cleanup;
        }

        if (rows[count].state.path == NULL ||
            current_head_commit(rows[count].state.path, &rows[count].head, NULL) != 0) {
            rows[count].head = xstrdup("missing");
        } else {
            char *wt_gitdir = worktree_gitdir_path(repo.gitdir, rows[count].state.id);
            if (wt_gitdir != NULL) {
                (void) read_head_branch_from_gitdir(wt_gitdir, &rows[count].branch);
                free(wt_gitdir);
            }
        }
        count++;
    }

    if (command->porcelain) {
        for (i = 0; i < count; i++) {
            const struct snaptree_state *st = &rows[i].state;
            fprintf(out, "worktree %s\n", st->path != NULL ? st->path : "missing");
            fprintf(out, "HEAD %s\n", rows[i].head != NULL ? rows[i].head : "missing");
            if (rows[i].branch != NULL) {
                fprintf(out, "branch %s\n", rows[i].branch);
            } else {
                fprintf(out, "detached\n");
            }
            fprintf(out, "\n");
        }
    } else {
        size_t max_path_len = 0;
        for (i = 0; i < count; i++) {
            const char *p = rows[i].state.path != NULL ? rows[i].state.path : "missing";
            size_t len = strlen(p);
            if (len > max_path_len) {
                max_path_len = len;
            }
        }

        for (i = 0; i < count; i++) {
            const struct snaptree_state *st = &rows[i].state;
            const char *p = st->path != NULL ? st->path : "missing";
            const char *h = rows[i].head != NULL ? rows[i].head : "missing";

            if (rows[i].branch != NULL) {
                fprintf(out, "%-*s  %.7s [%s]\n",
                        (int) max_path_len, p, h, strip_heads_prefix(rows[i].branch));
            } else {
                fprintf(out, "%-*s  %.7s (detached HEAD)\n",
                        (int) max_path_len, p, h);
            }

            if (command->verbose) {
                if (st->creation_commit != NULL && strcmp(st->creation_commit, h) != 0) {
                    fprintf(out, "  creation commit: %.7s\n", st->creation_commit);
                }
            }
        }
    }

    status = 0;

cleanup:
    if (rows != NULL) {
        for (i = 0; i < count; i++) {
            free_snaptree_state(&rows[i].state);
            free(rows[i].head);
            free(rows[i].branch);
        }
        free(rows);
    }
    strlist_free(&ids);
    free_repo_context(&repo);
    return status;
}

/* --- snaptree_remove --- */

static int check_clean_worktree(const char *path, FILE *err) {
    struct command_result res;
    char *argv[] = {
        "git", "-C", (char *) path,
        "status", "--porcelain=v1", "-z", "--untracked-files=normal", NULL
    };
    size_t pos = 0;
    int has_unstaged = 0;
    int has_staged = 0;
    int has_untracked = 0;

    memset(&res, 0, sizeof(res));
    if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
        fprintf(err, "failed to check snaptree status for `%s`: %s",
                path,
                (res.output != NULL && res.output[0] != '\0') ? res.output : "git status failed\n");
        free(res.output);
        return 1;
    }

    while (pos < res.length) {
        const char *entry = res.output + pos;
        size_t len = strlen(entry);
        pos += len + 1;

        if (len < 2) {
            continue;
        }
        if (entry[0] == '?' && entry[1] == '?') {
            has_untracked = 1;
        } else {
            if (entry[1] != ' ') {
                has_unstaged = 1;
            }
            if (entry[0] != ' ') {
                has_staged = 1;
            }
            if ((entry[0] == 'R' || entry[0] == 'C' || entry[1] == 'R' || entry[1] == 'C') &&
                pos < res.length) {
                pos += strlen(res.output + pos) + 1;
            }
        }
    }

    free(res.output);

    if (has_unstaged) {
        fprintf(err, "snaptree `%s` has uncommitted changes (use --force to override)\n", path);
        return 1;
    }
    if (has_staged) {
        fprintf(err, "snaptree `%s` has staged changes (use --force to override)\n", path);
        return 1;
    }
    if (has_untracked) {
        fprintf(err, "snaptree `%s` has untracked files (use --force to override)\n", path);
        return 1;
    }
    return 0;
}

static int snaptree_remove(const struct snaptree_command *command, FILE *out, FILE *err) {
    struct repo_context repo;
    struct snaptree_state state;
    char *wt_gitdir = NULL;
    int status = 1;

    memset(&repo, 0, sizeof(repo));
    init_snaptree_state(&state);

    if (read_control_repo_context(&repo, err) != 0) {
        goto cleanup;
    }

    if (load_state_by_path(repo.gitdir, command->path, &state, err) != 0) {
        goto cleanup;
    }

    wt_gitdir = worktree_gitdir_path(state.repo_gitdir, state.id);
    if (wt_gitdir == NULL) {
        fprintf(err, "failed to resolve worktree gitdir path\n");
        goto cleanup;
    }

    if (!command->force && state.path != NULL && path_exists(state.path)) {
        if (check_clean_worktree(state.path, err) != 0) {
            goto cleanup;
        }
    }

    if (state.path != NULL && path_exists(state.path)) {
        struct command_result rm_res;
        char *rm_argv[] = { "git", "-C", repo.root, "worktree", "remove", "--force", state.path, NULL };
        memset(&rm_res, 0, sizeof(rm_res));
        if (run_command_capture(NULL, NULL, 0, rm_argv, &rm_res) != 0 || rm_res.exit_code != 0) {
            fprintf(err, "%s", rm_res.output != NULL ? rm_res.output : "failed to remove worktree\n");
            free(rm_res.output);
            goto cleanup;
        }
        free(rm_res.output);
    } else if (path_exists(wt_gitdir)) {
        if (remove_tree(wt_gitdir) != 0) {
            fprintf(err, "failed to remove worktree gitdir `%s`: %s\n", wt_gitdir, strerror(errno));
            goto cleanup;
        }
    }

    if (command->porcelain) {
        fprintf(out, "removed\t%s\t%s\n",
                state.id,
                state.path != NULL ? state.path : "");
    } else {
        fprintf(out, "Removed snaptree `%s`.\n", state.path != NULL ? state.path : state.id);
    }
    status = 0;

cleanup:
    free(wt_gitdir);
    free_snaptree_state(&state);
    free_repo_context(&repo);
    return status;
}

/* --- snaptree_prune --- */

static void print_prune_event(FILE *out,
                              const struct snaptree_command *command,
                              const char *kind,
                              const char *name,
                              const char *detail) {
    if (command->porcelain) {
        fprintf(out, "%s\t%s\t%s\t%s\n",
                kind,
                command->dry_run ? "would-prune" : "pruned",
                name,
                detail != NULL ? detail : "");
        return;
    }

    if (!command->verbose && !command->dry_run) {
        return;
    }

    if (strcmp(kind, "incomplete-cache") == 0) {
        fprintf(out, "prune incomplete cache: %s\n", name);
    } else if (strcmp(kind, "incomplete-worktree-tmp") == 0) {
        fprintf(out, "prune incomplete worktree tmp: %s\n", name);
    } else if (strcmp(kind, "orphan-snaptree") == 0) {
        fprintf(out, "prune orphaned snaptree: %s (path gone: %s)\n", name, detail);
    } else if (strcmp(kind, "stale-cache") == 0) {
        fprintf(out, "prune stale cache: %s\n", name);
    } else {
        fprintf(out, "prune %s: %s\n", kind, name);
    }
}

static void prune_entry(FILE *out,
                        FILE *err,
                        const struct snaptree_command *command,
                        const char *kind,
                        const char *name,
                        const char *detail,
                        const char *target_path,
                        int *prune_errors) {
    if (!command->dry_run && target_path != NULL && path_exists(target_path)) {
        if (remove_tree(target_path) != 0) {
            fprintf(err, "failed to prune `%s`: %s\n", target_path, strerror(errno));
            *prune_errors = 1;
            return;
        }
    }
    print_prune_event(out, command, kind, name, detail);
}

static int is_entry_expired(const char *primary_path,
                            const char *fallback_path,
                            time_t now,
                            long expire_seconds) {
    struct stat st_info;

    if (expire_seconds < 0) {
        return 1;
    }
    if (primary_path != NULL && stat(primary_path, &st_info) == 0) {
        return (now - st_info.st_mtime) >= expire_seconds;
    }
    if (fallback_path != NULL && stat(fallback_path, &st_info) == 0) {
        return (now - st_info.st_mtime) >= expire_seconds;
    }
    return 0;
}

static int snaptree_prune(const struct snaptree_command *command, FILE *out, FILE *err) {
    struct repo_context repo;
    struct strlist entries;
    struct strlist active_commits;
    long expire_seconds = command->has_expire ? command->expire_seconds : -1;
    time_t now = time(NULL);
    size_t i;
    int skip_stale_cache_prune = 0;
    int prune_errors = 0;
    int status = 1;

    memset(&repo, 0, sizeof(repo));
    strlist_init(&entries);
    strlist_init(&active_commits);

    if (read_control_repo_context(&repo, err) != 0) {
        goto cleanup;
    }

    /* Phase 1: Remove orphaned .wt-* temp worktree staging dirs */
    {
        char *snaptrees_base = join_path(repo.gitdir, "snaptrees");
        if (snaptrees_base != NULL && path_exists(snaptrees_base)) {
            DIR *sdir = opendir(snaptrees_base);
            if (sdir == NULL) {
                fprintf(err, "failed to read `%s`: %s\n", snaptrees_base, strerror(errno));
                prune_errors = 1;
            } else {
                const struct dirent *se;
                while ((se = readdir(sdir)) != NULL) {
                    char *entry_path;
                    if (strncmp(se->d_name, ".wt-", 4) != 0) {
                        continue;
                    }
                    entry_path = join_path(snaptrees_base, se->d_name);
                    if (entry_path != NULL && is_real_directory(entry_path) &&
                        is_entry_expired(entry_path, NULL, now, expire_seconds)) {
                        prune_entry(out, err, command, "incomplete-worktree-tmp",
                                    se->d_name, entry_path, entry_path, &prune_errors);
                    }
                    free(entry_path);
                }
                closedir(sdir);
            }
        }
        free(snaptrees_base);
    }

    /* Phase 2: Remove orphaned snaptree worktrees and collect active commits */
    if (list_snaptree_ids(repo.gitdir, &entries, err) != 0) {
        goto cleanup;
    }

    for (i = 0; i < entries.count; i++) {
        struct snaptree_state st;
        init_snaptree_state(&st);

        if (load_snaptree_by_id(repo.gitdir, entries.items[i], &st, err) != 0) {
            skip_stale_cache_prune = 1;
            prune_errors = 1;
            free_snaptree_state(&st);
            continue;
        }

        if (st.path == NULL || !path_exists(st.path)) {
            char *wt_gitdir = worktree_gitdir_path(repo.gitdir, st.id);
            char *sidecar = wt_gitdir != NULL ? join_path(wt_gitdir, "snaptree") : NULL;
            if (is_entry_expired(sidecar, wt_gitdir, now, expire_seconds)) {
                prune_entry(out, err, command, "orphan-snaptree", st.id,
                            st.path != NULL ? st.path : "unknown", wt_gitdir, &prune_errors);
            }
            free(sidecar);
            free(wt_gitdir);
        } else {
            if (strlist_push(&active_commits, st.creation_commit) != 0) {
                free_snaptree_state(&st);
                fprintf(err, "failed to track active snaptree references\n");
                goto cleanup;
            }
        }

        free_snaptree_state(&st);
    }

    /* Phase 3: Remove incomplete and unreferenced commit cache entries */
    {
        char *cache_base = join_path(repo.gitdir, "snaptrees/cache");
        if (cache_base != NULL && path_exists(cache_base)) {
            DIR *cdir = opendir(cache_base);
            if (cdir == NULL) {
                fprintf(err, "failed to read `%s`: %s\n", cache_base, strerror(errno));
                prune_errors = 1;
            } else {
                const struct dirent *ce;
                while ((ce = readdir(cdir)) != NULL) {
                    char *entry_path;
                    char *ready;
                    if (strcmp(ce->d_name, ".") == 0 || strcmp(ce->d_name, "..") == 0) {
                        continue;
                    }
                    entry_path = join_path(cache_base, ce->d_name);
                    if (entry_path == NULL || !is_real_directory(entry_path)) {
                        free(entry_path);
                        continue;
                    }
                    ready = join_path(entry_path, "ready");
                    if (ready == NULL || !path_exists(ready)) {
                        if (is_entry_expired(entry_path, NULL, now, expire_seconds)) {
                            prune_entry(out, err, command, "incomplete-cache",
                                        ce->d_name, "", entry_path, &prune_errors);
                        }
                    } else if (!skip_stale_cache_prune && !strlist_contains(&active_commits, ce->d_name)) {
                        if (is_entry_expired(ready, entry_path, now, expire_seconds)) {
                            prune_entry(out, err, command, "stale-cache",
                                        ce->d_name, "", entry_path, &prune_errors);
                        }
                    }
                    free(ready);
                    free(entry_path);
                }
                closedir(cdir);
            }
        }
        free(cache_base);
    }

    status = prune_errors ? 1 : 0;

cleanup:
    strlist_free(&entries);
    strlist_free(&active_commits);
    free_repo_context(&repo);
    return status;
}
