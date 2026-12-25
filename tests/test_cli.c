#include "unity.h"
#include "../src/cli.h"

#include <string.h>

static struct snaptree_command cmd;
static const char *error;

void setUp(void) {
    memset(&cmd, 0, sizeof(cmd));
    error = NULL;
}

void tearDown(void) {}

/* --- help ----------------------------------------------------------- */

void test_no_args_gives_list(void) {
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(0, NULL, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_LIST, cmd.type);
}

void test_help_subcommand(void) {
    char *argv[] = { "help" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
}

void test_dash_h(void) {
    char *argv[] = { "-h" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
}

void test_dash_dash_help(void) {
    char *argv[] = { "--help" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
}

void test_subcommand_help_flags(void) {
    char *argv_add_h[] = { "add", "-h" };
    char *argv_add_help[] = { "add", "--help" };
    char *argv_list_h[] = { "list", "-h" };
    char *argv_list_help[] = { "list", "--help" };
    char *argv_rm_h[] = { "remove", "-h" };
    char *argv_rm_help[] = { "remove", "--help" };
    char *argv_prune_h[] = { "prune", "-h" };
    char *argv_prune_help[] = { "prune", "--help" };
    char *argv_add_dash_h_path[] = { "add", "--", "-h" };
    char *argv_rm_dash_h_path[] = { "remove", "--", "-h" };

    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_add_h, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_add_help, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_list_h, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_list_help, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_rm_h, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_rm_help, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_prune_h, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_prune_help, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_HELP, cmd.type);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv_add_dash_h_path, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_ADD, cmd.type);
    TEST_ASSERT_EQUAL_STRING("-h", cmd.path);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv_rm_dash_h_path, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("-h", cmd.path);
}

/* --- version -------------------------------------------------------- */

void test_version_subcommand(void) {
    char *argv[] = { "version" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_VERSION, cmd.type);
}

void test_dash_dash_version(void) {
    char *argv[] = { "--version" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_VERSION, cmd.type);
}

void test_dash_cap_v(void) {
    char *argv[] = { "-V" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_VERSION, cmd.type);
}

/* --- add ------------------------------------------------------------ */

void test_add_with_path(void) {
    char *argv[] = { "add", "../repo.agent-1" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_ADD, cmd.type);
    TEST_ASSERT_EQUAL_STRING("../repo.agent-1", cmd.path);
    TEST_ASSERT_NULL(cmd.base);
}

void test_add_with_path_and_base(void) {
    char *argv[] = { "add", "/tmp/snaptree", "main" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_ADD, cmd.type);
    TEST_ASSERT_EQUAL_STRING("/tmp/snaptree", cmd.path);
    TEST_ASSERT_EQUAL_STRING("main", cmd.base);
}

void test_add_no_args_fails(void) {
    char *argv[] = { "add" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_add_too_many_args_fails(void) {
    char *argv[] = { "add", "path", "base", "extra" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(4, argv, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_add_flags_after_positionals(void) {
    char *argv[] = { "add", "../wt", "HEAD", "--require-cow", "--porcelain" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(5, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_ADD, cmd.type);
    TEST_ASSERT_EQUAL_STRING("../wt", cmd.path);
    TEST_ASSERT_EQUAL_STRING("HEAD", cmd.base);
    TEST_ASSERT_EQUAL_INT(1, cmd.require_cow);
    TEST_ASSERT_EQUAL_INT(1, cmd.porcelain);
}

void test_add_removed_flags_fail(void) {
    char *argv1[] = { "add", "--scratch-root", "/tmp/s", "../wt" };
    char *argv2[] = { "add", "--no-scratch-symlinks", "../wt" };
    char *argv3[] = { "add", "--seed", "rust-1", "../wt" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(4, argv1, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(3, argv2, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(4, argv3, &cmd, &error));
}

void test_add_double_dash_allows_dash_path(void) {
    char *argv[] = { "add", "--", "-weird-dir", "HEAD" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(4, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_ADD, cmd.type);
    TEST_ASSERT_EQUAL_STRING("-weird-dir", cmd.path);
    TEST_ASSERT_EQUAL_STRING("HEAD", cmd.base);
}

void test_add_clean_and_include_dirty(void) {
    char *argv1[] = { "add", "--clean", "../wt" };
    char *argv2[] = { "add", "../wt", "HEAD", "--include-dirty" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv1, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(1, cmd.clean);
    TEST_ASSERT_EQUAL_INT(0, cmd.include_dirty);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(4, argv2, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(0, cmd.clean);
    TEST_ASSERT_EQUAL_INT(1, cmd.include_dirty);
}

void test_add_branch_flags(void) {
    char *argv_b[] = { "add", "-b", "feat/new", "../wt", "main" };
    char *argv_B[] = { "add", "-B", "feat/reset", "../wt" };
    char *argv_d[] = { "add", "-d", "../wt", "main" };
    char *argv_detach[] = { "add", "--detach", "-f", "../wt", "main" };
    char *argv_track[] = { "add", "-b", "feat", "--track", "--guess-remote", "../wt", "origin/feat" };
    char *argv_notrack[] = { "add", "-b", "feat", "--no-track", "--no-guess-remote", "../wt", "origin/feat" };
    char *argv_override[] = { "add", "--track", "--no-track", "--no-guess-remote", "--guess-remote", "../wt" };

    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(5, argv_b, &cmd, &error));
    TEST_ASSERT_EQUAL_STRING("feat/new", cmd.new_branch);
    TEST_ASSERT_NULL(cmd.reset_branch);
    TEST_ASSERT_EQUAL_INT(0, cmd.detach);
    TEST_ASSERT_EQUAL_STRING("../wt", cmd.path);
    TEST_ASSERT_EQUAL_STRING("main", cmd.base);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(4, argv_B, &cmd, &error));
    TEST_ASSERT_EQUAL_STRING("feat/reset", cmd.reset_branch);
    TEST_ASSERT_NULL(cmd.new_branch);
    TEST_ASSERT_NULL(cmd.base);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(4, argv_d, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(1, cmd.detach);
    TEST_ASSERT_EQUAL_STRING("main", cmd.base);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(5, argv_detach, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(1, cmd.detach);
    TEST_ASSERT_EQUAL_INT(1, cmd.force);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(7, argv_track, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(1, cmd.track);
    TEST_ASSERT_EQUAL_INT(1, cmd.guess_remote);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(7, argv_notrack, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(-1, cmd.track);
    TEST_ASSERT_EQUAL_INT(-1, cmd.guess_remote);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(6, argv_override, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(-1, cmd.track);
    TEST_ASSERT_EQUAL_INT(1, cmd.guess_remote);
}

void test_add_branch_flag_errors(void) {
    char *argv_b_missing[] = { "add", "../wt", "-b" };
    char *argv_B_empty[] = { "add", "-B", "", "../wt" };
    char *argv_b_and_B[] = { "add", "-b", "a", "-B", "b", "../wt" };
    char *argv_b_and_d[] = { "add", "-b", "a", "-d", "../wt" };
    char *argv_B_and_detach[] = { "add", "-B", "a", "--detach", "../wt" };

    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(3, argv_b_missing, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
    error = NULL;
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(4, argv_B_empty, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
    error = NULL;
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(6, argv_b_and_B, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
    error = NULL;
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(5, argv_b_and_d, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
    error = NULL;
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(5, argv_B_and_detach, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

/* --- list ----------------------------------------------------------- */

void test_list(void) {
    char *argv[] = { "list" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_LIST, cmd.type);
}

void test_list_with_args_fails(void) {
    char *argv[] = { "list", "extra" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_list_porcelain(void) {
    char *argv[] = { "list", "--porcelain" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_LIST, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.porcelain);
}

void test_list_verbose(void) {
    char *argv[] = { "list", "-v" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_LIST, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.verbose);
}

void test_list_verbose_long(void) {
    char *argv[] = { "list", "--verbose" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_LIST, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.verbose);
}

/* --- remove --------------------------------------------------------- */

void test_remove(void) {
    char *argv[] = { "remove", "../repo.agent-1" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("../repo.agent-1", cmd.path);
}

void test_remove_no_path_fails(void) {
    char *argv[] = { "remove" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_remove_with_force(void) {
    char *argv[] = { "remove", "/tmp/sb", "--force" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("/tmp/sb", cmd.path);
    TEST_ASSERT_EQUAL_INT(1, cmd.force);
}

void test_remove_force_before_path(void) {
    char *argv[] = { "remove", "--force", "/tmp/sb" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("/tmp/sb", cmd.path);
    TEST_ASSERT_EQUAL_INT(1, cmd.force);
}

void test_remove_short_force(void) {
    char *argv[] = { "remove", "-f", "/tmp/sb" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("/tmp/sb", cmd.path);
    TEST_ASSERT_EQUAL_INT(1, cmd.force);
}

void test_remove_short_force_after_path(void) {
    char *argv[] = { "remove", "/tmp/sb", "-f" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(3, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("/tmp/sb", cmd.path);
    TEST_ASSERT_EQUAL_INT(1, cmd.force);
}

void test_remove_porcelain(void) {
    char *argv[] = { "remove", "--porcelain", "-f", "/tmp/sb" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(4, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("/tmp/sb", cmd.path);
    TEST_ASSERT_EQUAL_INT(1, cmd.force);
    TEST_ASSERT_EQUAL_INT(1, cmd.porcelain);
}

void test_remove_extra_arg_fails(void) {
    char *argv[] = { "remove", "/tmp/a", "/tmp/b" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(3, argv, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_remove_double_dash_allows_dash_path(void) {
    char *argv[] = { "remove", "-f", "--", "-weird-dir" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(4, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_REMOVE, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.force);
    TEST_ASSERT_EQUAL_STRING("-weird-dir", cmd.path);
}

/* --- prune ---------------------------------------------------------- */

void test_prune(void) {
    char *argv[] = { "prune" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(1, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_PRUNE, cmd.type);
}

void test_prune_dry_run(void) {
    char *argv[] = { "prune", "--dry-run" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_PRUNE, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.dry_run);
}

void test_prune_verbose(void) {
    char *argv[] = { "prune", "-v" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_PRUNE, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.verbose);
}

void test_prune_verbose_long(void) {
    char *argv[] = { "prune", "--verbose" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_PRUNE, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.verbose);
}

void test_prune_unknown_flag_fails(void) {
    char *argv1[] = { "prune", "--unknown" };
    char *argv2[] = { "prune", "--prune-seeds" };
    char *argv3[] = { "prune", "--seed-expire", "7d" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv1, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv2, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(3, argv3, &cmd, &error));
}

void test_prune_short_dry_run(void) {
    char *argv[] = { "prune", "-n" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_PRUNE, cmd.type);
    TEST_ASSERT_EQUAL_INT(1, cmd.dry_run);
}

void test_prune_expire_now(void) {
    char *argv[] = { "prune", "--expire", "now", "--porcelain" };
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(4, argv, &cmd, &error));
    TEST_ASSERT_EQUAL(SNAPTREE_COMMAND_PRUNE, cmd.type);
    TEST_ASSERT_EQUAL_STRING("now", cmd.expire);
    TEST_ASSERT_EQUAL_INT(1, cmd.has_expire);
    TEST_ASSERT_EQUAL_INT64(0, cmd.expire_seconds);
    TEST_ASSERT_EQUAL_INT(1, cmd.porcelain);
}

void test_prune_expire_equals_syntax(void) {
    char *argv_ok[] = { "prune", "--expire=2h" };
    char *argv_bad[] = { "prune", "--expire=bogus" };
    char *argv_empty[] = { "prune", "--expire=" };

    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_command(2, argv_ok, &cmd, &error));
    TEST_ASSERT_EQUAL_INT(1, cmd.has_expire);
    TEST_ASSERT_EQUAL_INT64(7200, cmd.expire_seconds);
    TEST_ASSERT_EQUAL_STRING("2h", cmd.expire);

    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv_bad, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);

    error = NULL;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv_empty, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_prune_expire_missing_value_fails(void) {
    char *argv[] = { "prune", "--expire" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_prune_expire_invalid_fails(void) {
    char *argv[] = { "prune", "--expire", "bogus" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(3, argv, &cmd, &error));
    TEST_ASSERT_NOT_NULL(error);
}

void test_parse_duration_values(void) {
    long secs = -1;
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_duration("now", &secs));
    TEST_ASSERT_EQUAL_INT64(0, secs);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_duration("0", &secs));
    TEST_ASSERT_EQUAL_INT64(0, secs);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_duration("45s", &secs));
    TEST_ASSERT_EQUAL_INT64(45, secs);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_duration("5m", &secs));
    TEST_ASSERT_EQUAL_INT64(300, secs);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_duration("2h", &secs));
    TEST_ASSERT_EQUAL_INT64(7200, secs);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_duration("3d", &secs));
    TEST_ASSERT_EQUAL_INT64(259200, secs);
    TEST_ASSERT_EQUAL_INT(0, snaptree_parse_duration("1w", &secs));
    TEST_ASSERT_EQUAL_INT64(604800, secs);
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_duration("", &secs));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_duration("12ms", &secs));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_duration("+5m", &secs));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_duration(" 5m", &secs));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_duration("999999999999999999999999w", &secs));
}

/* --- unknown & removed subcommands ---------------------------------- */

void test_unknown_and_removed_subcommands_fail(void) {
    char *argv1[] = { "frobnicate" };
    char *argv2[] = { "status" };
    char *argv3[] = { "scratch-path", "../wt" };
    char *argv4[] = { "seed", "list" };
    char *argv5[] = { "repair" };
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(1, argv1, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(1, argv2, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv3, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(2, argv4, &cmd, &error));
    TEST_ASSERT_NOT_EQUAL(0, snaptree_parse_command(1, argv5, &cmd, &error));
}

/* --- runner --------------------------------------------------------- */

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_no_args_gives_list);
    RUN_TEST(test_help_subcommand);
    RUN_TEST(test_dash_h);
    RUN_TEST(test_dash_dash_help);
    RUN_TEST(test_subcommand_help_flags);

    RUN_TEST(test_version_subcommand);
    RUN_TEST(test_dash_dash_version);
    RUN_TEST(test_dash_cap_v);

    RUN_TEST(test_add_with_path);
    RUN_TEST(test_add_with_path_and_base);
    RUN_TEST(test_add_no_args_fails);
    RUN_TEST(test_add_too_many_args_fails);
    RUN_TEST(test_add_flags_after_positionals);
    RUN_TEST(test_add_removed_flags_fail);
    RUN_TEST(test_add_double_dash_allows_dash_path);
    RUN_TEST(test_add_clean_and_include_dirty);
    RUN_TEST(test_add_branch_flags);
    RUN_TEST(test_add_branch_flag_errors);

    RUN_TEST(test_list);
    RUN_TEST(test_list_with_args_fails);
    RUN_TEST(test_list_porcelain);
    RUN_TEST(test_list_verbose);
    RUN_TEST(test_list_verbose_long);

    RUN_TEST(test_remove);
    RUN_TEST(test_remove_no_path_fails);
    RUN_TEST(test_remove_with_force);
    RUN_TEST(test_remove_force_before_path);
    RUN_TEST(test_remove_short_force);
    RUN_TEST(test_remove_short_force_after_path);
    RUN_TEST(test_remove_porcelain);
    RUN_TEST(test_remove_extra_arg_fails);
    RUN_TEST(test_remove_double_dash_allows_dash_path);

    RUN_TEST(test_prune);
    RUN_TEST(test_prune_dry_run);
    RUN_TEST(test_prune_verbose);
    RUN_TEST(test_prune_verbose_long);
    RUN_TEST(test_prune_unknown_flag_fails);
    RUN_TEST(test_prune_short_dry_run);
    RUN_TEST(test_prune_expire_now);
    RUN_TEST(test_prune_expire_equals_syntax);
    RUN_TEST(test_prune_expire_missing_value_fails);
    RUN_TEST(test_prune_expire_invalid_fails);
    RUN_TEST(test_parse_duration_values);

    RUN_TEST(test_unknown_and_removed_subcommands_fail);

    return UNITY_END();
}
