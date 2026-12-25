#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "git.h"
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int read_repo_context_from_cwd(struct repo_context *repo, FILE *err) {
    struct command_result result;
    char *argv[] = { "git", "rev-parse", "--show-toplevel", "--absolute-git-dir", NULL };
    char *newline;

    memset(&result, 0, sizeof(result));
    if (run_command_capture(NULL, NULL, 0, argv, &result) != 0 || result.exit_code != 0) {
        fprintf(err, "%s", result.output != NULL ? result.output : "not inside a Git repository\n");
        free(result.output);
        return 1;
    }

    newline = strchr(result.output, '\n');
    if (newline == NULL) {
        fprintf(err, "failed to parse repository context\n");
        free(result.output);
        return 1;
    }
    *newline = '\0';
    repo->root = xstrdup(trim_output(result.output));
    repo->gitdir = xstrdup(trim_output(newline + 1));
    free(result.output);
    if (repo->root == NULL || repo->gitdir == NULL ||
        repo->root[0] == '\0' || repo->gitdir[0] == '\0') {
        fprintf(err, "failed to allocate repository context\n");
        free_repo_context(repo);
        return 1;
    }
    return 0;
}

int read_control_repo_context(struct repo_context *repo, FILE *err) {
    struct repo_context current;
    char *commondir_path;

    memset(&current, 0, sizeof(current));
    if (read_repo_context_from_cwd(&current, err) != 0) {
        return 1;
    }

    commondir_path = join_path(current.gitdir, "commondir");
    if (commondir_path != NULL && path_exists(commondir_path)) {
        char *content = read_text_file(commondir_path);
        if (content != NULL) {
            const char *trimmed = trim_output(content);
            char *resolved = NULL;
            if (trimmed[0] == '/') {
                resolved = absolute_path(trimmed);
            } else if (trimmed[0] != '\0') {
                char *joined = join_path(current.gitdir, trimmed);
                resolved = joined != NULL ? absolute_path(joined) : NULL;
                free(joined);
            }
            free(content);
            if (resolved != NULL) {
                repo->root = current.root;
                repo->gitdir = resolved;
                free(current.gitdir);
                free(commondir_path);
                return 0;
            }
        }
    }
    free(commondir_path);

    repo->root = current.root;
    repo->gitdir = current.gitdir;
    return 0;
}

void free_repo_context(struct repo_context *repo) {
    if (repo == NULL) {
        return;
    }
    free(repo->root);
    free(repo->gitdir);
    repo->root = NULL;
    repo->gitdir = NULL;
}

char *git_config_get_string(const char *repo_root, const char *key) {
    struct command_result result;
    char *argv[] = { "git", "-C", (char *) repo_root, "config", "--get", (char *) key, NULL };
    const char *trimmed;
    char *out = NULL;

    memset(&result, 0, sizeof(result));
    if (run_command_capture(NULL, NULL, 0, argv, &result) != 0 || result.exit_code != 0) {
        free(result.output);
        return NULL;
    }

    trimmed = trim_output(result.output);
    if (trimmed != NULL && *trimmed != '\0') {
        out = xstrdup(trimmed);
    }
    free(result.output);
    return out;
}

static int resolve_commit_capture(const char *repo_root,
                                  const char *spec,
                                  char **commit,
                                  char **err_msg_out) {
    struct command_result result;
    char *argv[] = { "git", "-C", (char *) repo_root, "rev-parse", "--verify", NULL, NULL };
    char *rev = NULL;

    if (err_msg_out != NULL) {
        *err_msg_out = NULL;
    }
    memset(&result, 0, sizeof(result));
    if (xasprintf(&rev, "%s^{commit}", spec) != 0) {
        if (err_msg_out != NULL) {
            *err_msg_out = xstrdup("failed to allocate revision string\n");
        }
        return 1;
    }

    argv[5] = rev;
    if (run_command_capture(NULL, NULL, 0, argv, &result) != 0 || result.exit_code != 0) {
        if (err_msg_out != NULL) {
            *err_msg_out = result.output != NULL ? result.output : xstrdup("failed to resolve revision\n");
            result.output = NULL;
        }
        free(rev);
        free(result.output);
        return 1;
    }

    *commit = xstrdup(trim_output(result.output));
    free(rev);
    free(result.output);
    if (*commit == NULL) {
        if (err_msg_out != NULL) {
            *err_msg_out = xstrdup("failed to allocate commit hash\n");
        }
        return 1;
    }
    return 0;
}

int resolve_commit(const char *repo_root, const char *spec, char **commit, FILE *err) {
    char *err_msg = NULL;
    int rc = resolve_commit_capture(repo_root, spec, commit, err != NULL ? &err_msg : NULL);
    if (rc != 0 && err != NULL && err_msg != NULL) {
        fprintf(err, "%s", err_msg);
    }
    free(err_msg);
    return rc;
}

int resolve_commit_or_dwim(const char *repo_root,
                           const char *spec,
                           int guess_remote,
                           char **commit,
                           int *dwim_matched_out,
                           FILE *err) {
    char *err_msg = NULL;

    if (dwim_matched_out != NULL) {
        *dwim_matched_out = 0;
    }
    if (resolve_commit_capture(repo_root, spec, commit, err != NULL ? &err_msg : NULL) == 0) {
        return 0;
    }
    if (resolve_remote_dwim_commit(repo_root, spec, guess_remote, commit) == 0) {
        free(err_msg);
        if (dwim_matched_out != NULL) {
            *dwim_matched_out = 1;
        }
        return 0;
    }
    if (err != NULL && err_msg != NULL) {
        fprintf(err, "%s", err_msg);
    }
    free(err_msg);
    return 1;
}

int resolve_remote_dwim_commit(const char *repo_root, const char *spec, int guess_remote, char **commit) {
    struct command_result result;
    char *argv[] = { "git", "-C", (char *) repo_root, "for-each-ref", "--format=%(refname)", "refs/remotes", NULL };
    char *line_save = NULL;
    char *line;
    char *match = NULL;
    int match_count = 0;

    if (spec == NULL || spec[0] == '\0' || guess_remote < 0) {
        return 1;
    }

    if (guess_remote == 0) {
        char *cfg_val = git_config_get_string(repo_root, "worktree.guessRemote");
        int enabled = (cfg_val != NULL && parse_git_bool(cfg_val));
        free(cfg_val);
        if (!enabled) {
            return 1;
        }
    }

    memset(&result, 0, sizeof(result));
    if (run_command_capture(NULL, NULL, 0, argv, &result) != 0 || result.exit_code != 0) {
        free(result.output);
        return 1;
    }

    for (line = strtok_r(result.output, "\n", &line_save);
         line != NULL;
         line = strtok_r(NULL, "\n", &line_save)) {
        char *trimmed = trim_output(line);
        const char *prefix = "refs/remotes/";
        const char *after_prefix;
        const char *slash;

        if (strncmp(trimmed, prefix, strlen(prefix)) != 0) {
            continue;
        }
        after_prefix = trimmed + strlen(prefix);
        slash = strchr(after_prefix, '/');
        if (slash == NULL || slash[1] == '\0') {
            continue;
        }
        if (strcmp(slash + 1, "HEAD") == 0) {
            continue;
        }
        if (strcmp(slash + 1, spec) == 0) {
            match_count++;
            if (match_count == 1) {
                match = xstrdup(trimmed);
            } else {
                free(match);
                match = NULL;
                break;
            }
        }
    }

    free(result.output);
    if (match_count != 1 || match == NULL) {
        free(match);
        return 1;
    }

    {
        int rc = resolve_commit(repo_root, match, commit, NULL);
        free(match);
        return rc;
    }
}

int read_head_branch_from_gitdir(const char *wt_gitdir, char **branch_out) {
    char *head_path;
    char *content;
    const char *trimmed;
    const char *prefix = "ref: ";

    *branch_out = NULL;
    if (wt_gitdir == NULL) {
        return 1;
    }
    head_path = join_path(wt_gitdir, "HEAD");
    if (head_path == NULL) {
        return 1;
    }
    content = read_text_file(head_path);
    free(head_path);
    if (content == NULL) {
        return 1;
    }
    trimmed = trim_output(content);
    if (trimmed != NULL && strncmp(trimmed, prefix, strlen(prefix)) == 0) {
        const char *ref = trimmed + strlen(prefix);
        if (ref[0] != '\0') {
            *branch_out = xstrdup(ref);
        }
    }
    free(content);
    return 0;
}

int branch_ref_exists(const char *repo_root, const char *branch_name) {
    struct command_result result;
    char *ref = NULL;
    char *argv[] = { "git", "-C", (char *) repo_root, "show-ref", "--verify", "--quiet", NULL, NULL };
    int exists = 0;

    if (branch_name == NULL || branch_name[0] == '\0') {
        return 0;
    }
    if (xasprintf(&ref, "refs/heads/%s", branch_name) != 0) {
        return 0;
    }
    argv[6] = ref;
    memset(&result, 0, sizeof(result));
    if (run_command_capture(NULL, NULL, 0, argv, &result) == 0 && result.exit_code == 0) {
        exists = 1;
    }
    free(result.output);
    free(ref);
    return exists;
}

int delete_branch_ref(const char *repo_root, const char *branch_ref) {
    struct command_result result;
    char *argv[] = { "git", "-C", (char *) repo_root, "update-ref", "-d", (char *) branch_ref, NULL };
    int rc;

    if (branch_ref == NULL || branch_ref[0] == '\0') {
        return 0;
    }
    memset(&result, 0, sizeof(result));
    rc = (run_command_capture(NULL, NULL, 0, argv, &result) == 0 && result.exit_code == 0) ? 0 : 1;
    free(result.output);
    return rc;
}

int current_head_commit(const char *snaptree_dir, char **commit, FILE *err) {
    struct command_result result;
    char *argv[] = { "git", "-C", (char *) snaptree_dir, "rev-parse", "--verify", "HEAD", NULL };

    memset(&result, 0, sizeof(result));
    if (run_command_capture(NULL, NULL, 0, argv, &result) != 0 || result.exit_code != 0) {
        if (err != NULL) {
            fprintf(err, "%s", result.output != NULL ? result.output : "failed to resolve snaptree HEAD\n");
        }
        free(result.output);
        return 1;
    }

    *commit = xstrdup(trim_output(result.output));
    free(result.output);
    if (*commit == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to allocate HEAD commit\n");
        }
        return 1;
    }
    return 0;
}

static int is_only_case_collision_output(const char *output) {
    static const char suffix[] = " already exists, no checkout";
    const size_t suffix_len = sizeof(suffix) - 1;
    const char *cursor = output;
    int saw_collision = 0;

    if (output == NULL || *output == '\0') {
        return 0;
    }

    while (*cursor != '\0') {
        const char *line_end = strchr(cursor, '\n');
        size_t len = line_end != NULL ? (size_t) (line_end - cursor) : strlen(cursor);
        while (len > 0 && cursor[len - 1] == '\r') {
            len--;
        }
        if (len > 0) {
            if (len < suffix_len ||
                memcmp(cursor + len - suffix_len, suffix, suffix_len) != 0) {
                return 0;
            }
            saw_collision = 1;
        }
        if (line_end == NULL) {
            break;
        }
        cursor = line_end + 1;
    }

    return saw_collision;
}

static int is_dotgit_path(const char *path) {
    if (path == NULL || strlen(path) < 4) {
        return 0;
    }
    if (path[0] == '.' &&
        tolower((unsigned char) path[1]) == 'g' &&
        tolower((unsigned char) path[2]) == 'i' &&
        tolower((unsigned char) path[3]) == 't') {
        return path[4] == '\0' || path[4] == '/';
    }
    return 0;
}

int ensure_cache_snapshot(const char *repo_gitdir,
                          const char *commit,
                          char **cache_root_out,
                          char **cache_index_out,
                          FILE *err) {
    char *cache_base = NULL;
    char *cache_dir = NULL;
    char *cache_root = NULL;
    char *cache_index = NULL;
    char *ready_path = NULL;
    char *staging_prefix = NULL;
    char *staging_dir = NULL;
    char *staging_root = NULL;
    char *staging_ready = NULL;
    char *staging_index = NULL;
    int status = 1;

    if (cache_index_out != NULL) {
        *cache_index_out = NULL;
    }

    cache_base = join_path(repo_gitdir, "snaptrees/cache");
    if (cache_base == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to allocate cache base path\n");
        }
        return 1;
    }

    if (ensure_directory(cache_base) != 0) {
        if (err != NULL) {
            fprintf(err, "failed to create cache base directory: %s\n", strerror(errno));
        }
        free(cache_base);
        return 1;
    }

    cache_dir = join_path(cache_base, commit);
    cache_root = cache_dir != NULL ? join_path(cache_dir, "root") : NULL;
    cache_index = cache_dir != NULL ? join_path(cache_dir, "index") : NULL;
    ready_path = cache_dir != NULL ? join_path(cache_dir, "ready") : NULL;
    if (cache_dir == NULL || cache_root == NULL || cache_index == NULL || ready_path == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to allocate cache paths\n");
        }
        goto done;
    }

    if (path_exists(ready_path)) {
        *cache_root_out = cache_root;
        cache_root = NULL;
        if (cache_index_out != NULL) {
            *cache_index_out = cache_index;
            cache_index = NULL;
        }
        status = 0;
        goto done;
    }

    if (xasprintf(&staging_prefix, ".tmp-%s", commit) != 0) {
        if (err != NULL) {
            fprintf(err, "failed to allocate cache staging prefix\n");
        }
        goto done;
    }
    staging_dir = create_unique_subdir(cache_base, staging_prefix);
    if (staging_dir == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to create cache staging directory: %s\n", strerror(errno));
        }
        goto done;
    }

    staging_root = join_path(staging_dir, "root");
    staging_ready = join_path(staging_dir, "ready");
    staging_index = join_path(staging_dir, "index");
    if (staging_root == NULL || staging_ready == NULL || staging_index == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to allocate cache staging subpaths\n");
        }
        goto done;
    }

    if (ensure_directory(staging_root) != 0) {
        if (err != NULL) {
            fprintf(err, "failed to create cache staging root directory: %s\n", strerror(errno));
        }
        goto done;
    }

    {
        struct command_result result;
        struct env_pair env = { "GIT_INDEX_FILE", staging_index };
        char *argv[] = { "git", "--git-dir", (char *) repo_gitdir,
                         "read-tree", (char *) commit, NULL };
        memset(&result, 0, sizeof(result));
        if (run_command_capture(NULL, &env, 1, argv, &result) != 0 || result.exit_code != 0) {
            if (err != NULL) {
                fprintf(err, "%s", result.output ? result.output : "failed to read-tree for cache\n");
            }
            free(result.output);
            goto done;
        }
        free(result.output);
    }

    {
        struct command_result result;
        const struct env_pair envs[] = {
            { "GIT_INDEX_FILE", staging_index },
            { "LC_ALL", "C" }
        };
        char *argv[] = { "git", "--git-dir", (char *) repo_gitdir,
                         "--work-tree", (char *) staging_root,
                         "checkout-index", "--all", NULL };
        memset(&result, 0, sizeof(result));
        if (run_command_capture(NULL, envs, 2, argv, &result) != 0) {
            if (err != NULL) {
                fprintf(err, "%s", result.output ? result.output : "failed to checkout-index for cache\n");
            }
            free(result.output);
            goto done;
        }
        if (result.exit_code != 0 && !is_only_case_collision_output(result.output)) {
            if (err != NULL) {
                const char *out_text = result.output != NULL ? result.output : "";
                fprintf(err, "%s", out_text[0] != '\0' ? out_text : "checkout-index failed for cache\n");
            }
            free(result.output);
            goto done;
        }
        free(result.output);
    }

    if (write_text_file(staging_ready, "1\n") != 0) {
        if (err != NULL) {
            fprintf(err, "failed to write cache ready marker\n");
        }
        goto done;
    }

    if (rename(staging_dir, cache_dir) != 0) {
        if ((errno == EEXIST || errno == ENOTEMPTY) && path_exists(ready_path)) {
            remove_tree(staging_dir);
            free(staging_dir);
            staging_dir = NULL;
            *cache_root_out = cache_root;
            cache_root = NULL;
            if (cache_index_out != NULL) {
                *cache_index_out = cache_index;
                cache_index = NULL;
            }
            status = 0;
            goto done;
        }
        if (err != NULL) {
            fprintf(err, "failed to publish cache snapshot `%s`: %s\n", cache_dir, strerror(errno));
        }
        goto done;
    }

    free(staging_dir);
    staging_dir = NULL;
    *cache_root_out = cache_root;
    cache_root = NULL;
    if (cache_index_out != NULL) {
        *cache_index_out = cache_index;
        cache_index = NULL;
    }
    status = 0;

done:
    if (staging_dir != NULL && path_exists(staging_dir)) {
        remove_tree(staging_dir);
    }
    free(cache_base);
    free(cache_dir);
    free(cache_root);
    free(cache_index);
    free(ready_path);
    free(staging_prefix);
    free(staging_dir);
    free(staging_root);
    free(staging_ready);
    free(staging_index);
    return status;
}

int create_native_worktree(const char *repo_root,
                           const char *repo_gitdir,
                           const char *snaptree_dir,
                           const char *base_commit,
                           const char *cached_index_path,
                           const struct worktree_branch_opts *branch_opts,
                           int rollback_delete_branch,
                           char **id_out,
                           char **wt_gitdir_out,
                           FILE *err) {
    char *snaptrees_dir = NULL;
    char *tmp_parent = NULL;
    char *base_name = NULL;
    char *wt_tmp = NULL;
    char *wt_tmp_dotgit = NULL;
    char *dotgit_content = NULL;
    char *wt_gitdir = NULL;
    char *id = NULL;
    char *target_dotgit = NULL;
    char *created_branch_ref = NULL;
    int status = 1;

    *id_out = NULL;
    *wt_gitdir_out = NULL;

    snaptrees_dir = join_path(repo_gitdir, "snaptrees");
    if (snaptrees_dir == NULL || ensure_directory(snaptrees_dir) != 0) {
        fprintf(err, "failed to create snaptrees directory: %s\n", strerror(errno));
        goto cleanup;
    }

    tmp_parent = create_unique_subdir(snaptrees_dir, ".wt");
    if (tmp_parent == NULL) {
        fprintf(err, "failed to create temp worktree directory: %s\n", strerror(errno));
        goto cleanup;
    }

    base_name = path_basename(snaptree_dir);
    wt_tmp = base_name != NULL ? join_path(tmp_parent, base_name) : NULL;
    wt_tmp_dotgit = wt_tmp != NULL ? join_path(wt_tmp, ".git") : NULL;
    if (wt_tmp == NULL || wt_tmp_dotgit == NULL) {
        fprintf(err, "failed to allocate temp worktree subpaths\n");
        goto cleanup;
    }

    /* Ask Git itself to register the linked worktree without checking out files */
    {
        struct command_result res;
        char *argv[24];
        int argc = 0;

        argv[argc++] = "git";
        argv[argc++] = "-C";
        argv[argc++] = (char *) repo_root;
        argv[argc++] = "worktree";
        argv[argc++] = "add";
        argv[argc++] = "--no-checkout";

        if (branch_opts != NULL) {
            if (branch_opts->force) {
                argv[argc++] = "-f";
            }
            if (branch_opts->detach) {
                argv[argc++] = "--detach";
            }
            if (branch_opts->new_branch != NULL) {
                argv[argc++] = "-b";
                argv[argc++] = (char *) branch_opts->new_branch;
            }
            if (branch_opts->reset_branch != NULL) {
                argv[argc++] = "-B";
                argv[argc++] = (char *) branch_opts->reset_branch;
            }
            if (branch_opts->track > 0) {
                argv[argc++] = "--track";
            } else if (branch_opts->track < 0) {
                argv[argc++] = "--no-track";
            }
            if (branch_opts->guess_remote > 0) {
                argv[argc++] = "--guess-remote";
            } else if (branch_opts->guess_remote < 0) {
                argv[argc++] = "--no-guess-remote";
            }
        } else {
            argv[argc++] = "--detach";
        }

        argv[argc++] = "--";
        argv[argc++] = wt_tmp;
        if (branch_opts != NULL && branch_opts->base_spec != NULL) {
            argv[argc++] = (char *) branch_opts->base_spec;
        } else if (branch_opts == NULL) {
            argv[argc++] = (char *) base_commit;
        }
        argv[argc] = NULL;

        memset(&res, 0, sizeof(res));
        if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
            fprintf(err, "%s", res.output != NULL ? res.output : "git worktree add failed\n");
            free(res.output);
            goto cleanup;
        }
        free(res.output);
    }

    dotgit_content = read_text_file(wt_tmp_dotgit);
    if (dotgit_content == NULL) {
        fprintf(err, "failed to read generated .git file from `%s`\n", wt_tmp_dotgit);
        goto cleanup;
    }

    {
        const char *trimmed = trim_output(dotgit_content);
        const char *prefix = "gitdir: ";
        if (strncmp(trimmed, prefix, strlen(prefix)) != 0) {
            fprintf(err, "unexpected .git file format from git worktree add\n");
            goto cleanup;
        }
        wt_gitdir = xstrdup(trimmed + strlen(prefix));
    }

    if (wt_gitdir == NULL || wt_gitdir[0] == '\0') {
        fprintf(err, "failed to extract worktree gitdir\n");
        goto cleanup;
    }

    if (rollback_delete_branch) {
        (void) read_head_branch_from_gitdir(wt_gitdir, &created_branch_ref);
    }

    id = path_basename(wt_gitdir);
    if (id == NULL) {
        fprintf(err, "failed to extract worktree id\n");
        goto cleanup;
    }

    /* Move linkage to the CoW-cloned snaptree directory (works cross-filesystem) */
    target_dotgit = join_path(snaptree_dir, ".git");
    if (target_dotgit == NULL) {
        fprintf(err, "failed to allocate target .git path\n");
        goto cleanup;
    }
    {
        char *content_out = NULL;
        if (xasprintf(&content_out, "gitdir: %s\n", wt_gitdir) != 0) {
            fprintf(err, "failed to allocate target .git content\n");
            goto cleanup;
        }
        if (write_text_file(target_dotgit, content_out) != 0) {
            fprintf(err, "failed to write `%s`: %s\n", target_dotgit, strerror(errno));
            free(content_out);
            goto cleanup;
        }
        free(content_out);
    }

    remove_tree(tmp_parent);
    free(tmp_parent);
    tmp_parent = NULL;

    /* Let Git rewrite <wt_gitdir>/gitdir cleanly to point at <snaptree_dir>/.git */
    {
        struct command_result res;
        char *argv[] = { "git", "-C", (char *) repo_root, "worktree", "repair", (char *) snaptree_dir, NULL };
        memset(&res, 0, sizeof(res));
        if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
            fprintf(err, "%s", res.output != NULL ? res.output : "git worktree repair failed\n");
            free(res.output);
            goto cleanup;
        }
        free(res.output);
    }

    /* Populate index: CoW-clone pre-built cache index when available, else fall back to read-tree */
    {
        int index_cloned = 0;
        if (cached_index_path != NULL && path_exists(cached_index_path)) {
            char *wt_index = join_path(wt_gitdir, "index");
            if (wt_index != NULL) {
                if (path_exists(wt_index)) {
                    unlink(wt_index);
                }
                if (clone_tree(cached_index_path, wt_index, 0, NULL) == 0) {
                    index_cloned = 1;
                }
                free(wt_index);
            }
        }
        if (!index_cloned) {
            struct command_result res;
            char *read_argv[] = { "git", "--git-dir", wt_gitdir, "--work-tree", (char *) snaptree_dir,
                                  "read-tree", (char *) base_commit, NULL };
            char *refresh_argv[] = { "git", "--git-dir", wt_gitdir, "--work-tree", (char *) snaptree_dir,
                                     "update-index", "-q", "--refresh", NULL };
            memset(&res, 0, sizeof(res));
            if (run_command_capture(NULL, NULL, 0, read_argv, &res) != 0 || res.exit_code != 0) {
                fprintf(err, "%s", res.output != NULL ? res.output : "failed to populate snaptree index\n");
                free(res.output);
                goto cleanup;
            }
            free(res.output);

            memset(&res, 0, sizeof(res));
            (void) run_command_capture(NULL, NULL, 0, refresh_argv, &res);
            free(res.output);
        }
    }

    *id_out = id;
    *wt_gitdir_out = wt_gitdir;
    id = NULL;
    wt_gitdir = NULL;
    status = 0;

cleanup:
    if (tmp_parent != NULL && path_exists(tmp_parent)) {
        remove_tree(tmp_parent);
    }
    if (status != 0 && wt_gitdir != NULL && path_exists(wt_gitdir)) {
        remove_tree(wt_gitdir);
    }
    if (status != 0 && rollback_delete_branch && created_branch_ref != NULL) {
        (void) delete_branch_ref(repo_root, created_branch_ref);
    }
    free(snaptrees_dir);
    free(tmp_parent);
    free(base_name);
    free(wt_tmp);
    free(wt_tmp_dotgit);
    free(dotgit_content);
    free(wt_gitdir);
    free(id);
    free(target_dotgit);
    free(created_branch_ref);
    return status;
}

static int set_file_mtime(const char *path, const struct timespec *mtime) {
    struct timespec times[2];

    times[0].tv_sec = 0;
    times[0].tv_nsec = UTIME_OMIT;
    times[1] = *mtime;
    return utimensat(AT_FDCWD, path, times, AT_SYMLINK_NOFOLLOW);
}

static int collect_differing_paths(const char *repo_root,
                                   const char *base_commit,
                                   struct strlist *out,
                                   FILE *err) {
    struct command_result res;
    size_t pos;

    /* 1. Paths whose working-tree content differs from base_commit */
    {
        char *argv[] = {
            "git", "-C", (char *) repo_root,
            "diff", "--no-color", "--no-ext-diff", "--name-only", "--no-renames", "-z",
            (char *) base_commit, NULL
        };
        memset(&res, 0, sizeof(res));
        if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
            if (err != NULL) {
                fprintf(err, "%s", res.output != NULL ? res.output : "failed to diff repo against base commit\n");
            }
            free(res.output);
            return 1;
        }
        pos = 0;
        while (pos < res.length) {
            const char *rel = res.output + pos;
            size_t rlen = strlen(rel);
            pos += rlen + 1;
            if (rlen == 0 || is_dotgit_path(rel) || !is_safe_relative_subpath(rel)) {
                continue;
            }
            if (strlist_push(out, rel) != 0) {
                if (err != NULL) {
                    fprintf(err, "failed to record differing path `%s`\n", rel);
                }
                free(res.output);
                return 1;
            }
        }
        free(res.output);
    }

    /* 2. Paths with non-normal index flags (e.g. assume-unchanged, skip-worktree) */
    {
        char *argv[] = { "git", "-C", (char *) repo_root, "ls-files", "-v", "-z", NULL };
        memset(&res, 0, sizeof(res));
        if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
            if (err != NULL) {
                fprintf(err, "%s", res.output != NULL ? res.output : "failed to list repo index flags\n");
            }
            free(res.output);
            return 1;
        }
        pos = 0;
        while (pos < res.length) {
            const char *entry = res.output + pos;
            size_t elen = strlen(entry);
            pos += elen + 1;
            if (elen < 3 || entry[0] == 'H' || entry[1] != ' ') {
                continue;
            }
            {
                const char *rel = entry + 2;
                if (is_dotgit_path(rel) || !is_safe_relative_subpath(rel)) {
                    continue;
                }
                if (strlist_push(out, rel) != 0) {
                    if (err != NULL) {
                        fprintf(err, "failed to record flagged path `%s`\n", rel);
                    }
                    free(res.output);
                    return 1;
                }
            }
        }
        free(res.output);
    }

    strlist_sort(out);
    return 0;
}

static struct timespec stat_mtime(const struct stat *st) {
#ifdef __APPLE__
    struct timespec ts;
    ts.tv_sec = st->st_mtime;
    ts.tv_nsec = st->st_mtimensec;
    return ts;
#else
    return st->st_mtim;
#endif
}

static int compare_str_key_to_ptr(const void *key, const void *elem) {
    const char *needle = (const char *) key;
    const char *item = *(const char *const *) elem;
    return strcmp(needle, item);
}

static int strlist_contains_sorted(const struct strlist *list, const char *needle) {
    if (list == NULL || list->count == 0 || needle == NULL) {
        return 0;
    }
    return bsearch(needle, list->items, list->count, sizeof(char *), compare_str_key_to_ptr) != NULL;
}

int sync_mtimes_from_repo(const char *repo_root,
                          const char *snaptree_dir,
                          const char *base_commit,
                          FILE *err) {
    struct strlist differing;
    struct command_result res;
    struct timespec now;
    size_t pos;
    int status = 1;

    strlist_init(&differing);
    memset(&res, 0, sizeof(res));

    if (collect_differing_paths(repo_root, base_commit, &differing, err) != 0) {
        goto cleanup;
    }

    if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
        if (err != NULL) {
            fprintf(err, "failed to read current time: %s\n", strerror(errno));
        }
        goto cleanup;
    }

    {
        char *argv[] = { "git", "-C", (char *) snaptree_dir, "ls-files", "-z", NULL };
        if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
            if (err != NULL) {
                fprintf(err, "%s", res.output != NULL ? res.output : "failed to list tracked snaptree files\n");
            }
            goto cleanup;
        }
    }

    pos = 0;
    while (pos < res.length) {
        const char *rel = res.output + pos;
        size_t rlen = strlen(rel);
        char *dst;
        struct stat dst_st;

        pos += rlen + 1;
        if (rlen == 0 || is_dotgit_path(rel) || !is_safe_relative_subpath(rel)) {
            continue;
        }

        dst = join_path(snaptree_dir, rel);
        if (dst == NULL) {
            if (err != NULL) {
                fprintf(err, "failed to allocate path for `%s`\n", rel);
            }
            goto cleanup;
        }

        if (lstat(dst, &dst_st) != 0 || !S_ISREG(dst_st.st_mode)) {
            free(dst);
            continue;
        }

        if (strlist_contains_sorted(&differing, rel)) {
            if (set_file_mtime(dst, &now) != 0) {
                if (err != NULL) {
                    fprintf(err, "failed to update mtime for `%s`: %s\n", dst, strerror(errno));
                }
                free(dst);
                goto cleanup;
            }
        } else {
            char *src = join_path(repo_root, rel);
            struct stat src_st;
            if (src == NULL) {
                if (err != NULL) {
                    fprintf(err, "failed to allocate path for `%s`\n", rel);
                }
                free(dst);
                goto cleanup;
            }
            if (lstat(src, &src_st) == 0 && S_ISREG(src_st.st_mode)) {
                struct timespec sm = stat_mtime(&src_st);
                struct timespec dm = stat_mtime(&dst_st);
                if (sm.tv_sec != dm.tv_sec || sm.tv_nsec != dm.tv_nsec) {
                    if (set_file_mtime(dst, &sm) != 0) {
                        if (err != NULL) {
                            fprintf(err, "failed to sync mtime for `%s`: %s\n", dst, strerror(errno));
                        }
                        free(src);
                        free(dst);
                        goto cleanup;
                    }
                }
            } else {
                if (set_file_mtime(dst, &now) != 0) {
                    if (err != NULL) {
                        fprintf(err, "failed to update mtime for `%s`: %s\n", dst, strerror(errno));
                    }
                    free(src);
                    free(dst);
                    goto cleanup;
                }
            }
            free(src);
        }

        free(dst);
    }

    status = 0;

cleanup:
    free(res.output);
    strlist_free(&differing);
    return status;
}

int copy_untracked_from_repo(const char *repo_root,
                             const char *snaptree_dir,
                             int require_cow,
                             FILE *err) {
    struct command_result res;
    char *argv[] = {
        "git", "-C", (char *) repo_root,
        "ls-files", "--others", "--directory", "--no-empty-directory", "-z", NULL
    };
    size_t pos = 0;
    int status = 1;

    memset(&res, 0, sizeof(res));
    if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
        fprintf(err, "%s", res.output != NULL ? res.output : "failed to list untracked files\n");
        free(res.output);
        return 1;
    }

    while (pos < res.length) {
        const char *entry = res.output + pos;
        size_t elen = strlen(entry);
        char *clean;
        size_t clen;

        pos += elen + 1;
        if (elen == 0) {
            continue;
        }

        clean = xstrdup(entry);
        if (clean == NULL) {
            goto cleanup;
        }
        clen = strlen(clean);
        while (clen > 0 && clean[clen - 1] == '/') {
            clean[--clen] = '\0';
        }

        if (clen == 0 ||
            is_dotgit_path(clean) ||
            !is_safe_relative_subpath(clean)) {
            free(clean);
            continue;
        }

        {
            char *src = join_path(repo_root, clean);
            char *dst = join_path(snaptree_dir, clean);
            if (src == NULL || dst == NULL) {
                if (err != NULL) {
                    fprintf(err, "failed to allocate path for untracked entry `%s`\n", clean);
                }
                free(src);
                free(dst);
                free(clean);
                goto cleanup;
            }
            if (path_exists(src) &&
                !is_self_or_ancestor(src, snaptree_dir) &&
                !path_exists(dst)) {
                if (ensure_parent_directory(dst) != 0 ||
                    clone_tree(src, dst, require_cow, err) != 0) {
                    free(src);
                    free(dst);
                    free(clean);
                    goto cleanup;
                }
            }
            free(src);
            free(dst);
        }

        free(clean);
    }

    status = 0;

cleanup:
    free(res.output);
    return status;
}

int apply_dirty_from_repo(const char *repo_root,
                          const char *snaptree_dir,
                          int require_cow,
                          FILE *err) {
    struct command_result res;
    char *argv[] = {
        "git", "-C", (char *) repo_root,
        "diff", "--no-color", "--no-ext-diff", "--name-status", "--no-renames", "-z", "HEAD", NULL
    };
    size_t pos = 0;
    int status = 1;

    memset(&res, 0, sizeof(res));
    if (run_command_capture(NULL, NULL, 0, argv, &res) != 0 || res.exit_code != 0) {
        fprintf(err, "%s", res.output != NULL ? res.output : "failed to inspect dirty tracked files\n");
        free(res.output);
        return 1;
    }

    while (pos < res.length) {
        const char *code = res.output + pos;
        size_t code_len = strlen(code);
        const char *relpath;
        size_t rel_len;
        char *dst;

        pos += code_len + 1;
        if (pos >= res.length) {
            break;
        }
        relpath = res.output + pos;
        rel_len = strlen(relpath);
        pos += rel_len + 1;

        if (code_len == 0 || rel_len == 0 || !is_safe_relative_subpath(relpath)) {
            continue;
        }

        dst = join_path(snaptree_dir, relpath);
        if (dst == NULL) {
            goto cleanup;
        }

        if (code[0] == 'D') {
            if (path_exists(dst) && remove_path(dst) != 0) {
                fprintf(err, "failed to remove deleted tracked file `%s`: %s\n", dst, strerror(errno));
                free(dst);
                goto cleanup;
            }
        } else {
            char *src = join_path(repo_root, relpath);
            if (src == NULL) {
                if (err != NULL) {
                    fprintf(err, "failed to allocate path for dirty file `%s`\n", relpath);
                }
                free(dst);
                goto cleanup;
            }
            if (path_exists(src)) {
                if (path_exists(dst) && remove_path(dst) != 0) {
                    fprintf(err, "failed to replace tracked file `%s`: %s\n", dst, strerror(errno));
                    free(src);
                    free(dst);
                    goto cleanup;
                }
                if (ensure_parent_directory(dst) != 0 ||
                    clone_tree(src, dst, require_cow, err) != 0) {
                    free(src);
                    free(dst);
                    goto cleanup;
                }
            }
            free(src);
        }

        free(dst);
    }

    status = 0;

cleanup:
    free(res.output);
    return status;
}
