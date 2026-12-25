#ifndef GIT_SNAPTREE_CLI_H
#define GIT_SNAPTREE_CLI_H

#include <stdio.h>

#ifndef SNAPTREE_VERSION
#define SNAPTREE_VERSION "dev"
#endif

enum snaptree_command_type {
    SNAPTREE_COMMAND_HELP,
    SNAPTREE_COMMAND_VERSION,
    SNAPTREE_COMMAND_ADD,
    SNAPTREE_COMMAND_LIST,
    SNAPTREE_COMMAND_REMOVE,
    SNAPTREE_COMMAND_PRUNE
};

struct snaptree_command {
    enum snaptree_command_type type;
    const char *path;
    const char *base;
    const char *new_branch;
    const char *reset_branch;
    int detach;
    int track;
    int guess_remote;
    int force;
    int dry_run;
    int verbose;
    int porcelain;
    const char *expire;
    int has_expire;
    long expire_seconds;
    int require_cow;
    int clean;
    int include_dirty;
};

int snaptree_parse_command(int argc, char **argv, struct snaptree_command *out, const char **error);
int snaptree_parse_duration(const char *spec, long *seconds_out);
int snaptree_execute(const struct snaptree_command *command, FILE *out, FILE *err);
void snaptree_print_help(FILE *stream);
void snaptree_print_version(FILE *stream);

#endif
