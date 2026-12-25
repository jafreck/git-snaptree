#ifndef GIT_SNAPTREE_GIT_H
#define GIT_SNAPTREE_GIT_H

#include <stdio.h>

struct repo_context {
    char *root;
    char *gitdir;
};

int read_control_repo_context(struct repo_context *repo, FILE *err);
void free_repo_context(struct repo_context *repo);

char *git_config_get_string(const char *repo_root, const char *key);

struct worktree_branch_opts {
    const char *base_spec;
    const char *new_branch;
    const char *reset_branch;
    int detach;
    int force;
    int track;
    int guess_remote;
};

int resolve_commit(const char *repo_root, const char *spec, char **commit, FILE *err);
int resolve_remote_dwim_commit(const char *repo_root, const char *spec, int guess_remote, char **commit);
int resolve_commit_or_dwim(const char *repo_root,
                           const char *spec,
                           int guess_remote,
                           char **commit,
                           int *dwim_matched_out,
                           FILE *err);
int current_head_commit(const char *snaptree_dir, char **commit, FILE *err);
int read_head_branch_from_gitdir(const char *wt_gitdir, char **branch_out);
int branch_ref_exists(const char *repo_root, const char *branch_name);
int delete_branch_ref(const char *repo_root, const char *branch_ref);

int ensure_cache_snapshot(const char *repo_gitdir,
                          const char *commit,
                          char **cache_root_out,
                          char **cache_index_out,
                          FILE *err);

int create_native_worktree(const char *repo_root,
                           const char *repo_gitdir,
                           const char *snaptree_dir,
                           const char *base_commit,
                           const char *cached_index_path,
                           const struct worktree_branch_opts *branch_opts,
                           int rollback_delete_branch,
                           char **id_out,
                           char **wt_gitdir_out,
                           FILE *err);

int sync_mtimes_from_repo(const char *repo_root,
                          const char *snaptree_dir,
                          const char *base_commit,
                          FILE *err);

int copy_untracked_from_repo(const char *repo_root,
                             const char *snaptree_dir,
                             int require_cow,
                             FILE *err);

int apply_dirty_from_repo(const char *repo_root,
                          const char *snaptree_dir,
                          int require_cow,
                          FILE *err);

#endif
