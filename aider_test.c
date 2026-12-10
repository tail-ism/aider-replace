/* Strict ANSI C (C89) Expanded Test Suite for Windows Diff Patcher
 * Compile: cl /W4 /D_CRT_SECURE_NO_WARNINGS test_patch.c
 *          (or gcc -std=c89 -Wall -Wextra test_patch.c -o test_patch.exe)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define PATCHER_EXE "aider_replace.exe"
#define TEST_ROOT   "patcher_test_env"

static int g_passed = 0;
static int g_failed = 0;

static void rm_rf(const char *path)
{
    char pattern[MAX_PATH];
    char child[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE hFind;

    _snprintf(pattern, sizeof(pattern), "%s\\*", path);
    hFind = FindFirstFileA(pattern, &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) {
                continue;
            }
            _snprintf(child, sizeof(child), "%s\\%s", path, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                rm_rf(child);
            } else {
                SetFileAttributesA(child, FILE_ATTRIBUTE_NORMAL);
                DeleteFileA(child);
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
    RemoveDirectoryA(path);
}

static void write_bytes_len(const char *path, const char *data, size_t len)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        printf("[FATAL] Cannot write %s\n", path);
        exit(1);
    }
    if (len > 0) {
        fwrite(data, 1, len, fp);
    }
    fclose(fp);
}

static void write_bytes(const char *path, const char *data)
{
    write_bytes_len(path, data, strlen(data));
}

static char *read_file_alloc(const char *path, size_t *out_len)
{
    FILE *fp = fopen(path, "rb");
    char *buf;
    long sz;
    size_t n;

    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < 0) {
        fclose(fp);
        return NULL;
    }
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    n = fread(buf, 1, (size_t)sz, fp);
    buf[n] = '\0';
    fclose(fp);
    if (out_len) *out_len = n;
    return buf;
}

static void print_escaped(const char *label, const char *s)
{
    const char *p;
    printf("       %s: \"", label);
    if (!s) {
        printf("<NULL>\"\n");
        return;
    }
    for (p = s; *p; p++) {
        if (*p == '\n') printf("\\n");
        else if (*p == '\r') printf("\\r");
        else if (*p == '\t') printf("\\t");
        else putchar(*p);
    }
    printf("\"\n");
}

static int file_equals(const char *path, const char *expected)
{
    size_t n = 0;
    char *buf = read_file_alloc(path, &n);
    int eq;
    if (!buf) {
        printf("       [DEBUG] Could not read file: %s\n", path);
        return 0;
    }
    eq = (n == strlen(expected) && memcmp(buf, expected, n) == 0);
    if (!eq) {
        printf("       [DEBUG] Content mismatch in %s:\n", path);
        print_escaped("Expected", expected);
        print_escaped("Actual  ", buf);
    }
    free(buf);
    return eq;
}

static int file_exists(const char *path)
{
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
}

static int dir_exists(const char *path)
{
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
}

static long file_size(const char *path)
{
    FILE *fp = fopen(path, "rb");
    long sz;
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    sz = ftell(fp);
    fclose(fp);
    return sz;
}

static int run_patcher_ex(const char *dir, const char *diff, int check_only, int verbose_on_fail)
{
    char cmd[1024];
    char out_log[MAX_PATH];
    int rc;

    _snprintf(out_log, sizeof(out_log), "%s\\_patcher_out.log", TEST_ROOT);
    if (check_only) {
        _snprintf(cmd, sizeof(cmd), "%s \"%s\" \"%s\" --check >\"%s\" 2>&1",
                  PATCHER_EXE, dir, diff, out_log);
    } else {
        _snprintf(cmd, sizeof(cmd), "%s \"%s\" \"%s\" >\"%s\" 2>&1",
                  PATCHER_EXE, dir, diff, out_log);
    }
    rc = system(cmd);
    if (rc != 0 && verbose_on_fail) {
        char *log_txt = read_file_alloc(out_log, NULL);
        if (log_txt && log_txt[0] != '\0') {
            printf("       [PATCHER OUTPUT] (rc=%d):\n%s", rc, log_txt);
        }
        free(log_txt);
    }
    DeleteFileA(out_log);
    return rc;
}

static int run_patcher(const char *dir, const char *diff, int check_only)
{
    return run_patcher_ex(dir, diff, check_only, 0);
}

static void assert_true(const char *name, int cond)
{
    if (cond) {
        printf("[PASS] %s\n", name);
        g_passed++;
    } else {
        printf("[FAIL] %s\n", name);
        g_failed++;
    }
}

static void setup_env(void)
{
    rm_rf(TEST_ROOT);
    CreateDirectoryA(TEST_ROOT, NULL);
}

/* 1. Create, Modify (preserving LF), and Delete + empty parent dir cleanup */
static void test_basic_crud_and_lf(void)
{
    int rc;
    setup_env();
    CreateDirectoryA(TEST_ROOT "\\sub", NULL);

    write_bytes(TEST_ROOT "\\modify_lf.txt", "line1\nold2\nline3\n");
    write_bytes(TEST_ROOT "\\sub\\delete_me.txt", "bye\n");

    write_bytes(TEST_ROOT "\\test.diff",
                "--- /dev/null\n"
                "+++ b/new_dir/created.txt\n"
                "@@ -0,0 +1,2 @@\n"
                "+alpha\n"
                "+beta\n"
                "--- a/modify_lf.txt\n"
                "+++ b/modify_lf.txt\n"
                "@@ -1,3 +1,3 @@\n"
                " line1\n"
                "-old2\n"
                "+new2\n"
                " line3\n"
                "--- a/sub/delete_me.txt\n"
                "+++ /dev/null\n"
                "@@ -1,1 +0,0 @@\n"
                "-bye\n"
               );

    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\test.diff", 0, 1);
    assert_true("CRUD: exit code 0", rc == 0);
    assert_true("CRUD: created file exists", file_exists(TEST_ROOT "\\new_dir\\created.txt"));
    assert_true("CRUD: LF preserved on modified file",
                file_equals(TEST_ROOT "\\modify_lf.txt", "line1\nnew2\nline3\n"));
    assert_true("CRUD: deleted file removed", !file_exists(TEST_ROOT "\\sub\\delete_me.txt"));
    assert_true("CRUD: empty parent dir removed",
                GetFileAttributesA(TEST_ROOT "\\sub") == INVALID_FILE_ATTRIBUTES);
}

/* 2. Quoted git paths with spaces */
static void test_quoted_spaces_path(void)
{
    int rc;
    setup_env();
    CreateDirectoryA(TEST_ROOT "\\my folder", NULL);
    write_bytes(TEST_ROOT "\\my folder\\my file.txt", "hello\r\n");

    write_bytes(TEST_ROOT "\\quoted.diff",
                "--- \"a/my folder/my file.txt\"\n"
                "+++ \"b/my folder/my file.txt\"\n"
                "@@ -1,1 +1,1 @@\n"
                "-hello\n"
                "+world\n"
               );

    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\quoted.diff", 0, 1);
    assert_true("Quoted path: exit code 0", rc == 0);
    assert_true("Quoted path: CRLF preserved & updated",
                file_equals(TEST_ROOT "\\my folder\\my file.txt", "world\r\n"));
}

/* 3. Multi-hunk partial idempotency (Hunk 1 already applied, Hunk 2 pending) */
static void test_partial_idempotency_multihunk(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\multi.txt",
                "H1_A\nH1_B\nH1_C\n"
                "ctx1\nctx2\nctx3\n"
                "old_tail\n"
               );

    write_bytes(TEST_ROOT "\\multi.diff",
                "--- a/multi.txt\n"
                "+++ b/multi.txt\n"
                "@@ -1,2 +1,4 @@\n"
                "-old_head\n"
                "+H1_A\n"
                "+H1_B\n"
                "+H1_C\n"
                " ctx1\n"
                "@@ -4,2 +6,2 @@\n"
                " ctx3\n"
                "-old_tail\n"
                "+new_tail\n"
               );

    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\multi.diff", 0, 1);
    assert_true("Partial idempotency: exit code 0", rc == 0);
    assert_true("Partial idempotency: hunk 2 applied at shifted offset",
                file_equals(TEST_ROOT "\\multi.txt",
                            "H1_A\nH1_B\nH1_C\nctx1\nctx2\nctx3\nnew_tail\n"));
}

/* 4. Atomic rollback on second-file failure */
static void test_atomic_rollback(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\good.txt", "before\n");
    write_bytes(TEST_ROOT "\\bad.txt", "mismatched_content\n");

    write_bytes(TEST_ROOT "\\atomic.diff",
                "--- a/good.txt\n"
                "+++ b/good.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-before\n"
                "+after\n"
                "--- a/bad.txt\n"
                "+++ b/bad.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-expected_content\n"
                "+wont_apply\n"
               );

    rc = run_patcher(TEST_ROOT, TEST_ROOT "\\atomic.diff", 0);
    assert_true("Atomic rollback: non-zero exit code", rc != 0);
    assert_true("Atomic rollback: first file untouched",
                file_equals(TEST_ROOT "\\good.txt", "before\n"));
}

/* 5. Path traversal, dot-segment alias, duplicate target & reserved device rejection */
static void test_security_and_duplicates(void)
{
    int rc1, rc2, rc3, rc4;
    setup_env();
    write_bytes(TEST_ROOT "\\dup.txt", "a\n");

    write_bytes(TEST_ROOT "\\escape.diff",
                "--- /dev/null\n"
                "+++ b/../evil.txt\n"
                "@@ -0,0 +1,1 @@\n"
                "+pwned\n"
               );
    rc1 = run_patcher(TEST_ROOT, TEST_ROOT "\\escape.diff", 0);
    assert_true("Security: '..' traversal rejected", rc1 != 0);

    write_bytes(TEST_ROOT "\\dup.diff",
                "--- a/dup.txt\n"
                "+++ b/dup.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-a\n"
                "+b\n"
                "--- a/dup.txt\n"
                "+++ b/dup.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-b\n"
                "+c\n"
               );
    rc2 = run_patcher(TEST_ROOT, TEST_ROOT "\\dup.diff", 0);
    assert_true("Manifest: sequential duplicate blocks succeed", rc2 == 0);
    assert_true("Manifest: sequential duplicate blocks chained output",
                file_equals(TEST_ROOT "\\dup.txt", "c\n"));

    write_bytes(TEST_ROOT "\\dot_dup.diff",
                "--- a/dup.txt\n"
                "+++ b/dup.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-c\n"
                "+b\n"
                "--- a/./dup.txt\n"
                "+++ b/./dup.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-b\n"
                "+c\n"
               );
    rc3 = run_patcher(TEST_ROOT, TEST_ROOT "\\dot_dup.diff", 0);
    assert_true("Manifest: dot-segment sequential blocks succeed", rc3 == 0);

    write_bytes(TEST_ROOT "\\dev_nul.diff",
                "--- /dev/null\n"
                "+++ b/NUL\n"
                "@@ -0,0 +1,1 @@\n"
                "+blocked\n"
               );
    rc4 = run_patcher(TEST_ROOT, TEST_ROOT "\\dev_nul.diff", 0);
    assert_true("Security: Windows reserved device name rejected", rc4 != 0);
}

/* 6. Full idempotency (applying the exact same patch twice) */
static void test_full_idempotency(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes(TEST_ROOT "\\idem.txt", "one\ntwo\nthree\n");

    write_bytes(TEST_ROOT "\\idem.diff",
                "--- /dev/null\n"
                "+++ b/created_idem.txt\n"
                "@@ -0,0 +1,2 @@\n"
                "+fresh1\n"
                "+fresh2\n"
                "--- a/idem.txt\n"
                "+++ b/idem.txt\n"
                "@@ -1,3 +1,3 @@\n"
                " one\n"
                "-two\n"
                "+TWO\n"
                " three\n"
               );

    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\idem.diff", 0, 1);
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\idem.diff", 0, 1);
    assert_true("Full idempotency: first run exit code 0", rc1 == 0);
    assert_true("Full idempotency: second run exit code 0", rc2 == 0);
    assert_true("Full idempotency: modified file unchanged on re-run",
                file_equals(TEST_ROOT "\\idem.txt", "one\nTWO\nthree\n"));
    assert_true("Full idempotency: created file unchanged on re-run",
                file_equals(TEST_ROOT "\\created_idem.txt", "fresh1\nfresh2\n"));
}

/* 7. --check dry-run mode */
static void test_check_flag(void)
{
    int rc_ok, rc_bad;
    setup_env();
    write_bytes(TEST_ROOT "\\check.txt", "orig\n");

    write_bytes(TEST_ROOT "\\valid_check.diff",
                "--- a/check.txt\n"
                "+++ b/check.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-orig\n"
                "+modified\n"
               );
    rc_ok = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\valid_check.diff", 1, 1);
    assert_true("--check: valid patch returns 0", rc_ok == 0);
    assert_true("--check: valid patch leaves disk untouched",
                file_equals(TEST_ROOT "\\check.txt", "orig\n"));

    write_bytes(TEST_ROOT "\\invalid_check.diff",
                "--- a/check.txt\n"
                "+++ b/check.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-wrong\n"
                "+modified\n"
               );
    rc_bad = run_patcher(TEST_ROOT, TEST_ROOT "\\invalid_check.diff", 1);
    assert_true("--check: invalid patch returns non-zero", rc_bad != 0);
    assert_true("--check: invalid patch leaves disk untouched",
                file_equals(TEST_ROOT "\\check.txt", "orig\n"));
}

/* 8. Pure addition (+ only) and pure deletion (- only) hunks, including zero-context */
static void test_pure_add_and_delete(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes(TEST_ROOT "\\pure.txt", "keep1\ndrop1\ndrop2\nkeep2\n");

    write_bytes(TEST_ROOT "\\pure.diff",
                "--- a/pure.txt\n"
                "+++ b/pure.txt\n"
                "@@ -0,0 +1,2 @@\n"
                "+head1\n"
                "+head2\n"
                "@@ -1,4 +3,2 @@\n"
                " keep1\n"
                "-drop1\n"
                "-drop2\n"
                " keep2\n"
               );

    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\pure.diff", 0, 1);
    assert_true("Pure add/del: first run exit code 0", rc1 == 0);
    assert_true("Pure add/del: lines inserted and deleted accurately",
                file_equals(TEST_ROOT "\\pure.txt", "head1\nhead2\nkeep1\nkeep2\n"));

    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\pure.diff", 0, 1);
    assert_true("Pure add/del: zero-context re-run idempotent exit code 0", rc2 == 0);
    assert_true("Pure add/del: no duplicate lines on re-run",
                file_equals(TEST_ROOT "\\pure.txt", "head1\nhead2\nkeep1\nkeep2\n"));
}

/* 9. No-newline-at-EOF preservation and restoration */
static void test_no_newline_eof(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes(TEST_ROOT "\\no_nl.txt", "first\nsecond_no_nl");

    write_bytes(TEST_ROOT "\\keep_no_nl.diff",
                "--- a/no_nl.txt\n"
                "+++ b/no_nl.txt\n"
                "@@ -1,2 +1,2 @@\n"
                " first\n"
                "-second_no_nl\n"
                "\\ No newline at end of file\n"
                "+updated_no_nl\n"
                "\\ No newline at end of file\n"
               );

    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\keep_no_nl.diff", 0, 1);
    assert_true("No-newline EOF: exit code 0", rc1 == 0);
    assert_true("No-newline EOF: missing trailing newline preserved",
                file_equals(TEST_ROOT "\\no_nl.txt", "first\nupdated_no_nl"));

    write_bytes(TEST_ROOT "\\add_nl.diff",
                "--- a/no_nl.txt\n"
                "+++ b/no_nl.txt\n"
                "@@ -1,2 +1,2 @@\n"
                " first\n"
                "-updated_no_nl\n"
                "\\ No newline at end of file\n"
                "+updated_with_nl\n"
               );

    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\add_nl.diff", 0, 1);
    assert_true("No-newline EOF: adding trailing newline exit code 0", rc2 == 0);
    assert_true("No-newline EOF: trailing newline added when marker removed",
                file_equals(TEST_ROOT "\\no_nl.txt", "first\nupdated_with_nl\n"));
}

/* 10. UTF-8 BOM + Git extended headers */
static void test_bom_and_git_headers(void)
{
    int rc;
    const char *bom_diff =
        "\xEF\xBB\xBF"
        "diff --git a/git.txt b/git.txt\n"
        "old mode 100644\n"
        "new mode 100755\n"
        "index 1111111..2222222\n"
        "--- a/git.txt\n"
        "+++ b/git.txt\n"
        "@@ -1,1 +1,1 @@\n"
        "-old_git\n"
        "+new_git\n";

    setup_env();
    write_bytes(TEST_ROOT "\\git.txt", "old_git\n");
    write_bytes(TEST_ROOT "\\bom.diff", bom_diff);

    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\bom.diff", 0, 1);
    assert_true("BOM + Git headers: exit code 0", rc == 0);
    assert_true("BOM + Git headers: file updated",
                file_equals(TEST_ROOT "\\git.txt", "new_git\n"));
}

/* 11. Empty file creation and deletion (no @@ hunks) */
static void test_empty_file_ops(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes_len(TEST_ROOT "\\empty_del.txt", "", 0);

    write_bytes(TEST_ROOT "\\empty_create.diff",
                "diff --git a/empty_new.txt b/empty_new.txt\n"
                "new file mode 100644\n"
                "index 0000000..e69de29\n"
                "--- /dev/null\n"
                "+++ b/empty_new.txt\n"
               );
    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\empty_create.diff", 0, 1);
    assert_true("Empty file create: exit code 0", rc1 == 0);
    assert_true("Empty file create: file exists and is 0 bytes",
                file_exists(TEST_ROOT "\\empty_new.txt") &&
                file_size(TEST_ROOT "\\empty_new.txt") == 0);

    write_bytes(TEST_ROOT "\\empty_delete.diff",
                "diff --git a/empty_del.txt b/empty_del.txt\n"
                "deleted file mode 100644\n"
                "index e69de29..0000000\n"
                "--- a/empty_del.txt\n"
                "+++ /dev/null\n"
               );
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\empty_delete.diff", 0, 1);
    assert_true("Empty file delete: exit code 0", rc2 == 0);
    assert_true("Empty file delete: file removed",
                !file_exists(TEST_ROOT "\\empty_del.txt"));
}

/* 12. C-style octal-escaped UTF-8 quoted path */
static void test_c_escaped_path(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\caf\xC3\xA9.txt", "coffee\n");

    write_bytes(TEST_ROOT "\\escaped.diff",
                "--- \"a/caf\\303\\251.txt\"\n"
                "+++ \"b/caf\\303\\251.txt\"\n"
                "@@ -1,1 +1,1 @@\n"
                "-coffee\n"
                "+espresso\n"
               );

    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\escaped.diff", 0, 1);
    assert_true("C-escaped path: exit code 0", rc == 0);
    assert_true("C-escaped path: UTF-8 filename resolved & patched",
                file_equals(TEST_ROOT "\\caf\xC3\xA9.txt", "espresso\n"));
}

/* 13. Truncated hunks and overlapping hunks rejection */
static void test_malformed_hunks(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes(TEST_ROOT "\\mal.txt", "line1\nline2\nline3\n");

    write_bytes(TEST_ROOT "\\truncated.diff",
                "--- a/mal.txt\n"
                "+++ b/mal.txt\n"
                "@@ -1,3 +1,3 @@\n"
                " line1\n"
                "-line2\n"
               );
    rc1 = run_patcher(TEST_ROOT, TEST_ROOT "\\truncated.diff", 0);
    assert_true("Malformed: truncated hunk rejected", rc1 != 0);

    write_bytes(TEST_ROOT "\\overlap.diff",
                "--- a/mal.txt\n"
                "+++ b/mal.txt\n"
                "@@ -1,2 +1,2 @@\n"
                " line1\n"
                "-line2\n"
                "+LINE2\n"
                "@@ -2,2 +2,2 @@\n"
                " line2\n"
                "-line3\n"
                "+LINE3\n"
               );
    rc2 = run_patcher(TEST_ROOT, TEST_ROOT "\\overlap.diff", 0);
    assert_true("Malformed: overlapping hunks rejected", rc2 != 0);
    assert_true("Malformed: target file untouched",
                file_equals(TEST_ROOT "\\mal.txt", "line1\nline2\nline3\n"));
}

/* 14. Very long lines (> 10 KB) verifying dynamic line buffer reallocation */
static void test_very_long_lines(void)
{
    char *orig_buf;
    char *expected_buf;
    char *diff_buf;
    size_t line_len = 12000;
    int rc;

    setup_env();
    orig_buf = (char *)malloc(line_len + 16);
    expected_buf = (char *)malloc(line_len + 16);
    diff_buf = (char *)malloc((line_len * 2) + 256);
    if (!orig_buf || !expected_buf || !diff_buf) {
        printf("[FATAL] Out of memory in test_very_long_lines\n");
        exit(1);
    }

    memset(orig_buf, 'A', line_len);
    orig_buf[line_len] = '\0';
    strcat(orig_buf, "\n");

    memset(expected_buf, 'B', line_len);
    expected_buf[line_len] = '\0';
    strcat(expected_buf, "\n");

    sprintf(diff_buf,
            "--- a/long.txt\n"
            "+++ b/long.txt\n"
            "@@ -1,1 +1,1 @@\n"
            "-%s"
            "+%s",
            orig_buf, expected_buf);

    write_bytes(TEST_ROOT "\\long.txt", orig_buf);
    write_bytes(TEST_ROOT "\\long.diff", diff_buf);

    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\long.diff", 0, 1);
    assert_true("Long lines (>10KB): exit code 0", rc == 0);
    assert_true("Long lines (>10KB): full line matched and replaced without truncation",
                file_equals(TEST_ROOT "\\long.txt", expected_buf));

    free(orig_buf);
    free(expected_buf);
    free(diff_buf);
}

/* 15. Cross-EOL patching: CRLF diff applied to LF file and LF diff applied to CRLF file */
static void test_cross_eol_preservation(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes(TEST_ROOT "\\lf_target.txt", "one\ntwo\nthree\n");
    write_bytes(TEST_ROOT "\\crlf_target.txt", "one\r\ntwo\r\nthree\r\n");

    write_bytes(TEST_ROOT "\\crlf_patch.diff",
                "--- a/lf_target.txt\r\n"
                "+++ b/lf_target.txt\r\n"
                "@@ -1,3 +1,3 @@\r\n"
                " one\r\n"
                "-two\r\n"
                "+TWO\r\n"
                " three\r\n"
               );
    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\crlf_patch.diff", 0, 1);
    assert_true("Cross-EOL: CRLF diff on LF file exit code 0", rc1 == 0);
    assert_true("Cross-EOL: LF target preserves LF line endings",
                file_equals(TEST_ROOT "\\lf_target.txt", "one\nTWO\nthree\n"));

    write_bytes(TEST_ROOT "\\lf_patch.diff",
                "--- a/crlf_target.txt\n"
                "+++ b/crlf_target.txt\n"
                "@@ -1,3 +1,3 @@\n"
                " one\n"
                "-two\n"
                "+TWO\n"
                " three\n"
               );
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\lf_patch.diff", 0, 1);
    assert_true("Cross-EOL: LF diff on CRLF file exit code 0", rc2 == 0);
    assert_true("Cross-EOL: CRLF target preserves CRLF line endings",
                file_equals(TEST_ROOT "\\crlf_target.txt", "one\r\nTWO\r\nthree\r\n"));
}

/* 16. Directory cleanup stops at non-empty parent and preserves target root */
static void test_directory_cleanup_boundaries(void)
{
    int rc1, rc2;
    setup_env();
    CreateDirectoryA(TEST_ROOT "\\a", NULL);
    CreateDirectoryA(TEST_ROOT "\\a\\b", NULL);
    write_bytes(TEST_ROOT "\\a\\keep.txt", "stay\n");
    write_bytes(TEST_ROOT "\\a\\b\\remove.txt", "go\n");

    write_bytes(TEST_ROOT "\\del_nested.diff",
                "--- a/a/b/remove.txt\n"
                "+++ /dev/null\n"
                "@@ -1,1 +0,0 @@\n"
                "-go\n"
               );
    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\del_nested.diff", 0, 1);
    assert_true("Dir cleanup: nested delete exit code 0", rc1 == 0);
    assert_true("Dir cleanup: empty leaf dir 'a\\b' removed", !dir_exists(TEST_ROOT "\\a\\b"));
    assert_true("Dir cleanup: non-empty parent 'a' preserved", dir_exists(TEST_ROOT "\\a"));
    assert_true("Dir cleanup: sibling file preserved", file_exists(TEST_ROOT "\\a\\keep.txt"));

    write_bytes(TEST_ROOT "\\del_last.diff",
                "--- a/a/keep.txt\n"
                "+++ /dev/null\n"
                "@@ -1,1 +0,0 @@\n"
                "-stay\n"
               );
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\del_last.diff", 0, 1);
    assert_true("Dir cleanup: last file delete exit code 0", rc2 == 0);
    assert_true("Dir cleanup: empty dir 'a' removed", !dir_exists(TEST_ROOT "\\a"));
    assert_true("Dir cleanup: target root directory preserved", dir_exists(TEST_ROOT));
}

/* 17. Extended security and case-insensitive duplicate checks */
static void test_extended_security_edge_cases(void)
{
    int rc_drive, rc_unc, rc_ads, rc_dev_dot, rc_case_dup;
    setup_env();
    write_bytes(TEST_ROOT "\\CaseFile.txt", "hello\n");

    write_bytes(TEST_ROOT "\\drive.diff",
                "--- /dev/null\n"
                "+++ b/C:/evil.txt\n"
                "@@ -0,0 +1,1 @@\n"
                "+bad\n"
               );
    rc_drive = run_patcher(TEST_ROOT, TEST_ROOT "\\drive.diff", 0);
    assert_true("Security: drive-letter path rejected", rc_drive != 0);

    write_bytes(TEST_ROOT "\\unc.diff",
                "--- /dev/null\n"
                "+++ b///server/share/evil.txt\n"
                "@@ -0,0 +1,1 @@\n"
                "+bad\n"
               );
    rc_unc = run_patcher(TEST_ROOT, TEST_ROOT "\\unc.diff", 0);
    assert_true("Security: UNC/rooted path rejected", rc_unc != 0);

    write_bytes(TEST_ROOT "\\ads.diff",
                "--- /dev/null\n"
                "+++ b/CaseFile.txt:hidden_stream\n"
                "@@ -0,0 +1,1 @@\n"
                "+bad\n"
               );
    rc_ads = run_patcher(TEST_ROOT, TEST_ROOT "\\ads.diff", 0);
    assert_true("Security: NTFS ADS colon rejected", rc_ads != 0);

    write_bytes(TEST_ROOT "\\dev_com1.diff",
                "--- /dev/null\n"
                "+++ \"b/COM1.txt .\"\n"
                "@@ -0,0 +1,1 @@\n"
                "+bad\n"
               );
    rc_dev_dot = run_patcher(TEST_ROOT, TEST_ROOT "\\com1.diff", 0);
    assert_true("Security: COM1 with extension/trailing dot rejected", rc_dev_dot != 0);

    write_bytes(TEST_ROOT "\\case_dup.diff",
                "--- a/CaseFile.txt\n"
                "+++ b/CaseFile.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-hello\n"
                "+world\n"
                "--- a/casefile.txt\n"
                "+++ b/casefile.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-world\n"
                "+again\n"
               );
    rc_case_dup = run_patcher(TEST_ROOT, TEST_ROOT "\\case_dup.diff", 0);
    assert_true("Manifest: case-insensitive sequential blocks succeed", rc_case_dup == 0);
    assert_true("Manifest: case-insensitive sequential output chained",
                file_equals(TEST_ROOT "\\CaseFile.txt", "again\n"));
}

/* 18. Create conflict (different content) vs idempotent create (identical content) */
static void test_create_conflict_and_idempotency(void)
{
    int rc_same, rc_diff;
    setup_env();
    write_bytes(TEST_ROOT "\\existing.txt", "lineA\nlineB\n");
    write_bytes(TEST_ROOT "\\other.txt", "untouched\n");

    write_bytes(TEST_ROOT "\\create_same.diff",
                "--- /dev/null\n"
                "+++ b/existing.txt\n"
                "@@ -0,0 +1,2 @@\n"
                "+lineA\n"
                "+lineB\n"
               );
    rc_same = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\create_same.diff", 0, 1);
    assert_true("Create idempotency: identical existing file returns 0", rc_same == 0);

    write_bytes(TEST_ROOT "\\create_conflict.diff",
                "--- a/other.txt\n"
                "+++ b/other.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-untouched\n"
                "+changed\n"
                "--- /dev/null\n"
                "+++ b/existing.txt\n"
                "@@ -0,0 +1,1 @@\n"
                "+different_content\n"
               );
    {
        char out_log[MAX_PATH];
        char cmd[1024];
        char *log_txt;
        _snprintf(out_log, sizeof(out_log), "%s\\_create_conflict.log", TEST_ROOT);
        _snprintf(cmd, sizeof(cmd), "%s \"%s\" \"%s\\create_conflict.diff\" >\"%s\" 2>&1",
                  PATCHER_EXE, TEST_ROOT, TEST_ROOT, out_log);
        rc_diff = system(cmd);
        log_txt = read_file_alloc(out_log, NULL);
        assert_true("Create conflict: differing existing file rejected", rc_diff != 0);
        assert_true("Create conflict: diagnostic names conflicting file",
                    log_txt != NULL && strstr(log_txt, "existing.txt") != NULL);
        assert_true("Create conflict: atomic rollback preserved other.txt",
                    file_equals(TEST_ROOT "\\other.txt", "untouched\n"));
        free(log_txt);
        DeleteFileA(out_log);
    }
}

/* 19. Delete file rejection when disk has extra trailing lines */
static void test_delete_trailing_lines_rejected(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\partial_del.txt", "line1\nextra_unaccounted_line\n");

    write_bytes(TEST_ROOT "\\bad_del.diff",
                "--- a/partial_del.txt\n"
                "+++ /dev/null\n"
                "@@ -1,1 +0,0 @@\n"
                "-line1\n"
               );
    rc = run_patcher(TEST_ROOT, TEST_ROOT "\\bad_del.diff", 0);
    assert_true("Delete mismatch: extra trailing lines rejected", rc != 0);
    assert_true("Delete mismatch: file remains intact on disk",
                file_equals(TEST_ROOT "\\partial_del.txt", "line1\nextra_unaccounted_line\n"));
}

/* 20. Removing a trailing newline from a file that previously had one */
static void test_remove_trailing_newline(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\strip_nl.txt", "first\nsecond_with_nl\n");

    write_bytes(TEST_ROOT "\\strip_nl.diff",
                "--- a/strip_nl.txt\n"
                "+++ b/strip_nl.txt\n"
                "@@ -1,2 +1,2 @@\n"
                " first\n"
                "-second_with_nl\n"
                "+second_without_nl\n"
                "\\ No newline at end of file\n"
               );
    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\strip_nl.diff", 0, 1);
    assert_true("No-newline EOF: removing trailing newline exit code 0", rc == 0);
    assert_true("No-newline EOF: trailing newline stripped from file",
                file_equals(TEST_ROOT "\\strip_nl.txt", "first\nsecond_without_nl"));
}

/* 21. Pure deletion at EOF and pure addition at EOF (zero trailing context) */
static void test_pure_ops_at_eof(void)
{
    int rc1, rc2, rc3, rc4;
    setup_env();
    write_bytes(TEST_ROOT "\\eof_ops.txt", "keep1\nkeep2\ndel_eof\n");

    write_bytes(TEST_ROOT "\\del_eof.diff",
                "--- a/eof_ops.txt\n"
                "+++ b/eof_ops.txt\n"
                "@@ -2,2 +2,1 @@\n"
                " keep2\n"
                "-del_eof\n"
               );
    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\del_eof.diff", 0, 1);
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\del_eof.diff", 0, 1);
    assert_true("Pure EOF delete: first run exit code 0", rc1 == 0);
    assert_true("Pure EOF delete: second run idempotent exit code 0", rc2 == 0);
    assert_true("Pure EOF delete: tail removed cleanly",
                file_equals(TEST_ROOT "\\eof_ops.txt", "keep1\nkeep2\n"));

    write_bytes(TEST_ROOT "\\add_eof.diff",
                "--- a/eof_ops.txt\n"
                "+++ b/eof_ops.txt\n"
                "@@ -2,1 +2,2 @@\n"
                " keep2\n"
                "+added_eof\n"
               );
    rc3 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\add_eof.diff", 0, 1);
    rc4 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\add_eof.diff", 0, 1);
    assert_true("Pure EOF add: first run exit code 0", rc3 == 0);
    assert_true("Pure EOF add: second run idempotent exit code 0", rc4 == 0);
    assert_true("Pure EOF add: line appended cleanly without duplicates",
                file_equals(TEST_ROOT "\\eof_ops.txt", "keep1\nkeep2\nadded_eof\n"));
}

/* 22. Hunk line-count overflow rejection */
static void test_hunk_line_overflow(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\overflow.txt", "a\nb\n");

    write_bytes(TEST_ROOT "\\overflow.diff",
                "--- a/overflow.txt\n"
                "+++ b/overflow.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-a\n"
                "+A\n"
                "+extra_unexpected_plus_line\n"
               );
    rc = run_patcher(TEST_ROOT, TEST_ROOT "\\overflow.diff", 0);
    assert_true("Malformed: hunk line count overflow rejected", rc != 0);
    assert_true("Malformed: overflow target untouched",
                file_equals(TEST_ROOT "\\overflow.txt", "a\nb\n"));
}

/* 23. Single-line hunk header shorthand (@@ -1 +1 @@ without ,1 counts) */
static void test_single_line_hunk_shorthand(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\short.txt", "old_single\n");

    write_bytes(TEST_ROOT "\\short.diff",
                "--- a/short.txt\n"
                "+++ b/short.txt\n"
                "@@ -1 +1 @@\n"
                "-old_single\n"
                "+new_single\n"
               );
    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\short.diff", 0, 1);
    assert_true("Shorthand hunk (@@ -1 +1 @@): exit code 0", rc == 0);
    assert_true("Shorthand hunk: updated accurately",
                file_equals(TEST_ROOT "\\short.txt", "new_single\n"));
}

/* 24. Creating a file with no trailing newline */
static void test_create_file_no_trailing_newline(void)
{
    int rc1, rc2;
    setup_env();

    write_bytes(TEST_ROOT "\\create_no_nl.diff",
                "--- /dev/null\n"
                "+++ b/brand_new_no_nl.txt\n"
                "@@ -0,0 +1,2 @@\n"
                "+first_line\n"
                "+last_line_no_nl\n"
                "\\ No newline at end of file\n"
               );
    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\create_no_nl.diff", 0, 1);
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\create_no_nl.diff", 0, 1);
    assert_true("Create no-newline: first run exit code 0", rc1 == 0);
    assert_true("Create no-newline: second run idempotent exit code 0", rc2 == 0);
    assert_true("Create no-newline: exact bytes written without trailing EOL",
                file_equals(TEST_ROOT "\\brand_new_no_nl.txt", "first_line\nlast_line_no_nl"));
}

/* 25. CLI errors, missing diff file, and empty diff rejection */
static void test_cli_and_empty_diff(void)
{
    char cmd[512];
    int rc_args, rc_missing, rc_empty;

    setup_env();
    write_bytes(TEST_ROOT "\\empty.diff", "# just a comment, no ---/+++ headers\n");

    _snprintf(cmd, sizeof(cmd), "%s >nul 2>&1", PATCHER_EXE);
    rc_args = system(cmd);
    assert_true("CLI: missing arguments rejected", rc_args != 0);

    rc_missing = run_patcher(TEST_ROOT, TEST_ROOT "\\does_not_exist.diff", 0);
    assert_true("CLI: nonexistent diff file rejected", rc_missing != 0);

    rc_empty = run_patcher(TEST_ROOT, TEST_ROOT "\\empty.diff", 0);
    assert_true("CLI: diff with zero file entries rejected", rc_empty != 0);
}

/* 26. Regression: Cross-file rename/copy headers rejected cleanly */
static void test_reg_rename_copy_rejected(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\old_name.txt", "content\n");

    write_bytes(TEST_ROOT "\\rename.diff",
                "diff --git a/old_name.txt b/new_name.txt\n"
                "similarity index 90%\n"
                "rename from old_name.txt\n"
                "rename to new_name.txt\n"
                "--- a/old_name.txt\n"
                "+++ b/new_name.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-content\n"
                "+renamed_content\n"
               );
    rc = run_patcher(TEST_ROOT, TEST_ROOT "\\rename.diff", 0);
    assert_true("Regression (Rename): cross-file rename rejected", rc != 0);
    assert_true("Regression (Rename): original file untouched",
                file_equals(TEST_ROOT "\\old_name.txt", "content\n"));
    assert_true("Regression (Rename): destination file not created",
                !file_exists(TEST_ROOT "\\new_name.txt"));
}

/* 27. Regression: Win32 trailing space/dot canonicalization & duplicate bypass prevention */
static void test_reg_trailing_space_dot_canonicalization(void)
{
    int rc_dup1, rc_dup2, rc_norm;
    setup_env();
    write_bytes(TEST_ROOT "\\canon.txt", "v1\n");

    /* Unquoted trailing space vs clean path */
    write_bytes(TEST_ROOT "\\space_dup.diff",
                "--- a/canon.txt\n"
                "+++ b/canon.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-v1\n"
                "+v2\n"
                "--- a/canon.txt   \n"
                "+++ b/canon.txt   \n"
                "@@ -1,1 +1,1 @@\n"
                "-v2\n"
                "+v3\n"
               );
    rc_dup1 = run_patcher(TEST_ROOT, TEST_ROOT "\\space_dup.diff", 0);
    assert_true("Regression (Win32 path): trailing space sequential blocks succeed", rc_dup1 == 0);
    assert_true("Regression (Win32 path): trailing space chained output",
                file_equals(TEST_ROOT "\\canon.txt", "v3\n"));

    /* Quoted trailing dot/space alias vs clean path */
    write_bytes(TEST_ROOT "\\dot_space_dup.diff",
                "--- a/canon.txt\n"
                "+++ b/canon.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-v3\n"
                "+v2\n"
                "--- \"a/canon.txt .\"\n"
                "+++ \"b/canon.txt .\"\n"
                "@@ -1,1 +1,1 @@\n"
                "-v2\n"
                "+v3\n"
               );
    rc_dup2 = run_patcher(TEST_ROOT, TEST_ROOT "\\dot_space_dup.diff", 0);
    assert_true("Regression (Win32 path): trailing dot+space sequential blocks succeed", rc_dup2 == 0);

    /* Single entry with trailing dots/spaces in directory and filename normalizes cleanly */
    write_bytes(TEST_ROOT "\\norm_ok.diff",
                "--- /dev/null\n"
                "+++ \"b/sub_dir . /clean.txt .\"\n"
                "@@ -0,0 +1,1 @@\n"
                "+normalized\n"
               );
    rc_norm = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\norm_ok.diff", 0, 1);
    assert_true("Regression (Win32 path): trailing dot/space path canonicalized & created", rc_norm == 0);
    assert_true("Regression (Win32 path): canonical file readable at clean path",
                file_equals(TEST_ROOT "\\sub_dir\\clean.txt", "normalized\n"));
}

/* 28. Regression: Phase 1 parent-directory file collision check (atomic rollback) */
static void test_reg_parent_file_collision(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\valid_first.txt", "before\n");
    /* Create a regular file named 'blocker' where a parent directory is expected */
    write_bytes(TEST_ROOT "\\blocker", "i am a file, not a directory\n");

    write_bytes(TEST_ROOT "\\collision.diff",
                "--- a/valid_first.txt\n"
                "+++ b/valid_first.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-before\n"
                "+after\n"
                "--- /dev/null\n"
                "+++ b/blocker/child.txt\n"
                "@@ -0,0 +1,1 @@\n"
                "+blocked\n"
               );
    rc = run_patcher(TEST_ROOT, TEST_ROOT "\\collision.diff", 0);
    assert_true("Regression (Dir collision): file-as-parent rejected in Phase 1", rc != 0);
    assert_true("Regression (Dir collision): atomic rollback preserved valid_first.txt",
                file_equals(TEST_ROOT "\\valid_first.txt", "before\n"));
}

/* 29. Regression: OP_CREATE line offset validation & EOL style consistency */
static void test_reg_create_offset_and_eol(void)
{
    int rc_bad_offset, rc_eol_mismatch;
    setup_env();

    /* Malformed OP_CREATE hunk with wrong starting line (@@ -0,0 +5,1 @@) */
    write_bytes(TEST_ROOT "\\bad_create_offset.diff",
                "--- /dev/null\n"
                "+++ b/offset_err.txt\n"
                "@@ -0,0 +5,1 @@\n"
                "+line1\n"
               );
    rc_bad_offset = run_patcher(TEST_ROOT, TEST_ROOT "\\bad_create_offset.diff", 0);
    assert_true("Regression (Create offset): non-1 new_start rejected", rc_bad_offset != 0);

    /* Existing file has LF, diff attempts to create with CRLF -> must reject mismatch */
    write_bytes(TEST_ROOT "\\eol_check.txt", "line1\nline2\n");
    write_bytes(TEST_ROOT "\\crlf_create.diff",
                "--- /dev/null\r\n"
                "+++ b/eol_check.txt\r\n"
                "@@ -0,0 +1,2 @@\r\n"
                "+line1\r\n"
                "+line2\r\n"
               );
    rc_eol_mismatch = run_patcher(TEST_ROOT, TEST_ROOT "\\crlf_create.diff", 0);
    assert_true("Regression (Create EOL): CRLF create over LF file rejected", rc_eol_mismatch != 0);
}

/* 30. Regression: No-newline-at-EOF marker following a pure context line (' ') */
static void test_reg_no_newline_on_context_line(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\ctx_no_nl.txt", "old_line1\nunchanged_tail\n");

    write_bytes(TEST_ROOT "\\ctx_no_nl.diff",
                "--- a/ctx_no_nl.txt\n"
                "+++ b/ctx_no_nl.txt\n"
                "@@ -1,2 +1,2 @@\n"
                "-old_line1\n"
                "+new_line1\n"
                " unchanged_tail\n"
                "\\ No newline at end of file\n"
               );
    rc = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\ctx_no_nl.diff", 0, 1);
    assert_true("Regression (Context no-NL): exit code 0", rc == 0);
    assert_true("Regression (Context no-NL): trailing newline removed after context line",
                file_equals(TEST_ROOT "\\ctx_no_nl.txt", "new_line1\nunchanged_tail"));
}

/* 31. Exact-context alignment when @@ line numbers are shifted (unambiguous match) */
static void test_shifted_hunk_exact_alignment(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes(TEST_ROOT "\\shifted.txt",
                "header1\nheader2\nheader3\n"
                "anchor_before\n"
                "target_old\n"
                "anchor_after\n"
                "footer1\n"
               );
    write_bytes(TEST_ROOT "\\shifted.diff",
                "--- a/shifted.txt\n"
                "+++ b/shifted.txt\n"
                "@@ -1,3 +1,3 @@\n"
                " anchor_before\n"
                "-target_old\n"
                "+target_new\n"
                " anchor_after\n"
               );
    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\shifted.diff", 0, 1);
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\shifted.diff", 0, 1);
    assert_true("Shifted hunk: unambiguous exact context aligns cleanly", rc1 == 0);
    assert_true("Shifted hunk: re-run idempotent at shifted offset", rc2 == 0);
    assert_true("Shifted hunk: content replaced accurately",
                file_equals(TEST_ROOT "\\shifted.txt",
                            "header1\nheader2\nheader3\nanchor_before\ntarget_new\nanchor_after\nfooter1\n"));
}

/* 32. Ambiguous shifted hunk rejected (refuses to guess when 2+ exact matches exist) */
static void test_ambiguous_shifted_hunk_rejected(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\ambig.txt", "prefix\ndup_block\nmiddle\ndup_block\n");
    write_bytes(TEST_ROOT "\\ambig.diff",
                "--- a/ambig.txt\n"
                "+++ b/ambig.txt\n"
                "@@ -1,1 +1,1 @@\n"
                "-dup_block\n"
                "+replaced\n"
               );
    rc = run_patcher(TEST_ROOT, TEST_ROOT "\\ambig.diff", 0);
    assert_true("Ambiguous shifted hunk: rejected cleanly", rc != 0);
    assert_true("Ambiguous shifted hunk: target file untouched",
                file_equals(TEST_ROOT "\\ambig.txt", "prefix\ndup_block\nmiddle\ndup_block\n"));
}

/* 33. <<<<<<< SEARCH / ======= / >>>>>>> REPLACE blocks + idempotency */
static void test_search_replace_blocks(void)
{
    int rc1, rc2;
    setup_env();
    write_bytes(TEST_ROOT "\\sr.txt", "alpha\nbeta_old\ngamma\n");
    write_bytes(TEST_ROOT "\\sr.diff",
                "--- a/sr.txt\n+++ b/sr.txt\n"
                "<<<<<<< SEARCH\nalpha\nbeta_old\n=======\nalpha\nbeta_new\n>>>>>>> REPLACE\n");
    rc1 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\sr.diff", 0, 1);
    rc2 = run_patcher_ex(TEST_ROOT, TEST_ROOT "\\sr.diff", 0, 1);
    assert_true("SEARCH/REPLACE: applied & idempotent", rc1 == 0 && rc2 == 0);
    assert_true("SEARCH/REPLACE: output exact", file_equals(TEST_ROOT "\\sr.txt", "alpha\nbeta_new\ngamma\n"));
}

/* 34. Ambiguous SEARCH block rejected cleanly */
static void test_ambiguous_search_replace_rejected(void)
{
    int rc;
    setup_env();
    write_bytes(TEST_ROOT "\\sr_ambig.txt", "dup\nmid\ndup\n");
    write_bytes(TEST_ROOT "\\sr_ambig.diff",
                "--- a/sr_ambig.txt\n+++ b/sr_ambig.txt\n"
                "<<<<<<< SEARCH\ndup\n=======\nnew\n>>>>>>> REPLACE\n");
    rc = run_patcher(TEST_ROOT, TEST_ROOT "\\sr_ambig.diff", 0);
    assert_true("Ambiguous SEARCH/REPLACE: rejected", rc != 0);
}

int main(void)
{
    test_basic_crud_and_lf();
    test_quoted_spaces_path();
    test_partial_idempotency_multihunk();
    test_atomic_rollback();
    test_security_and_duplicates();
    test_full_idempotency();
    test_check_flag();
    test_pure_add_and_delete();
    test_no_newline_eof();
    test_bom_and_git_headers();
    test_empty_file_ops();
    test_c_escaped_path();
    test_malformed_hunks();
    test_very_long_lines();
    test_cross_eol_preservation();
    test_directory_cleanup_boundaries();
    test_extended_security_edge_cases();
    test_create_conflict_and_idempotency();
    test_delete_trailing_lines_rejected();
    test_remove_trailing_newline();
    test_pure_ops_at_eof();
    test_hunk_line_overflow();
    test_single_line_hunk_shorthand();
    test_create_file_no_trailing_newline();
    test_cli_and_empty_diff();
    test_reg_rename_copy_rejected();
    test_reg_trailing_space_dot_canonicalization();
    test_reg_parent_file_collision();
    test_reg_create_offset_and_eol();
    test_reg_no_newline_on_context_line();
    test_shifted_hunk_exact_alignment();
    test_ambiguous_shifted_hunk_rejected();
    test_search_replace_blocks();
    test_ambiguous_search_replace_rejected();

    rm_rf(TEST_ROOT);
    printf("\nSummary: %d passed, %d failed\n", g_passed, g_failed);
    return (g_failed == 0) ? 0 : 1;
}
