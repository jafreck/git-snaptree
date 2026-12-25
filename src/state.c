#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "state.h"
#include "git.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void init_snaptree_state(struct snaptree_state *state) {
    memset(state, 0, sizeof(*state));
}

void free_snaptree_state(struct snaptree_state *state) {
    if (state == NULL) {
        return;
    }
    free(state->id);
    free(state->path);
    free(state->repo_gitdir);
    free(state->creation_commit);
    free(state->created_at);
    init_snaptree_state(state);
}

char *worktree_gitdir_path(const char *repo_gitdir, const char *id) {
    char *worktrees = join_path(repo_gitdir, "worktrees");
    char *path = worktrees != NULL ? join_path(worktrees, id) : NULL;
    free(worktrees);
    return path;
}

char *read_worktree_path(const char *wt_gitdir) {
    char *gitdir_file = join_path(wt_gitdir, "gitdir");
    char *content = NULL;
    const char *trimmed;
    char *abs_dotgit = NULL;
    size_t len;

    if (gitdir_file == NULL) {
        return NULL;
    }

    content = read_text_file(gitdir_file);
    free(gitdir_file);
    if (content == NULL) {
        return NULL;
    }

    trimmed = trim_output(content);
    if (trimmed[0] == '\0') {
        free(content);
        return NULL;
    }

    if (trimmed[0] == '/') {
        abs_dotgit = absolute_path(trimmed);
    } else {
        char *joined = join_path(wt_gitdir, trimmed);
        abs_dotgit = joined != NULL ? absolute_path(joined) : NULL;
        free(joined);
    }
    free(content);

    if (abs_dotgit == NULL) {
        return NULL;
    }

    /* Strip trailing "/.git" */
    len = strlen(abs_dotgit);
    if (len > 5 && strcmp(abs_dotgit + len - 5, "/.git") == 0) {
        abs_dotgit[len - 5] = '\0';
    }

    return abs_dotgit;
}

int load_snaptree_by_id(const char *repo_gitdir,
                        const char *id,
                        struct snaptree_state *state,
                        FILE *err) {
    char *wt_gitdir = worktree_gitdir_path(repo_gitdir, id);
    char *sidecar_path = wt_gitdir != NULL ? join_path(wt_gitdir, "snaptree") : NULL;
    char *content = NULL;
    char *saveptr = NULL;
    char *line;
    int format_version = 0;
    int status = 1;

    init_snaptree_state(state);

    if (wt_gitdir == NULL || sidecar_path == NULL) {
        goto cleanup;
    }

    content = read_text_file(sidecar_path);
    if (content == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to read snaptree metadata `%s`: %s\n", sidecar_path, strerror(errno));
        }
        goto cleanup;
    }

    for (line = strtok_r(content, "\n", &saveptr);
         line != NULL;
         line = strtok_r(NULL, "\n", &saveptr)) {
        char *separator = strchr(line, '=');
        if (separator == NULL) {
            continue;
        }
        *separator = '\0';
        {
            const char *value = separator + 1;

            if (strcmp(line, "format") == 0) {
                char *end = NULL;
                long parsed;
                errno = 0;
                parsed = strtol(value, &end, 10);
                if (errno != ERANGE && end != value && end != NULL && *end == '\0' &&
                    parsed > 0 && parsed <= INT_MAX) {
                    format_version = (int) parsed;
                } else {
                    format_version = -1;
                }
            } else if (strcmp(line, "creation_commit") == 0) {
                free(state->creation_commit);
                state->creation_commit = xstrdup(value);
                if (state->creation_commit == NULL) {
                    goto cleanup;
                }
            } else if (strcmp(line, "created_at") == 0) {
                free(state->created_at);
                state->created_at = xstrdup(value);
                if (state->created_at == NULL) {
                    goto cleanup;
                }
            } else {
                if (err != NULL) {
                    fprintf(err, "snaptree metadata `%s` contains unknown key `%s`\n",
                            sidecar_path, line);
                }
                goto cleanup;
            }
        }
    }

    if (format_version != SNAPTREE_FORMAT_VERSION_INT) {
        if (err != NULL) {
            fprintf(err, "snaptree metadata `%s` uses unsupported format %d (expected %d)\n",
                    sidecar_path, format_version, SNAPTREE_FORMAT_VERSION_INT);
        }
        goto cleanup;
    }

    if (state->creation_commit == NULL || state->creation_commit[0] == '\0') {
        if (err != NULL) {
            fprintf(err, "snaptree metadata `%s` is incomplete\n", sidecar_path);
        }
        goto cleanup;
    }

    state->id = xstrdup(id);
    state->repo_gitdir = xstrdup(repo_gitdir);
    if (state->id == NULL || state->repo_gitdir == NULL) {
        goto cleanup;
    }
    state->path = read_worktree_path(wt_gitdir);
    if (state->created_at == NULL) {
        state->created_at = xstrdup("unknown");
        if (state->created_at == NULL) {
            goto cleanup;
        }
    }

    status = 0;

cleanup:
    if (status != 0) {
        free_snaptree_state(state);
    }
    free(content);
    free(wt_gitdir);
    free(sidecar_path);
    return status;
}

int write_state_file(const char *sidecar_path, const struct snaptree_state *state, FILE *err) {
    char timestamp[64];
    char *content = NULL;

    format_utc_timestamp(time(NULL), timestamp, sizeof(timestamp));

    if (xasprintf(&content,
                  "format=%s\n"
                  "creation_commit=%s\n"
                  "created_at=%s\n",
                  SNAPTREE_FORMAT_VERSION,
                  state->creation_commit,
                  state->created_at != NULL ? state->created_at : timestamp) != 0) {
        if (err != NULL) {
            fprintf(err, "failed to serialize snaptree metadata\n");
        }
        return 1;
    }

    if (write_text_file(sidecar_path, content) != 0) {
        if (err != NULL) {
            fprintf(err, "failed to write snaptree metadata `%s`: %s\n", sidecar_path, strerror(errno));
        }
        free(content);
        return 1;
    }

    free(content);
    return 0;
}

int list_snaptree_ids(const char *repo_gitdir, struct strlist *entries, FILE *err) {
    char *root = join_path(repo_gitdir, "worktrees");
    DIR *dir;
    const struct dirent *entry;

    strlist_init(entries);

    if (root == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to allocate worktrees root\n");
        }
        return 1;
    }

    if (!path_exists(root)) {
        free(root);
        return 0;
    }

    dir = opendir(root);
    if (dir == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to read `%s`: %s\n", root, strerror(errno));
        }
        free(root);
        return 1;
    }

    while ((entry = readdir(dir)) != NULL) {
        char *candidate_dir;
        char *candidate_sidecar;

        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        candidate_dir = join_path(root, entry->d_name);
        candidate_sidecar = candidate_dir != NULL ? join_path(candidate_dir, "snaptree") : NULL;
        if (candidate_dir == NULL || candidate_sidecar == NULL) {
            free(candidate_dir);
            free(candidate_sidecar);
            closedir(dir);
            free(root);
            strlist_free(entries);
            return 1;
        }

        if (is_real_directory(candidate_dir) && path_exists(candidate_sidecar)) {
            if (strlist_push(entries, entry->d_name) != 0) {
                free(candidate_dir);
                free(candidate_sidecar);
                closedir(dir);
                free(root);
                strlist_free(entries);
                return 1;
            }
        }

        free(candidate_dir);
        free(candidate_sidecar);
    }

    closedir(dir);
    free(root);
    strlist_sort(entries);
    return 0;
}

int load_state_by_path(const char *repo_gitdir,
                       const char *snaptree_path,
                       struct snaptree_state *state,
                       FILE *err) {
    struct strlist entries;
    size_t i;
    char *absolute = absolute_path(snaptree_path);
    int status = 1;

    strlist_init(&entries);

    if (absolute == NULL) {
        if (err != NULL) {
            fprintf(err, "failed to resolve snaptree path\n");
        }
        return 1;
    }

    if (list_snaptree_ids(repo_gitdir, &entries, err) != 0) {
        free(absolute);
        return 1;
    }

    for (i = 0; i < entries.count; i++) {
        struct snaptree_state candidate;
        init_snaptree_state(&candidate);

        if (load_snaptree_by_id(repo_gitdir, entries.items[i], &candidate, NULL) == 0 &&
            candidate.path != NULL && strcmp(candidate.path, absolute) == 0) {
            *state = candidate;
            status = 0;
            break;
        }

        free_snaptree_state(&candidate);
    }

    if (status != 0 && err != NULL) {
        fprintf(err, "no snaptree registered at `%s`\n", absolute);
    }

    strlist_free(&entries);
    free(absolute);
    return status;
}

int resolve_snaptree(const char *path, struct snaptree_state *state, FILE *err) {
    struct repo_context repo;
    int status;

    if (path == NULL) {
        fprintf(err, "snaptree path is required\n");
        return 1;
    }

    memset(&repo, 0, sizeof(repo));
    if (read_control_repo_context(&repo, err) != 0) {
        return 1;
    }
    status = load_state_by_path(repo.gitdir, path, state, err);
    free_repo_context(&repo);
    return status;
}
