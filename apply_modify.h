#ifndef APPLY_MODIFY_H
#define APPLY_MODIFY_H

#include "apply_create.h"
#include "apply_sr.h"

static int process_modify_or_delete_entry(FILE *dfp, const char *base_dir,
        const ManifestEntry *entry, int exec_mode,
        VFileCache *vcache)
{
    char full_path[MAX_PATH];
    DWORD attr;
    DynLine dl;
    int is_delete_file = (entry->op == OP_DELETE);
    int seen_plus_header = 0, modified = 0, already_applied = 0, failed = 0, rc;
    long old_rem = 0, new_rem = 0, cumulative_delta = 0;
    char last_hunk_tag = '\0';
    LineList orig, result;
    size_t orig_idx = 0;
    long line_pos = 0;
    VFileEntry *vent = NULL;

    if (!safe_path_join(full_path, sizeof(full_path), base_dir, entry->rel_path)) {
        printf("[ERR] Path exceeds MAX_PATH: %s\n", entry->rel_path);
        return PATCH_ERROR;
    }
    if (exec_mode != MODE_COMMIT && vcache) vent = vcache_find(vcache, entry->rel_path);

    if (vent) {
        if (vent->state == VSTATE_DELETED) {
            if (is_delete_file) return PATCH_APPLIED;
            printf("[WARN] Target file already deleted in patch: %s\n", entry->rel_path);
            return PATCH_ERROR;
        }
        if (!linelist_clone(&orig, &vent->lines)) return PATCH_ERROR;
    } else {
        attr = GetFileAttributesA(full_path);
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            if (is_delete_file) {
                if (exec_mode == MODE_COMMIT) cleanup_empty_parent_dirs(base_dir, entry->rel_path);
                return PATCH_APPLIED;
            }
            printf("[WARN] Target file missing on disk: %s\n", entry->rel_path);
            return PATCH_ERROR;
        }
        if (!load_file_lines(full_path, &orig)) {
            printf("[ERR] Could not read target file: %s\n", full_path);
            return PATCH_ERROR;
        }
    }

    if (fseek(dfp, entry->diff_offset, SEEK_SET) != 0) {
        linelist_free(&orig);
        return PATCH_ERROR;
    }
    dynline_init(&dl);
    linelist_init(&result);
    result.eol_style = orig.eol_style;
    result.has_trailing_newline = orig.has_trailing_newline;
    if (dynline_readline(dfp, &dl) != 1) {
        dynline_free(&dl);
        linelist_free(&orig);
        linelist_free(&result);
        return PATCH_ERROR;
    }

    line_pos = ftell(dfp);
    while ((rc = dynline_readline(dfp, &dl)) == 1) {
        char *p = dl.data;
        int in_hunk = (old_rem > 0 || new_rem > 0);
        if (!in_hunk && p[0] == '\\' && seen_plus_header) {
            if (last_hunk_tag == '+' || last_hunk_tag == ' ') result.has_trailing_newline = 0;
            else if (last_hunk_tag == '-') result.has_trailing_newline = 1;
            continue;
        }
        if (!in_hunk && (strncmp(p, "diff ", 5) == 0 || strncmp(p, "--- ", 4) == 0)) break;
        if (!in_hunk && strncmp(p, "+++ ", 4) == 0) seen_plus_header = 1;
        else if (seen_plus_header && !in_hunk && strncmp(p, "<<<<<<< SEARCH", 14) == 0) {
            if (line_pos < 0 || fseek(dfp, line_pos, SEEK_SET) != 0 ||
                    !apply_search_replace_blocks(dfp, entry->rel_path, &orig, &result, &modified, &already_applied)) {
                failed = 1;
            }
            orig_idx = orig.count;
            break;
        } else if (seen_plus_header && !in_hunk && strncmp(p, "@@ ", 3) == 0) {
            long os = 0, oc = 0, ns = 0, nc = 0;
            if (parse_hunk_header(p, &os, &oc, &ns, &nc)) {
                long expected = (oc == 0) ? os : ((os > 0) ? (os - 1) : 0);
                long adjusted = expected + cumulative_delta;
                size_t target_idx = (adjusted > 0) ? (size_t)adjusted : 0;

                if (!is_delete_file && oc > 0) {
                    LineList pre_seq, post_seq;
                    size_t resolved_idx = target_idx;
                    if (!prescan_hunk_sequences(dfp, oc, nc, &pre_seq, &post_seq)) {
                        printf("[ERR] Malformed hunk body in %s at @@ -%ld,%ld\n", entry->rel_path, os, oc);
                        failed = 1;
                        break;
                    }
                    if (resolve_exact_hunk_offset(&orig, orig_idx, target_idx, &pre_seq, &resolved_idx)) target_idx = resolved_idx;
                    else if (resolve_exact_hunk_offset(&orig, orig_idx, target_idx, &post_seq, &resolved_idx)) target_idx = resolved_idx;
                    else if (target_idx < orig_idx) {
                        printf("[ERR] Overlapping hunks in %s at line %lu\n", entry->rel_path, (unsigned long)(orig_idx + 1));
                        linelist_free(&pre_seq);
                        linelist_free(&post_seq);
                        failed = 1;
                        break;
                    }
                    linelist_free(&pre_seq);
                    linelist_free(&post_seq);
                } else if (target_idx < orig_idx) {
                    printf("[ERR] Overlapping hunks in %s at line %lu\n", entry->rel_path, (unsigned long)(orig_idx + 1));
                    failed = 1;
                    break;
                }

                while (orig_idx < target_idx && orig_idx < orig.count) {
                    if (!linelist_push(&result, orig.lines[orig_idx++])) {
                        failed = 1;
                        break;
                    }
                }
                if (failed) break;
                old_rem = oc;
                new_rem = nc;
                last_hunk_tag = '\0';
            } else {
                printf("[ERR] Malformed hunk header in %s: %s", entry->rel_path, p);
                failed = 1;
                break;
            }
        } else if (seen_plus_header && !in_hunk && (p[0] == '+' || p[0] == '-' || p[0] == ' ')) {
            printf("[ERR] Unexpected hunk line outside hunk bounds in %s\n", entry->rel_path);
            failed = 1;
            break;
        } else if (seen_plus_header && in_hunk) {
            char tag;
            strip_newline(p);
            tag = p[0];

            if (tag == '\\') {
                if (last_hunk_tag == '+' || last_hunk_tag == ' ') result.has_trailing_newline = 0;
                else if (last_hunk_tag == '-') result.has_trailing_newline = 1;
            } else if (tag == ' ' || tag == '\0') {
                const char *ctx = (tag == '\0') ? "" : (p + 1);
                if (old_rem <= 0 || new_rem <= 0 || orig_idx >= orig.count || strcmp(orig.lines[orig_idx], ctx) != 0) {
                    const char *found_s = (orig_idx < orig.count) ? orig.lines[orig_idx] : "<EOF>";
                    printf("[WARN] Context mismatch in %s at line %lu\n       Expected: \"%s\"\n       Found   : \"%s\"\n",
                           entry->rel_path, (unsigned long)(orig_idx + 1), ctx, found_s);
                    failed = 1;
                    break;
                }
                if (!linelist_push(&result, orig.lines[orig_idx++])) {
                    failed = 1;
                    break;
                }
                old_rem--;
                new_rem--;
                last_hunk_tag = ' ';
            } else if (tag == '-') {
                LineList minus_b, plus_b;
                long saved_pos;
                size_t i;
                int has_tctx = 0;
                char *tctx = NULL;
                linelist_init(&minus_b);
                linelist_init(&plus_b);
                if (old_rem <= 0 || !linelist_push(&minus_b, p + 1)) {
                    printf("[ERR] Unexpected '-' line beyond hunk bounds in %s\n", entry->rel_path);
                    linelist_free(&minus_b);
                    linelist_free(&plus_b);
                    failed = 1;
                    break;
                }
                old_rem--;
                last_hunk_tag = '-';
                saved_pos = ftell(dfp);
                while ((old_rem > 0 || new_rem > 0) && dynline_readline(dfp, &dl) == 1) {
                    char nt = dl.data[0];
                    if (nt == '\\') {
                        if (last_hunk_tag == '+') result.has_trailing_newline = 0;
                        else if (last_hunk_tag == '-') result.has_trailing_newline = 1;
                        saved_pos = ftell(dfp);
                        continue;
                    } else if (nt == '-' && plus_b.count == 0 && old_rem > 0) {
                        strip_newline(dl.data);
                        if (!linelist_push(&minus_b, dl.data + 1)) {
                            failed = 1;
                            break;
                        }
                        old_rem--;
                        last_hunk_tag = '-';
                        saved_pos = ftell(dfp);
                    } else if (nt == '+' && new_rem > 0) {
                        strip_newline(dl.data);
                        if (!linelist_push(&plus_b, dl.data + 1)) {
                            failed = 1;
                            break;
                        }
                        new_rem--;
                        last_hunk_tag = '+';
                        saved_pos = ftell(dfp);
                    } else {
                        if ((nt == ' ' || nt == '\r' || nt == '\n') && old_rem > 0) {
                            strip_newline(dl.data);
                            tctx = c89_strdup(dl.data[0] ? (dl.data + 1) : "");
                            if (!tctx) {
                                failed = 1;
                                break;
                            }
                            has_tctx = 1;
                        }
                        fseek(dfp, saved_pos, SEEK_SET);
                        break;
                    }
                }
                if (!failed) {
                    if (block_matches_exact(&orig, orig_idx, &minus_b)) {
                        orig_idx += minus_b.count;
                        for (i = 0; i < plus_b.count; i++) if (!linelist_push(&result, plus_b.lines[i])) {
                                failed = 1;
                                break;
                            }
                        modified = 1;
                    } else if (!is_delete_file && plus_b.count > 0 && block_matches_exact(&orig, orig_idx, &plus_b)) {
                        for (i = 0; i < plus_b.count; i++) if (!linelist_push(&result, orig.lines[orig_idx++])) {
                                failed = 1;
                                break;
                            }
                        cumulative_delta += (long)plus_b.count - (long)minus_b.count;
                        already_applied = 1;
                    } else if (!is_delete_file && plus_b.count == 0 &&
                               ((has_tctx && orig_idx < orig.count && strcmp(orig.lines[orig_idx], tctx) == 0) || (!has_tctx && orig_idx == orig.count))) {
                        cumulative_delta -= (long)minus_b.count;
                        already_applied = 1;
                    } else {
                        const char *found_s = (orig_idx < orig.count) ? orig.lines[orig_idx] : "<EOF>";
                        printf("[WARN] Deletion mismatch in %s at line %lu\n       Expected: \"%s\"\n       Found   : \"%s\"\n",
                               entry->rel_path, (unsigned long)(orig_idx + 1), minus_b.lines[0], found_s);
                        failed = 1;
                    }
                }
                free(tctx);
                linelist_free(&minus_b);
                linelist_free(&plus_b);
                if (failed) break;
            } else if (tag == '+') {
                LineList plus_b;
                long saved_pos;
                size_t i;
                int has_tctx = 0;
                char *tctx = NULL;
                linelist_init(&plus_b);
                if (new_rem <= 0 || !linelist_push(&plus_b, p + 1)) {
                    printf("[ERR] Unexpected '+' line beyond hunk bounds in %s\n", entry->rel_path);
                    linelist_free(&plus_b);
                    failed = 1;
                    break;
                }
                new_rem--;
                last_hunk_tag = '+';
                saved_pos = ftell(dfp);
                while ((old_rem > 0 || new_rem > 0) && dynline_readline(dfp, &dl) == 1) {
                    char nt = dl.data[0];
                    if (nt == '\\') {
                        result.has_trailing_newline = 0;
                        saved_pos = ftell(dfp);
                        continue;
                    } else if (nt == '+' && new_rem > 0) {
                        strip_newline(dl.data);
                        if (!linelist_push(&plus_b, dl.data + 1)) {
                            failed = 1;
                            break;
                        }
                        new_rem--;
                        last_hunk_tag = '+';
                        saved_pos = ftell(dfp);
                    } else {
                        if ((nt == ' ' || nt == '\r' || nt == '\n') && old_rem > 0) {
                            strip_newline(dl.data);
                            tctx = c89_strdup(dl.data[0] ? (dl.data + 1) : "");
                            if (!tctx) {
                                failed = 1;
                                break;
                            }
                            has_tctx = 1;
                        }
                        fseek(dfp, saved_pos, SEEK_SET);
                        break;
                    }
                }
                if (!failed) {
                    if (block_matches_exact(&orig, orig_idx, &plus_b) &&
                            (!has_tctx || (orig_idx + plus_b.count < orig.count && strcmp(orig.lines[orig_idx + plus_b.count], tctx) == 0))) {
                        for (i = 0; i < plus_b.count; i++) if (!linelist_push(&result, orig.lines[orig_idx++])) {
                                failed = 1;
                                break;
                            }
                        cumulative_delta += (long)plus_b.count;
                        already_applied = 1;
                    } else {
                        for (i = 0; i < plus_b.count; i++) if (!linelist_push(&result, plus_b.lines[i])) {
                                failed = 1;
                                break;
                            }
                        modified = 1;
                    }
                }
                free(tctx);
                linelist_free(&plus_b);
                if (failed) break;
            } else {
                printf("[ERR] Invalid hunk line prefix '%c' in %s\n", tag, entry->rel_path);
                failed = 1;
                break;
            }
        }
    }
    dynline_free(&dl);
    if (!failed && (old_rem != 0 || new_rem != 0)) {
        printf("[ERR] Truncated hunk in %s (remaining old=%ld, new=%ld)\n", entry->rel_path, old_rem, new_rem);
        failed = 1;
    }
    if (rc < 0 || failed) {
        linelist_free(&orig);
        linelist_free(&result);
        return PATCH_ERROR;
    }

    if (is_delete_file) {
        if (orig_idx != orig.count) {
            printf("[WARN] Delete mismatch in %s: trailing lines remain (expected %lu, found %lu)\n",
                   entry->rel_path, (unsigned long)orig_idx, (unsigned long)orig.count);
            linelist_free(&orig);
            linelist_free(&result);
            return PATCH_ERROR;
        }
        if (exec_mode != MODE_COMMIT) {
            if (vcache && !vcache_upsert(vcache, entry->rel_path, VSTATE_DELETED, NULL)) {
                linelist_free(&orig);
                linelist_free(&result);
                return PATCH_ERROR;
            }
        } else if (DeleteFileA(full_path)) {
            printf("[OK] Deleted: %s\n", entry->rel_path);
            cleanup_empty_parent_dirs(base_dir, entry->rel_path);
        } else {
            printf("[ERR] Failed to delete: %s\n", full_path);
            linelist_free(&orig);
            linelist_free(&result);
            return PATCH_ERROR;
        }
        linelist_free(&orig);
        linelist_free(&result);
        return PATCH_APPLIED;
    }

    if (modified || result.has_trailing_newline != orig.has_trailing_newline) {
        while (orig_idx < orig.count) if (!linelist_push(&result, orig.lines[orig_idx++])) {
                linelist_free(&orig);
                linelist_free(&result);
                return PATCH_ERROR;
            }
        if (exec_mode != MODE_COMMIT) {
            if (vcache && !vcache_upsert(vcache, entry->rel_path, VSTATE_PRESENT, &result)) {
                linelist_free(&orig);
                linelist_free(&result);
                return PATCH_ERROR;
            }
        } else if (save_file_lines(full_path, &result)) {
            printf("[OK] Patched: %s\n", entry->rel_path);
        } else {
            printf("[ERR] Failed to write: %s\n", full_path);
            linelist_free(&orig);
            linelist_free(&result);
            return PATCH_ERROR;
        }
        linelist_free(&orig);
        linelist_free(&result);
        return PATCH_APPLIED;
    }

    if (already_applied || seen_plus_header) {
        if (exec_mode != MODE_COMMIT && vcache && !vcache_upsert(vcache, entry->rel_path, VSTATE_PRESENT, &result)) {
            linelist_free(&orig);
            linelist_free(&result);
            return PATCH_ERROR;
        }
        linelist_free(&orig);
        linelist_free(&result);
        return PATCH_APPLIED;
    }
    linelist_free(&orig);
    linelist_free(&result);
    return PATCH_UNMATCHED;
}

#endif
