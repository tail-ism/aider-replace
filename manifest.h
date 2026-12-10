#ifndef MANIFEST_H
#define MANIFEST_H

#include "hunk_io.h"

#define OP_MODIFY 1
#define OP_CREATE 2
#define OP_DELETE 3

typedef struct {
    int op;
    char rel_path[MAX_PATH];
    long diff_offset;
} ManifestEntry;
typedef struct {
    ManifestEntry *entries;
    size_t count;
    size_t capacity;
} ManifestList;

static void manifest_init(ManifestList *m)
{
    m->entries = NULL;
    m->count = 0;
    m->capacity = 0;
}
static void manifest_free(ManifestList *m)
{
    free(m->entries);
    m->entries = NULL;
    m->count = 0;
    m->capacity = 0;
}

static int manifest_push(ManifestList *m, int op, const char *rel_path, long diff_offset)
{
    ManifestEntry *entry;
    if (m->count >= m->capacity) {
        size_t new_cap = (m->capacity == 0) ? 32 : m->capacity * 2;
        ManifestEntry *new_entries = (ManifestEntry *)realloc(m->entries, new_cap * sizeof(ManifestEntry));
        if (!new_entries) return 0;
        m->entries = new_entries;
        m->capacity = new_cap;
    }
    entry = &m->entries[m->count++];
    entry->op = op;
    strcpy(entry->rel_path, rel_path);
    entry->diff_offset = diff_offset;
    return 1;
}

static int build_manifest(const char *diff_path, ManifestList *manifest)
{
    FILE *dfp = fopen(diff_path, "rb");
    DynLine dl;
    char minus_rel[MAX_PATH], plus_rel[MAX_PATH];
    long old_rem = 0, new_rem = 0, line_start_offset = 0, current_minus_offset = 0;
    int have_minus = 0, in_file_block = 0, first_line = 1, sr_state = 0, errors = 0, rc;
    unsigned long line_no = 0;

    if (!dfp) {
        printf("[ERR] Could not open patch file: %s\n", diff_path);
        return 0;
    }
    manifest_init(manifest);
    dynline_init(&dl);
    minus_rel[0] = '\0';
    plus_rel[0] = '\0';

    while (1) {
        char *p;
        int in_hunk = (old_rem > 0 || new_rem > 0);
        line_start_offset = ftell(dfp);
        rc = dynline_readline(dfp, &dl);
        if (rc == 0) break;
        line_no++;
        if (rc < 0) {
            printf("[ERR] OOM at line %lu\n", line_no);
            errors++;
            break;
        }

        p = dl.data;
        if (first_line) {
            first_line = 0;
            if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
                p += 3;
                line_start_offset += 3;
            }
        }
        if (sr_state == 1) {
            if (strncmp(p, "=======", 7) == 0) sr_state = 2;
            continue;
        } else if (sr_state == 2) {
            if (strncmp(p, ">>>>>>> REPLACE", 15) == 0) sr_state = 0;
            continue;
        } else if (!in_hunk && strncmp(p, "<<<<<<< SEARCH", 14) == 0) {
            if (!in_file_block) {
                printf("[ERR] Line %lu: SEARCH block without file header\n", line_no);
                errors++;
                break;
            }
            sr_state = 1;
            continue;
        } else if (!in_hunk && strncmp(p, "diff ", 5) == 0) {
            have_minus = 0;
            in_file_block = 0;
        } else if (!in_hunk && strncmp(p, "--- ", 4) == 0) {
            current_minus_offset = line_start_offset;
            have_minus = 0;
            in_file_block = 0;
            if (!normalize_diff_path(p + 4, minus_rel, sizeof(minus_rel))) {
                printf("[ERR] Line %lu: Invalid source path: %s", line_no, p + 4);
                errors++;
            } else have_minus = 1;
        } else if (!in_hunk && strncmp(p, "+++ ", 4) == 0) {
            const char *target_path = NULL;
            int op = 0;
            if (!have_minus) {
                printf("[ERR] Line %lu: Orphan +++ header\n", line_no);
                errors++;
                continue;
            }
            have_minus = 0;
            if (!normalize_diff_path(p + 4, plus_rel, sizeof(plus_rel))) {
                printf("[ERR] Line %lu: Invalid target path: %s", line_no, p + 4);
                errors++;
                continue;
            }
            if (strcmp(minus_rel, "/dev/null") == 0 && strcmp(plus_rel, "/dev/null") != 0) {
                op = OP_CREATE;
                target_path = plus_rel;
            } else if (strcmp(plus_rel, "/dev/null") == 0 && strcmp(minus_rel, "/dev/null") != 0) {
                op = OP_DELETE;
                target_path = minus_rel;
            } else if (strcmp(plus_rel, "/dev/null") != 0) {
                if (_stricmp(minus_rel, plus_rel) != 0) {
                    printf("[ERR] Line %lu: Rename not supported (%s -> %s)\n", line_no, minus_rel, plus_rel);
                    errors++;
                    break;
                }
                op = OP_MODIFY;
                target_path = plus_rel;
            } else {
                printf("[ERR] Line %lu: Invalid file pair\n", line_no);
                errors++;
                continue;
            }
            if (!manifest_push(manifest, op, target_path, current_minus_offset)) {
                errors++;
                break;
            }
            in_file_block = 1;
        } else if (!in_hunk && strncmp(p, "@@ ", 3) == 0) {
            long os = 0, oc = 0, ns = 0, nc = 0;
            if (!in_file_block || !parse_hunk_header(p, &os, &oc, &ns, &nc)) {
                printf("[ERR] Line %lu: Bad hunk header: %s", line_no, p);
                errors++;
                break;
            }
            old_rem = oc;
            new_rem = nc;
        } else if (!in_hunk && in_file_block && (p[0] == '+' || p[0] == '-' || p[0] == ' ')) {
            printf("[ERR] Line %lu: Hunk line outside @@ bounds\n", line_no);
            errors++;
            break;
        } else if (in_hunk) {
            if (p[0] == '\\') continue;
            else if (p[0] == ' ' || p[0] == '\r' || p[0] == '\n' || p[0] == '\0') {
                if (old_rem <= 0 || new_rem <= 0) {
                    printf("[ERR] Line %lu: Context count overflow\n", line_no);
                    errors++;
                    break;
                }
                old_rem--;
                new_rem--;
            } else if (p[0] == '-') {
                if (old_rem <= 0) {
                    printf("[ERR] Line %lu: Deletion count overflow\n", line_no);
                    errors++;
                    break;
                }
                old_rem--;
            } else if (p[0] == '+') {
                if (new_rem <= 0) {
                    printf("[ERR] Line %lu: Addition count overflow\n", line_no);
                    errors++;
                    break;
                }
                new_rem--;
            } else {
                printf("[ERR] Line %lu: Bad hunk prefix '%c'\n", line_no, p[0]);
                errors++;
                break;
            }
        }
    }
    if (errors == 0 && (old_rem != 0 || new_rem != 0 || sr_state != 0)) {
        printf("[ERR] Truncated hunk or SEARCH/REPLACE block at EOF (old_rem=%ld, new_rem=%ld)\n", old_rem, new_rem);
        errors++;
    }
    dynline_free(&dl);
    fclose(dfp);
    if (errors > 0) {
        manifest_free(manifest);
        return 0;
    }
    return 1;
}

#endif
