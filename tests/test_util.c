#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "unity.h"
#include "../src/git.h"
#include "../src/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void setUp(void) {}
void tearDown(void) {}

void test_strlist_push_and_contains(void) {
    struct strlist list;
    int i;
    char buf[16];

    strlist_init(&list);
    TEST_ASSERT_EQUAL_UINT(0, list.count);
    TEST_ASSERT_EQUAL_INT(0, strlist_contains(&list, "a"));

    for (i = 0; i < 20; i++) {
        sprintf(buf, "item-%d", i);
        TEST_ASSERT_EQUAL_INT(0, strlist_push(&list, buf));
    }

    TEST_ASSERT_EQUAL_UINT(20, list.count);
    TEST_ASSERT_EQUAL_INT(1, strlist_contains(&list, "item-0"));
    TEST_ASSERT_EQUAL_INT(1, strlist_contains(&list, "item-19"));
    TEST_ASSERT_EQUAL_INT(0, strlist_contains(&list, "item-20"));

    strlist_free(&list);
    TEST_ASSERT_EQUAL_UINT(0, list.count);
    TEST_ASSERT_NULL(list.items);
}

void test_parse_git_bool(void) {
    TEST_ASSERT_EQUAL_INT(1, parse_git_bool("true"));
    TEST_ASSERT_EQUAL_INT(1, parse_git_bool("TRUE"));
    TEST_ASSERT_EQUAL_INT(1, parse_git_bool("1"));
    TEST_ASSERT_EQUAL_INT(1, parse_git_bool("yes"));
    TEST_ASSERT_EQUAL_INT(1, parse_git_bool("On"));
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool("false"));
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool("0"));
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool("no"));
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool(""));
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool(NULL));
}

void test_is_safe_relative_subpath(void) {
    TEST_ASSERT_EQUAL_INT(1, is_safe_relative_subpath("target"));
    TEST_ASSERT_EQUAL_INT(1, is_safe_relative_subpath("apps/web/node_modules"));
    TEST_ASSERT_EQUAL_INT(1, is_safe_relative_subpath(".next"));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath(NULL));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath(""));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath("/abs/path"));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath("."));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath(".."));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath("a/../b"));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath("a/./b"));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath("a//b"));
    TEST_ASSERT_EQUAL_INT(0, is_safe_relative_subpath("a/b/"));
}

void test_is_self_or_ancestor(void) {
    TEST_ASSERT_EQUAL_INT(1, is_self_or_ancestor("/a/b", "/a/b"));
    TEST_ASSERT_EQUAL_INT(1, is_self_or_ancestor("/a/b", "/a/b/c"));
    TEST_ASSERT_EQUAL_INT(0, is_self_or_ancestor("/a/b", "/a/bc"));
    TEST_ASSERT_EQUAL_INT(0, is_self_or_ancestor("/a/b/c", "/a/b"));
}

void test_join_path_and_basename(void) {
    char *p1 = join_path("/tmp/foo", "bar");
    char *p2 = join_path("/tmp/foo/", "bar");
    char *b1 = path_basename("/tmp/foo/bar/");
    char *b2 = path_basename("single");

    TEST_ASSERT_EQUAL_STRING("/tmp/foo/bar", p1);
    TEST_ASSERT_EQUAL_STRING("/tmp/foo/bar", p2);
    TEST_ASSERT_EQUAL_STRING("bar", b1);
    TEST_ASSERT_EQUAL_STRING("single", b2);

    free(p1);
    free(p2);
    free(b1);
    free(b2);
}

void test_strlist_sort(void) {
    struct strlist list;
    strlist_init(&list);
    TEST_ASSERT_EQUAL_INT(0, strlist_push(&list, "charlie"));
    TEST_ASSERT_EQUAL_INT(0, strlist_push(&list, "alpha"));
    TEST_ASSERT_EQUAL_INT(0, strlist_push(&list, "bravo"));
    strlist_sort(&list);
    TEST_ASSERT_EQUAL_STRING("alpha", list.items[0]);
    TEST_ASSERT_EQUAL_STRING("bravo", list.items[1]);
    TEST_ASSERT_EQUAL_STRING("charlie", list.items[2]);
    strlist_free(&list);
}

void test_parse_git_bool_strict(void) {
    int out = -1;
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool_strict("on", &out));
    TEST_ASSERT_EQUAL_INT(1, out);
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool_strict("Off", &out));
    TEST_ASSERT_EQUAL_INT(0, out);
    TEST_ASSERT_EQUAL_INT(0, parse_git_bool_strict("false", &out));
    TEST_ASSERT_EQUAL_INT(0, out);
    TEST_ASSERT_NOT_EQUAL(0, parse_git_bool_strict("bogus", &out));
    TEST_ASSERT_NOT_EQUAL(0, parse_git_bool_strict("trueeeeeeeeeeeeeeeee", &out));
    TEST_ASSERT_NOT_EQUAL(0, parse_git_bool_strict("", &out));
}

void test_absolute_path_edge_cases(void) {
    char *dir = create_unique_subdir("/tmp", "snaptree-ut");
    char *resolved_dir;
    char *with_slash;
    char *abs_with_slash;
    char *expected;

    TEST_ASSERT_NOT_NULL(dir);
    TEST_ASSERT_NULL(absolute_path(""));
    TEST_ASSERT_NULL(absolute_path(NULL));

    resolved_dir = absolute_path(dir);
    TEST_ASSERT_NOT_NULL(resolved_dir);
    TEST_ASSERT_EQUAL_INT(0, xasprintf(&with_slash, "%s/nonexistent-child///", dir));
    TEST_ASSERT_EQUAL_INT(0, xasprintf(&expected, "%s/nonexistent-child", resolved_dir));

    abs_with_slash = absolute_path(with_slash);
    TEST_ASSERT_NOT_NULL(abs_with_slash);
    TEST_ASSERT_EQUAL_STRING(expected, abs_with_slash);

    free(abs_with_slash);
    free(expected);
    free(with_slash);
    free(resolved_dir);
    TEST_ASSERT_EQUAL_INT(0, rmdir(dir));
    free(dir);
}

void test_is_symlink_and_real_directory(void) {
    char *dir = create_unique_subdir("/tmp", "snaptree-sym");
    char *target;
    char *link_path;

    TEST_ASSERT_NOT_NULL(dir);
    target = join_path(dir, "real");
    link_path = join_path(dir, "link");
    TEST_ASSERT_NOT_NULL(target);
    TEST_ASSERT_NOT_NULL(link_path);
    TEST_ASSERT_EQUAL_INT(0, ensure_directory(target));
    TEST_ASSERT_EQUAL_INT(0, symlink(target, link_path));

    TEST_ASSERT_EQUAL_INT(1, is_real_directory(target));
    TEST_ASSERT_EQUAL_INT(0, is_symlink(target));
    TEST_ASSERT_EQUAL_INT(1, is_symlink(link_path));
    TEST_ASSERT_EQUAL_INT(0, is_real_directory(link_path));

    remove_tree(dir);
    free(dir);
    free(target);
    free(link_path);
}

void test_run_command_capture_multi_chunk(void) {
    struct command_result res;
    char *argv[] = {
        "sh", "-c",
        "awk 'BEGIN { for (i = 0; i < 1000; i++) printf \"0123456789abcdef\\n\" }'",
        NULL
    };
    memset(&res, 0, sizeof(res));
    TEST_ASSERT_EQUAL_INT(0, run_command_capture(NULL, NULL, 0, argv, &res));
    TEST_ASSERT_EQUAL_INT(0, res.exit_code);
    TEST_ASSERT_EQUAL_UINT(17000, res.length);
    TEST_ASSERT_EQUAL_UINT(17000, strlen(res.output));
    free(res.output);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_strlist_push_and_contains);
    RUN_TEST(test_strlist_sort);
    RUN_TEST(test_parse_git_bool);
    RUN_TEST(test_parse_git_bool_strict);
    RUN_TEST(test_is_safe_relative_subpath);
    RUN_TEST(test_is_self_or_ancestor);
    RUN_TEST(test_join_path_and_basename);
    RUN_TEST(test_absolute_path_edge_cases);
    RUN_TEST(test_is_symlink_and_real_directory);
    RUN_TEST(test_run_command_capture_multi_chunk);

    return UNITY_END();
}
