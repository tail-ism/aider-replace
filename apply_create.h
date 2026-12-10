#ifndef APPLY_CREATE_H
#define APPLY_CREATE_H

#include "manifest.h"

#define PATCH_UNMATCHED 0
#define PATCH_APPLIED   1
#define PATCH_ERROR    -1

#define MODE_VALIDATE_SILENT 0
#define MODE_CHECK_VERBOSE   1
#define MODE_COMMIT          2

static int process_create_entry(FILE *dfp, const char *base_dir,
                                const ManifestEntry *entry, int exec_mode,
                                VFileCache *vcache)
{
    DynLine dl;
    char full_path[MAX_PATH];
    LineList new_lines;
    long old_rem = 0, new_rem = 0;
    int seen_plus_header = 0, saw_plus_line = 0, detected_eol = 0, failed = 0, rc;
    VFileEntry *vent = NULL;

    if (!safe_path_join(full_path, sizeof(full_path), base_dir, entry->rel_path)) {
        printf("[ERR] Path exceeds MAX_PATH: %s\n", entry->rel_path);
        return PATCH_ERROR;
    }
    if (!validate_parent_dirs(base_dir, entry->rel_path)) {
        printf("[ERR] Parent path blocked by existing file: %s\n", entry->rel_path);
        return PATCH_ERROR;
    }
    if (fseek(dfp, entry->diff_offset, SEEK_SET) != 0) {
        printf("[ERR] Could not seek diff for: %s\n", entry->rel_path);
        return PATCH_ERROR;
    }

    dynline_init(&dl);
    linelist_init(&new_lines);
    new_lines.eol_style = EOL_LF;
    if (dynline_readline(dfp, &dl) != 1) {
        printf("[ERR] Unexpected EOF reading header for: %s\n", entry->rel_path);
        dynline_free(&dl);
        linelist_free(&new_lines);
        return PATCH_ERROR;
    }

    while ((rc = dynline_readline(dfp, &dl)) == 1) {
        char *p = dl.data;
        int in_hunk = (old_rem > 0 || new_rem > 0);
        if (!in_hunk && (strncmp(p, "diff ", 5) == 0 || strncmp(p, "--- ", 4) == 0)) break;
        if (!in_hunk && strncmp(p, "+++ ", 4) == 0) seen_plus_header = 1;
        else if (seen_plus_header && !in_hunk && strncmp(p, "@@ ", 3) == 0) {
            long os = 0, oc = 0, ns = 0, nc = 0;
            if (parse_hunk_header(p, &os, &oc, &ns, &nc) && os == 0 && oc == 0 && (size_t)ns == new_lines.count + 1) {
                old_rem = oc;
                new_rem = nc;
            } else {
                printf("[ERR] Bad create hunk header in %s: %s", entry->rel_path, p);
                failed = 1;
                break;
            }
        } else if (in_hunk || (saw_plus_line && p[0] == '\\')) {
            if (p[0] == '\\') {
                if (saw_plus_line) new_lines.has_trailing_newline = 0;
                continue;
            } else if (p[0] == '+' && new_rem > 0) {
                size_t raw_len = strlen(p);
                if (!detected_eol && raw_len > 0 && p[raw_len - 1] == '\n') {
                    new_lines.eol_style = (raw_len >= 2 && p[raw_len - 2] == '\r') ? EOL_CRLF : EOL_LF;
                    detected_eol = 1;
                }
                strip_newline(p);
                if (!linelist_push(&new_lines, p + 1)) {
                    printf("[ERR] Out of memory creating: %s\n", entry->rel_path);
                    failed = 1;
                    break;
                }
                saw_plus_line = 1;
                new_rem--;
            } else {
                printf("[ERR] Invalid create hunk line in %s: %s", entry->rel_path, p);
                failed = 1;
                break;
            }
        } else if (seen_plus_header && !in_hunk && (p[0] == '+' || p[0] == '-' || p[0] == ' ')) {
            printf("[ERR] Unexpected hunk line outside bounds in %s\n", entry->rel_path);
            failed = 1;
            break;
        }
    }
    dynline_free(&dl);
    if (rc < 0 || failed || !seen_plus_header || old_rem != 0 || new_rem != 0) {
        if (!failed) {
            printf("[ERR] Incomplete create entry for %s (seen_plus=%d, old_rem=%ld, new_rem=%ld)\n",
                   entry->rel_path, seen_plus_header, old_rem, new_rem);
        }
        linelist_free(&new_lines);
        return PATCH_ERROR;
    }

    if (exec_mode != MODE_COMMIT && vcache) vent = vcache_find(vcache, entry->rel_path);
    if (vent && vent->state == VSTATE_PRESENT) {
        int eol_ok = (vent->lines.count <= 1 && vent->lines.has_trailing_newline == 0) || (vent->lines.eol_style == new_lines.eol_style);
        int matches = (vent->lines.count == new_lines.count && vent->lines.has_trailing_newline == new_lines.has_trailing_newline && eol_ok && block_matches_exact(&vent->lines, 0, &new_lines));
        if (!matches) {
            printf("[WARN] Create conflict (virtual cache mismatch): %s\n", entry->rel_path);
        }
        linelist_free(&new_lines);
        return matches ? PATCH_APPLIED : PATCH_ERROR;
    } else if (!vent && GetFileAttributesA(full_path) != INVALID_FILE_ATTRIBUTES) {
        LineList existing;
        int matches = 0;
        if (load_file_lines(full_path, &existing)) {
            int eol_ok = (existing.count <= 1 && existing.has_trailing_newline == 0) || (existing.eol_style == new_lines.eol_style);
            if (existing.count == new_lines.count && existing.has_trailing_newline == new_lines.has_trailing_newline && eol_ok && block_matches_exact(&existing, 0, &new_lines)) matches = 1;
            linelist_free(&existing);
        }
        if (matches) {
            if (exec_mode != MODE_COMMIT && vcache && !vcache_upsert(vcache, entry->rel_path, VSTATE_PRESENT, &new_lines)) {
                printf("[ERR] Out of memory caching: %s\n", entry->rel_path);
                linelist_free(&new_lines);
                return PATCH_ERROR;
            }
            linelist_free(&new_lines);
            return PATCH_APPLIED;
        }
        printf("[WARN] Create conflict (target already exists with different content/EOL): %s\n", entry->rel_path);
        linelist_free(&new_lines);
        return PATCH_ERROR;
    }

    if (exec_mode != MODE_COMMIT) {
        if (vcache && !vcache_upsert(vcache, entry->rel_path, VSTATE_PRESENT, &new_lines)) {
            printf("[ERR] Out of memory caching: %s\n", entry->rel_path);
            linelist_free(&new_lines);
            return PATCH_ERROR;
        }
        if (exec_mode == MODE_CHECK_VERBOSE) printf("[CHECK OK] Would create: %s\n", entry->rel_path);
        linelist_free(&new_lines);
        return PATCH_APPLIED;
    } else if (save_file_lines(full_path, &new_lines)) {
        printf("[OK] Created: %s\n", entry->rel_path);
        linelist_free(&new_lines);
        return PATCH_APPLIED;
    }
    printf("[ERR] Failed to write new file: %s\n", full_path);
    linelist_free(&new_lines);
    return PATCH_ERROR;
}

#endif
