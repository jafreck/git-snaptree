#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "unity.h"
#include "../src/state.h"
#include "../src/util.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *tmp_gitdir;

void setUp(void) {
    tmp_gitdir = create_unique_subdir("/tmp", "snaptree-state");
    TEST_ASSERT_NOT_NULL(tmp_gitdir);
}

void tearDown(void) {
    if (tmp_gitdir != NULL) {
        remove_tree(tmp_gitdir);
        free(tmp_gitdir);
        tmp_gitdir = NULL;
    }
}

void test_write_and_load_state_roundtrip(void) {
    struct snaptree_state in;
    struct snaptree_state out;
    char *wt_dir = worktree_gitdir_path(tmp_gitdir, "wt-1");
    char *sidecar = join_path(wt_dir, "snaptree");
    char *gitdir_file = join_path(wt_dir, "gitdir");

    TEST_ASSERT_EQUAL_INT(0, ensure_directory(wt_dir));
    TEST_ASSERT_EQUAL_INT(0, write_text_file(gitdir_file, "/tmp/some-wt/.git\n"));

    init_snaptree_state(&in);
    in.creation_commit = xstrdup("0123456789abcdef0123456789abcdef01234567");
    in.created_at = xstrdup("2026-01-01T00:00:00Z");
    TEST_ASSERT_EQUAL_INT(0, write_state_file(sidecar, &in, NULL));
    free_snaptree_state(&in);

    init_snaptree_state(&out);
    TEST_ASSERT_EQUAL_INT(0, load_snaptree_by_id(tmp_gitdir, "wt-1", &out, NULL));
    TEST_ASSERT_EQUAL_STRING("wt-1", out.id);
    TEST_ASSERT_EQUAL_STRING("0123456789abcdef0123456789abcdef01234567", out.creation_commit);
    TEST_ASSERT_EQUAL_STRING("2026-01-01T00:00:00Z", out.created_at);
    TEST_ASSERT_EQUAL_STRING("/tmp/some-wt", out.path);
    free_snaptree_state(&out);

    free(wt_dir);
    free(sidecar);
    free(gitdir_file);
}

void test_load_rejects_malformed_sidecar_and_clears_state(void) {
    struct snaptree_state st;
    char *wt_dir = worktree_gitdir_path(tmp_gitdir, "wt-bad");
    char *sidecar = join_path(wt_dir, "snaptree");

    TEST_ASSERT_EQUAL_INT(0, ensure_directory(wt_dir));

    /* Trailing garbage in format= */
    TEST_ASSERT_EQUAL_INT(0, write_text_file(sidecar,
        "format=1abc\ncreation_commit=deadbeef\ncreated_at=2026-01-01T00:00:00Z\n"));
    init_snaptree_state(&st);
    TEST_ASSERT_NOT_EQUAL(0, load_snaptree_by_id(tmp_gitdir, "wt-bad", &st, NULL));
    TEST_ASSERT_NULL(st.creation_commit);
    TEST_ASSERT_NULL(st.created_at);

    /* Empty creation_commit= */
    TEST_ASSERT_EQUAL_INT(0, write_text_file(sidecar,
        "format=1\ncreation_commit=\ncreated_at=2026-01-01T00:00:00Z\n"));
    TEST_ASSERT_NOT_EQUAL(0, load_snaptree_by_id(tmp_gitdir, "wt-bad", &st, NULL));
    TEST_ASSERT_NULL(st.creation_commit);

    /* Unknown key after valid keys must leave state cleared */
    TEST_ASSERT_EQUAL_INT(0, write_text_file(sidecar,
        "format=1\ncreation_commit=deadbeef\ncreated_at=2026-01-01T00:00:00Z\nextra=1\n"));
    TEST_ASSERT_NOT_EQUAL(0, load_snaptree_by_id(tmp_gitdir, "wt-bad", &st, NULL));
    TEST_ASSERT_NULL(st.creation_commit);
    TEST_ASSERT_NULL(st.created_at);

    free(wt_dir);
    free(sidecar);
}

void test_list_snaptree_ids_sorted_and_ignores_plain_worktrees(void) {
    struct strlist ids;
    char *wt_z = worktree_gitdir_path(tmp_gitdir, "z-wt");
    char *wt_a = worktree_gitdir_path(tmp_gitdir, "a-wt");
    char *wt_plain = worktree_gitdir_path(tmp_gitdir, "plain-wt");
    char *sidecar_z = join_path(wt_z, "snaptree");
    char *sidecar_a = join_path(wt_a, "snaptree");

    TEST_ASSERT_EQUAL_INT(0, ensure_directory(wt_z));
    TEST_ASSERT_EQUAL_INT(0, ensure_directory(wt_a));
    TEST_ASSERT_EQUAL_INT(0, ensure_directory(wt_plain));
    TEST_ASSERT_EQUAL_INT(0, write_text_file(sidecar_z, "format=1\ncreation_commit=abc\n"));
    TEST_ASSERT_EQUAL_INT(0, write_text_file(sidecar_a, "format=1\ncreation_commit=def\n"));

    strlist_init(&ids);
    TEST_ASSERT_EQUAL_INT(0, list_snaptree_ids(tmp_gitdir, &ids, NULL));
    TEST_ASSERT_EQUAL_UINT(2, ids.count);
    TEST_ASSERT_EQUAL_STRING("a-wt", ids.items[0]);
    TEST_ASSERT_EQUAL_STRING("z-wt", ids.items[1]);
    strlist_free(&ids);

    free(wt_z);
    free(wt_a);
    free(wt_plain);
    free(sidecar_z);
    free(sidecar_a);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_write_and_load_state_roundtrip);
    RUN_TEST(test_load_rejects_malformed_sidecar_and_clears_state);
    RUN_TEST(test_list_snaptree_ids_sorted_and_ignores_plain_worktrees);
    return UNITY_END();
}
