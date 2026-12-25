#ifndef GIT_SNAPTREE_STATE_H
#define GIT_SNAPTREE_STATE_H

#include "util.h"

#include <stdio.h>

#define SNAPTREE_FORMAT_VERSION "1"
#define SNAPTREE_FORMAT_VERSION_INT 1

struct snaptree_state {
    /* Derived from Git's .git/worktrees/<id>/ layout (not duplicated in sidecar) */
    char *id;
    char *path;
    char *repo_gitdir;

    /* Stored in .git/worktrees/<id>/snaptree */
    char *creation_commit;
    char *created_at;
};

void init_snaptree_state(struct snaptree_state *state);
void free_snaptree_state(struct snaptree_state *state);

char *worktree_gitdir_path(const char *repo_gitdir, const char *id);
char *read_worktree_path(const char *wt_gitdir);
int load_snaptree_by_id(const char *repo_gitdir,
                        const char *id,
                        struct snaptree_state *state,
                        FILE *err);
int write_state_file(const char *sidecar_path, const struct snaptree_state *state, FILE *err);
int list_snaptree_ids(const char *repo_gitdir, struct strlist *entries, FILE *err);
int load_state_by_path(const char *repo_gitdir,
                       const char *snaptree_path,
                       struct snaptree_state *state,
                       FILE *err);
int resolve_snaptree(const char *path, struct snaptree_state *state, FILE *err);

#endif
