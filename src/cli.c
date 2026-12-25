#include "cli.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_add(int argc, char **argv, struct snaptree_command *out, const char **error);
static int parse_list(int argc, char **argv, struct snaptree_command *out, const char **error);
static int parse_remove(int argc, char **argv, struct snaptree_command *out, const char **error);
static int parse_prune(int argc, char **argv, struct snaptree_command *out, const char **error);
static int set_error(const char **error, const char *message);

int snaptree_parse_duration(const char *spec, long *seconds_out) {
    char *end = NULL;
    unsigned long value;
    unsigned long mult = 1;

    if (spec == NULL || *spec == '\0' || seconds_out == NULL) {
        return 1;
    }

    if (strcmp(spec, "now") == 0 || strcmp(spec, "0") == 0) {
        *seconds_out = 0;
        return 0;
    }

    if (!isdigit((unsigned char) spec[0])) {
        return 1;
    }

    errno = 0;
    value = strtoul(spec, &end, 10);
    if (errno == ERANGE || end == spec || end == NULL) {
        return 1;
    }

    if (*end == '\0') {
        mult = 1;
    } else if (end[1] != '\0') {
        return 1;
    } else {
        switch (*end) {
            case 's':
                mult = 1;
                break;
            case 'm':
                mult = 60;
                break;
            case 'h':
                mult = 3600;
                break;
            case 'd':
                mult = 86400;
                break;
            case 'w':
                mult = 604800;
                break;
            default:
                return 1;
        }
    }

    if (value > (unsigned long) LONG_MAX / mult) {
        return 1;
    }

    *seconds_out = (long) (value * mult);
    return 0;
}

int snaptree_parse_command(int argc, char **argv, struct snaptree_command *out, const char **error) {
    memset(out, 0, sizeof(*out));

    if (argc == 0) {
        out->type = SNAPTREE_COMMAND_LIST;
        return 0;
    }

    if (strcmp(argv[0], "help") == 0 || strcmp(argv[0], "--help") == 0 || strcmp(argv[0], "-h") == 0) {
        out->type = SNAPTREE_COMMAND_HELP;
        return 0;
    }

    if (strcmp(argv[0], "version") == 0 || strcmp(argv[0], "--version") == 0 || strcmp(argv[0], "-V") == 0) {
        out->type = SNAPTREE_COMMAND_VERSION;
        return 0;
    }

    if (strcmp(argv[0], "add") == 0) {
        return parse_add(argc - 1, argv + 1, out, error);
    }

    if (strcmp(argv[0], "list") == 0) {
        return parse_list(argc - 1, argv + 1, out, error);
    }

    if (strcmp(argv[0], "remove") == 0) {
        return parse_remove(argc - 1, argv + 1, out, error);
    }

    if (strcmp(argv[0], "prune") == 0) {
        return parse_prune(argc - 1, argv + 1, out, error);
    }

    return set_error(error, "unknown subcommand; run `git snaptree help`");
}

void snaptree_print_version(FILE *stream) {
    fprintf(stream, "git-snaptree %s\n", SNAPTREE_VERSION);
}

void snaptree_print_help(FILE *stream) {
    fprintf(stream,
            "git-snaptree -- fast copy-on-write Git worktrees\n"
            "\n"
            "Usage:\n"
            "  git snaptree                                   list snaptrees\n"
            "  git snaptree list [--porcelain] [-v]           list snaptrees\n"
            "  git snaptree add [options] <path> [commit-ish] create a snaptree\n"
            "  git snaptree remove [-f] [--porcelain] <path>  remove a snaptree\n"
            "  git snaptree prune [options]                   clean up stale metadata\n"
            "  git snaptree version | --version               show version\n"
            "  git snaptree help                              show this help\n"
            "\n"
            "Options:\n"
            "  add    -b <branch>            create a new branch at <commit-ish> (default HEAD)\n"
            "  add    -B <branch>            create or reset a branch at <commit-ish> (default HEAD)\n"
            "  add    -d/--detach            detach HEAD at <commit-ish>\n"
            "  add    -f/--force             checkout branch even if checked out in another worktree\n"
            "  add    --[no-]track           set up branch tracking mode\n"
            "  add    --[no-]guess-remote    match new branch name with a remote-tracking branch\n"
            "  add    --clean                do not copy untracked/ignored files from main repo\n"
            "  add    --include-dirty        also copy dirty tracked files from main repo\n"
            "  add    --require-cow          fail instead of falling back to non-CoW copy\n"
            "  add    --porcelain            tab-separated machine-readable output\n"
            "  list   --porcelain            machine-readable stanza output\n"
            "  list   -v/--verbose           show extra info (creation commit)\n"
            "  remove -f/--force             remove even if snaptree has uncommitted changes\n"
            "  remove --porcelain            tab-separated machine-readable output\n"
            "  prune  -n/--dry-run           report what would be pruned without deleting\n"
            "  prune  -v/--verbose           print each entry as it is removed\n"
            "  prune  --expire <dur>         only prune entries older than <dur>\n"
            "  prune  --porcelain            tab-separated machine-readable output\n"
            "\n"
            "Inside a snaptree, use standard git commands:\n"
            "  git status, git diff, git add, git commit, git rebase\n"
            "\n"
            "To extract work from a snaptree into the main repo:\n"
            "  git cherry-pick <commit>   (commits share the object store)\n");
}

static int parse_add(int argc, char **argv, struct snaptree_command *out, const char **error) {
    int i;
    int positional = 0;
    int after_double_dash = 0;

    out->type = SNAPTREE_COMMAND_ADD;

    for (i = 0; i < argc; i++) {
        if (!after_double_dash) {
            if (strcmp(argv[i], "-b") == 0) {
                if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                    return set_error(error, "usage: git snaptree add [-b <branch>] <path> [commit-ish]");
                }
                out->new_branch = argv[++i];
                continue;
            } else if (strcmp(argv[i], "-B") == 0) {
                if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                    return set_error(error, "usage: git snaptree add [-B <branch>] <path> [commit-ish]");
                }
                out->reset_branch = argv[++i];
                continue;
            } else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--detach") == 0) {
                out->detach = 1;
                continue;
            } else if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--force") == 0) {
                out->force = 1;
                continue;
            } else if (strcmp(argv[i], "--track") == 0) {
                out->track = 1;
                continue;
            } else if (strcmp(argv[i], "--no-track") == 0) {
                out->track = -1;
                continue;
            } else if (strcmp(argv[i], "--guess-remote") == 0) {
                out->guess_remote = 1;
                continue;
            } else if (strcmp(argv[i], "--no-guess-remote") == 0) {
                out->guess_remote = -1;
                continue;
            } else if (strcmp(argv[i], "--clean") == 0) {
                out->clean = 1;
                continue;
            } else if (strcmp(argv[i], "--include-dirty") == 0) {
                out->include_dirty = 1;
                continue;
            } else if (strcmp(argv[i], "--require-cow") == 0) {
                out->require_cow = 1;
                continue;
            } else if (strcmp(argv[i], "--porcelain") == 0) {
                out->porcelain = 1;
                continue;
            } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
                out->type = SNAPTREE_COMMAND_HELP;
                return 0;
            } else if (strcmp(argv[i], "--") == 0) {
                after_double_dash = 1;
                continue;
            } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
                return set_error(error, "usage: git snaptree add [options] <path> [commit-ish]");
            }
        }

        if (positional == 0) {
            out->path = argv[i];
            positional++;
        } else if (positional == 1) {
            out->base = argv[i];
            positional++;
        } else {
            return set_error(error, "usage: git snaptree add [options] <path> [commit-ish]");
        }
    }

    if (out->new_branch != NULL && out->reset_branch != NULL) {
        return set_error(error, "options -b and -B cannot be used together");
    }
    if (out->detach && (out->new_branch != NULL || out->reset_branch != NULL)) {
        return set_error(error, "options -b/-B and --detach cannot be used together");
    }

    if (out->path == NULL) {
        return set_error(error, "usage: git snaptree add [options] <path> [commit-ish]");
    }

    return 0;
}

static int parse_remove(int argc, char **argv, struct snaptree_command *out, const char **error) {
    int i;
    int after_double_dash = 0;

    out->type = SNAPTREE_COMMAND_REMOVE;

    for (i = 0; i < argc; i++) {
        if (!after_double_dash) {
            if (strcmp(argv[i], "--force") == 0 || strcmp(argv[i], "-f") == 0) {
                out->force = 1;
                continue;
            } else if (strcmp(argv[i], "--porcelain") == 0) {
                out->porcelain = 1;
                continue;
            } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
                out->type = SNAPTREE_COMMAND_HELP;
                return 0;
            } else if (strcmp(argv[i], "--") == 0) {
                after_double_dash = 1;
                continue;
            } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
                return set_error(error, "usage: git snaptree remove [-f] [--porcelain] <path>");
            }
        }

        if (out->path == NULL) {
            out->path = argv[i];
        } else {
            return set_error(error, "usage: git snaptree remove [-f] [--porcelain] <path>");
        }
    }

    if (out->path == NULL) {
        return set_error(error, "usage: git snaptree remove [-f] [--porcelain] <path>");
    }

    return 0;
}

static int parse_prune(int argc, char **argv, struct snaptree_command *out, const char **error) {
    int i;

    out->type = SNAPTREE_COMMAND_PRUNE;

    for (i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--dry-run") == 0 || strcmp(argv[i], "-n") == 0) {
            out->dry_run = 1;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            out->verbose = 1;
        } else if (strcmp(argv[i], "--porcelain") == 0) {
            out->porcelain = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            out->type = SNAPTREE_COMMAND_HELP;
            return 0;
        } else if (strcmp(argv[i], "--expire") == 0 || strncmp(argv[i], "--expire=", 9) == 0) {
            const char *spec;
            if (argv[i][8] == '=') {
                spec = argv[i] + 9;
            } else {
                if (i + 1 >= argc) {
                    return set_error(error, "usage: git snaptree prune [--expire <duration>]");
                }
                spec = argv[++i];
            }
            out->expire = spec;
            if (snaptree_parse_duration(spec, &out->expire_seconds) != 0) {
                return set_error(error, "invalid --expire duration (expected e.g. now, 0, 30m, 12h, 7d, 2w)");
            }
            out->has_expire = 1;
        } else {
            return set_error(error, "usage: git snaptree prune [-n] [-v] [--porcelain] [--expire <duration>]");
        }
    }

    return 0;
}

static int parse_list(int argc, char **argv, struct snaptree_command *out, const char **error) {
    int i;

    out->type = SNAPTREE_COMMAND_LIST;

    for (i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--porcelain") == 0) {
            out->porcelain = 1;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            out->verbose = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            out->type = SNAPTREE_COMMAND_HELP;
            return 0;
        } else {
            return set_error(error, "usage: git snaptree list [--porcelain] [-v]");
        }
    }

    return 0;
}

static int set_error(const char **error, const char *message) {
    if (error != NULL) {
        *error = message;
    }

    return 1;
}
