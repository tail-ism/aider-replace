/* Strict ANSI C (C89) Atomic Two-Phase Unified Diff Patcher - Windows
 * Compile: cl /W4 /D_CRT_SECURE_NO_WARNINGS aider_replace.c /Fe:aider_replace.exe
 *      or: gcc -std=c89 -Wall -Wextra aider_replace.c -o aider_replace.exe
 */
#include "path_win32.h"
#include "hunk_io.h"
#include "manifest.h"
#include "apply_create.h"
#include "apply_modify.h"

static void run_manifest_pass(const char *clean_dir, const char *diff_path,
                              const ManifestList *manifest, int exec_mode,
                              int *patched, int *errors)
{
    FILE *dfp;
    VFileCache vcache;
    size_t i;
    *patched = 0;
    *errors = 0;
    vcache_init(&vcache);
    dfp = fopen(diff_path, "rb");
    if (!dfp) {
        (*errors)++;
        return;
    }

    for (i = 0; i < manifest->count; i++) {
        const ManifestEntry *entry = &manifest->entries[i];
        int res = (entry->op == OP_CREATE)
                  ? process_create_entry(dfp, clean_dir, entry, exec_mode, &vcache)
                  : process_modify_or_delete_entry(dfp, clean_dir, entry, exec_mode, &vcache);
        if (res == PATCH_APPLIED) (*patched)++;
        else (*errors)++;
    }
    vcache_free(&vcache);
    fclose(dfp);
}

int main(int argc, char *argv[])
{
    char clean_dir[MAX_PATH];
    size_t len;
    int check_only = (argc == 4 && strcmp(argv[3], "--check") == 0);
    int patched = 0, errors = 0;
    ManifestList manifest;

    if (!check_only && argc != 3) {
        printf("Usage: %s <target_directory> <patch.diff> [--check]\n", argv[0]);
        return 1;
    }
    if (strlen(argv[1]) >= sizeof(clean_dir)) return 1;
    strcpy(clean_dir, argv[1]);
    len = strlen(clean_dir);
    while (len > 0 && (clean_dir[len - 1] == '\\' || clean_dir[len - 1] == '/')) clean_dir[--len] = '\0';

    if (!build_manifest(argv[2], &manifest) || manifest.count == 0) {
        manifest_free(&manifest);
        return 1;
    }

    if (check_only) {
        run_manifest_pass(clean_dir, argv[2], &manifest, MODE_CHECK_VERBOSE, &patched, &errors);
        manifest_free(&manifest);
        return (errors == 0) ? 0 : 1;
    }

    run_manifest_pass(clean_dir, argv[2], &manifest, MODE_VALIDATE_SILENT, &patched, &errors);
    if (errors > 0) {
        printf("[ABORT] Validation failed (%d error(s)). Zero files modified on disk.\n", errors);
        manifest_free(&manifest);
        return 1;
    }

    run_manifest_pass(clean_dir, argv[2], &manifest, MODE_COMMIT, &patched, &errors);
    manifest_free(&manifest);
    if (errors > 0) return 1;
    printf("[DONE] Total files patched: %d\n", patched);
    return 0;
}
