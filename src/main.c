#include "cli.h"

#include <stdio.h>

int main(int argc, char **argv) {
    struct snaptree_command command;
    const char *error = NULL;

    if (snaptree_parse_command(argc - 1, argv + 1, &command, &error) != 0) {
        fprintf(stderr, "%s\n", error);
        return 2;
    }

    return snaptree_execute(&command, stdout, stderr);
}
