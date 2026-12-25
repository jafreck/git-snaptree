#ifndef GIT_SNAPTREE_UTIL_H
#define GIT_SNAPTREE_UTIL_H

#include <stddef.h>
#include <stdio.h>
#include <time.h>

#if defined(__GNUC__) || defined(__clang__)
#define SNAPTREE_PRINTF_FMT(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define SNAPTREE_PRINTF_FMT(fmt_idx, arg_idx)
#endif

struct env_pair {
    const char *name;
    const char *value;
};

struct command_result {
    int exit_code;
    char *output;
    size_t length;
};

struct strlist {
    char **items;
    size_t count;
    size_t capacity;
};

void strlist_init(struct strlist *list);
void strlist_free(struct strlist *list);
int strlist_push(struct strlist *list, const char *value);
int strlist_contains(const struct strlist *list, const char *needle);
void strlist_sort(struct strlist *list);

int run_command_capture(const char *cwd,
                        const struct env_pair *envs,
                        size_t env_count,
                        char *const argv[],
                        struct command_result *result);

char *trim_output(char *text);
char *xstrdup(const char *value);
int xasprintf(char **out, const char *format, ...) SNAPTREE_PRINTF_FMT(2, 3);
int parse_git_bool_strict(const char *value, int *out);
int parse_git_bool(const char *value);

char *join_path(const char *left, const char *right);
char *path_basename(const char *path);
char *absolute_path(const char *path);
int is_safe_relative_subpath(const char *path);
int is_self_or_ancestor(const char *candidate, const char *target);

int ensure_directory(const char *path);
int ensure_parent_directory(const char *path);
char *create_unique_subdir(const char *parent_dir, const char *prefix);
int path_exists(const char *path);
int is_symlink(const char *path);
int is_real_directory(const char *path);
int is_empty_directory(const char *path);
int remove_tree(const char *path);
int remove_path(const char *path);

int write_text_file(const char *path, const char *content);
char *read_text_file(const char *path);
void format_utc_timestamp(time_t t, char *buf, size_t buf_size);
void random_hex_suffix(char *buf, size_t byte_count);

int clone_tree(const char *src, const char *dst, int require_cow, FILE *err);

#endif
