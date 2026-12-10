#ifndef APPLY_SR_H
#define APPLY_SR_H

#include "hunk_io.h"

static int find_unique_exact_block(const LineList *orig, size_t min_idx,
                                   const LineList *seq, size_t *resolved_idx,
                                   int *out_ambiguous)
{
    size_t pos, match_count = 0, found_pos = 0;
    if (out_ambiguous) *out_ambiguous = 0;
    if (seq->count == 0 || orig->count < seq->count || min_idx > orig->count - seq->count) {
        return 0;
    }
    for (pos = min_idx; pos <= orig->count - seq->count; pos++) {
        if (block_matches_exact(orig, pos, seq)) {
            if (++match_count > 1) {
                if (out_ambiguous) *out_ambiguous = 1;
                return 0;
            }
            found_pos = pos;
        }
    }
    if (match_count == 1) {
        *resolved_idx = found_pos;
        return 1;
    }
    return 0;
}

/* Apply one or more <<<<<<< SEARCH / ======= / >>>>>>> REPLACE blocks to `orig` -> `result`.
 * `dfp` is positioned right at the first "<<<<<<< SEARCH" line.
 * Preserves strict 1:1 determinism (unambiguous match_count == 1) and full idempotency. */
static int apply_search_replace_blocks(FILE *dfp, const char *rel_path,
                                       const LineList *orig, LineList *result,
                                       int *out_modified, int *out_already_applied)
{
    DynLine dl;
    LineList srch, repl;
    size_t cursor = 0, i;
    int state = 0; /* 0 = between blocks, 1 = reading SEARCH, 2 = reading REPLACE */
    int rc, failed = 0;

    dynline_init(&dl);
    linelist_init(&srch);
    linelist_init(&repl);

    while (1) {
        long saved_pos = ftell(dfp);
        rc = dynline_readline(dfp, &dl);
        if (rc <= 0) break;

        if (state == 0) {
            if (strncmp(dl.data, "+++ ", 4) == 0) continue;
            if (strncmp(dl.data, "diff ", 5) == 0 || strncmp(dl.data, "--- ", 4) == 0) {
                fseek(dfp, saved_pos, SEEK_SET);
                break;
            }
            if (strncmp(dl.data, "<<<<<<< SEARCH", 14) == 0) {
                linelist_free(&srch);
                linelist_free(&repl);
                linelist_init(&srch);
                linelist_init(&repl);
                state = 1;
            } else if (dl.data[0] != '\r' && dl.data[0] != '\n' && dl.data[0] != '\0') {
                printf("[ERR] Unexpected line outside SEARCH block in %s: %s", rel_path, dl.data);
                failed = 1;
                break;
            }
        } else if (state == 1) {
            if (strncmp(dl.data, "=======", 7) == 0) {
                state = 2;
            } else {
                strip_newline(dl.data);
                if (!linelist_push(&srch, dl.data)) {
                    failed = 1;
                    break;
                }
            }
        } else if (state == 2) {
            if (strncmp(dl.data, ">>>>>>> REPLACE", 15) == 0) {
                size_t at = cursor;
                int ambig_srch = 0, ambig_repl = 0;
                state = 0;

                if (srch.count == 0) {
                    printf("[ERR] Empty SEARCH block in %s\n", rel_path);
                    failed = 1;
                    break;
                }
                if (find_unique_exact_block(orig, cursor, &srch, &at, &ambig_srch)) {
                    while (cursor < at) {
                        if (!linelist_push(result, orig->lines[cursor++])) {
                            failed = 1;
                            break;
                        }
                    }
                    if (failed) break;
                    cursor += srch.count;
                    for (i = 0; i < repl.count; i++) {
                        if (!linelist_push(result, repl.lines[i])) {
                            failed = 1;
                            break;
                        }
                    }
                    if (failed) break;
                    *out_modified = 1;
                } else if (repl.count > 0 && find_unique_exact_block(orig, cursor, &repl, &at, &ambig_repl)) {
                    while (cursor < at) {
                        if (!linelist_push(result, orig->lines[cursor++])) {
                            failed = 1;
                            break;
                        }
                    }
                    if (failed) break;
                    for (i = 0; i < repl.count; i++) {
                        if (!linelist_push(result, orig->lines[cursor++])) {
                            failed = 1;
                            break;
                        }
                    }
                    if (failed) break;
                    *out_already_applied = 1;
                } else {
                    const char *reason = (ambig_srch || ambig_repl) ? "ambiguous (2+ matches)" : "not found (0 matches)";
                    printf("[WARN] SEARCH block %s in %s (file line %lu)\n       First SEARCH line: \"%s\"\n",
                           reason, rel_path, (unsigned long)(cursor + 1), srch.lines[0]);
                    failed = 1;
                    break;
                }
            } else {
                strip_newline(dl.data);
                if (!linelist_push(&repl, dl.data)) {
                    failed = 1;
                    break;
                }
            }
        }
    }

    if (!failed && state != 0) {
        printf("[ERR] Unterminated SEARCH/REPLACE block in %s\n", rel_path);
        failed = 1;
    }

    if (!failed) {
        while (cursor < orig->count) {
            if (!linelist_push(result, orig->lines[cursor++])) {
                failed = 1;
                break;
            }
        }
    }

    dynline_free(&dl);
    linelist_free(&srch);
    linelist_free(&repl);
    return (rc >= 0 && !failed);
}

#endif
