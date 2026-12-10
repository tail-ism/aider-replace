#ifndef HUNK_IO_H
#define HUNK_IO_H

#include "path_win32.h"

#define EOL_CRLF 1
#define EOL_LF   2

#define VSTATE_PRESENT 1
#define VSTATE_DELETED 2

typedef struct {
    char **lines;
    size_t count;
    size_t capacity;
    int eol_style;
    int has_trailing_newline;
} LineList;

typedef struct {
    char *data;
    size_t capacity;
} DynLine;

typedef struct {
    char rel_path[MAX_PATH];
    int state;
    LineList lines;
} VFileEntry;

typedef struct {
    VFileEntry *entries;
    size_t count;
    size_t capacity;
} VFileCache;

static char *c89_strdup(const char *s)
{
    size_t len = strlen(s) + 1;
    char *copy = (char *)malloc(len);
    if (copy) memcpy(copy, s, len);
    return copy;
}

static void dynline_init(DynLine *dl)
{
    dl->data = NULL;
    dl->capacity = 0;
}
static void dynline_free(DynLine *dl)
{
    free(dl->data);
    dl->data = NULL;
    dl->capacity = 0;
}

static int dynline_readline(FILE *fp, DynLine *dl)
{
    size_t len = 0;
    int ch;
    if (!dl->data || dl->capacity == 0) {
        dl->capacity = 256;
        dl->data = (char *)malloc(dl->capacity);
        if (!dl->data) {
            dl->capacity = 0;
            return -1;
        }
    }
    while ((ch = fgetc(fp)) != EOF) {
        if (len + 2 > dl->capacity) {
            size_t new_cap = dl->capacity * 2;
            char *new_buf = (char *)realloc(dl->data, new_cap);
            if (!new_buf) return -1;
            dl->data = new_buf;
            dl->capacity = new_cap;
        }
        dl->data[len++] = (char)ch;
        if (ch == '\n') break;
    }
    if (len == 0 && ch == EOF) {
        dl->data[0] = '\0';
        return 0;
    }
    dl->data[len] = '\0';
    return 1;
}

static void strip_newline(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) s[--len] = '\0';
}

static void linelist_init(LineList *list)
{
    list->lines = NULL;
    list->count = 0;
    list->capacity = 0;
    list->eol_style = EOL_CRLF;
    list->has_trailing_newline = 1;
}

static void linelist_free(LineList *list)
{
    size_t i;
    for (i = 0; i < list->count; i++) free(list->lines[i]);
    free(list->lines);
    list->lines = NULL;
    list->count = 0;
    list->capacity = 0;
}

static int linelist_push(LineList *list, const char *line)
{
    if (list->count >= list->capacity) {
        size_t new_cap = (list->capacity == 0) ? 64 : list->capacity * 2;
        char **new_lines = (char **)realloc(list->lines, new_cap * sizeof(char *));
        if (!new_lines) return 0;
        list->lines = new_lines;
        list->capacity = new_cap;
    }
    list->lines[list->count] = c89_strdup(line);
    if (!list->lines[list->count]) return 0;
    list->count++;
    return 1;
}

static int linelist_clone(LineList *dst, const LineList *src)
{
    size_t i;
    linelist_init(dst);
    dst->eol_style = src->eol_style;
    dst->has_trailing_newline = src->has_trailing_newline;
    for (i = 0; i < src->count; i++) {
        if (!linelist_push(dst, src->lines[i])) {
            linelist_free(dst);
            return 0;
        }
    }
    return 1;
}

static void vcache_init(VFileCache *vc)
{
    vc->entries = NULL;
    vc->count = 0;
    vc->capacity = 0;
}

static void vcache_free(VFileCache *vc)
{
    size_t i;
    for (i = 0; i < vc->count; i++) linelist_free(&vc->entries[i].lines);
    free(vc->entries);
    vc->entries = NULL;
    vc->count = 0;
    vc->capacity = 0;
}

static VFileEntry *vcache_find(VFileCache *vc, const char *rel_path)
{
    size_t i;
    if (!vc) return NULL;
    for (i = 0; i < vc->count; i++) {
        if (_stricmp(vc->entries[i].rel_path, rel_path) == 0) return &vc->entries[i];
    }
    return NULL;
}

static VFileEntry *vcache_upsert(VFileCache *vc, const char *rel_path, int state, const LineList *src)
{
    VFileEntry *ent = vcache_find(vc, rel_path);
    if (!ent) {
        if (vc->count >= vc->capacity) {
            size_t new_cap = (vc->capacity == 0) ? 16 : vc->capacity * 2;
            VFileEntry *new_entries = (VFileEntry *)realloc(vc->entries, new_cap * sizeof(VFileEntry));
            if (!new_entries) return NULL;
            vc->entries = new_entries;
            vc->capacity = new_cap;
        }
        ent = &vc->entries[vc->count++];
        strcpy(ent->rel_path, rel_path);
        linelist_init(&ent->lines);
    } else {
        linelist_free(&ent->lines);
        linelist_init(&ent->lines);
    }
    ent->state = state;
    if (state == VSTATE_PRESENT && src && !linelist_clone(&ent->lines, src)) return NULL;
    return ent;
}

static int load_file_lines(const char *filepath, LineList *list)
{
    FILE *fp = fopen(filepath, "rb");
    DynLine dl;
    int rc, detected_eol = 0, last_had_nl = 1;
    if (!fp) return 0;

    linelist_init(list);
    dynline_init(&dl);
    while ((rc = dynline_readline(fp, &dl)) == 1) {
        size_t len = strlen(dl.data);
        if (len > 0 && dl.data[len - 1] == '\n') {
            last_had_nl = 1;
            if (!detected_eol) {
                list->eol_style = (len >= 2 && dl.data[len - 2] == '\r') ? EOL_CRLF : EOL_LF;
                detected_eol = 1;
            }
        } else {
            last_had_nl = 0;
        }
        strip_newline(dl.data);
        if (!linelist_push(list, dl.data)) {
            dynline_free(&dl);
            fclose(fp);
            linelist_free(list);
            return 0;
        }
    }
    list->has_trailing_newline = (list->count == 0) ? 1 : last_had_nl;
    dynline_free(&dl);
    fclose(fp);
    if (rc < 0) {
        linelist_free(list);
        return 0;
    }
    return 1;
}

static int save_file_lines(const char *filepath, const LineList *list)
{
    FILE *fp;
    size_t i;
    const char *eol = (list->eol_style == EOL_LF) ? "\n" : "\r\n";
    size_t eol_len = (list->eol_style == EOL_LF) ? 1 : 2;
    if (!ensure_parent_dirs(filepath)) return 0;
    fp = fopen(filepath, "wb");
    if (!fp) return 0;
    for (i = 0; i < list->count; i++) {
        size_t line_len = strlen(list->lines[i]);
        int write_eol = (i + 1 < list->count) || list->has_trailing_newline;
        if (fwrite(list->lines[i], 1, line_len, fp) != line_len) {
            fclose(fp);
            return 0;
        }
        if (write_eol && fwrite(eol, 1, eol_len, fp) != eol_len) {
            fclose(fp);
            return 0;
        }
    }
    fclose(fp);
    return 1;
}

static int block_matches_exact(const LineList *orig, size_t start_idx, const LineList *block)
{
    size_t i;
    if (start_idx + block->count > orig->count) return 0;
    for (i = 0; i < block->count; i++) {
        if (strcmp(orig->lines[start_idx + i], block->lines[i]) != 0) return 0;
    }
    return 1;
}

static int parse_hunk_header(const char *line, long *old_start, long *old_count,
                             long *new_start, long *new_count)
{
    const char *p;
    char *endptr;
    if (strncmp(line, "@@ -", 4) != 0) return 0;
    p = line + 4;
    *old_start = strtol(p, &endptr, 10);
    if (endptr == p) return 0;
    p = endptr;
    if (*p == ',') {
        p++;
        *old_count = strtol(p, &endptr, 10);
        if (endptr == p) return 0;
        p = endptr;
    } else *old_count = 1;
    while (*p == ' ') p++;
    if (*p != '+') return 0;
    p++;
    *new_start = strtol(p, &endptr, 10);
    if (endptr == p) return 0;
    p = endptr;
    if (*p == ',') {
        p++;
        *new_count = strtol(p, &endptr, 10);
        if (endptr == p) return 0;
        p = endptr;
    } else *new_count = 1;
    while (*p == ' ') p++;
    if (strncmp(p, "@@", 2) != 0) return 0;
    return (*old_start >= 0 && *old_count >= 0 && *new_start >= 0 && *new_count >= 0);
}

static int prescan_hunk_sequences(FILE *dfp, long old_rem, long new_rem,
                                  LineList *pre_seq, LineList *post_seq)
{
    long saved_pos = ftell(dfp);
    DynLine dl;
    int rc, ok = 1;
    linelist_init(pre_seq);
    linelist_init(post_seq);
    dynline_init(&dl);

    while ((old_rem > 0 || new_rem > 0) && (rc = dynline_readline(dfp, &dl)) == 1) {
        char tag = dl.data[0];
        strip_newline(dl.data);
        tag = dl.data[0];

        if (tag == '\\') continue;
        else if (tag == ' ' || tag == '\0') {
            const char *ctx = (tag == '\0') ? "" : (dl.data + 1);
            if (old_rem <= 0 || new_rem <= 0 ||
                    !linelist_push(pre_seq, ctx) || !linelist_push(post_seq, ctx)) {
                ok = 0;
                break;
            }
            old_rem--;
            new_rem--;
        } else if (tag == '-') {
            if (old_rem <= 0 || !linelist_push(pre_seq, dl.data + 1)) {
                ok = 0;
                break;
            }
            old_rem--;
        } else if (tag == '+') {
            if (new_rem <= 0 || !linelist_push(post_seq, dl.data + 1)) {
                ok = 0;
                break;
            }
            new_rem--;
        } else {
            ok = 0;
            break;
        }
    }
    if (old_rem != 0 || new_rem != 0) ok = 0;
    dynline_free(&dl);
    fseek(dfp, saved_pos, SEEK_SET);
    if (!ok) {
        linelist_free(pre_seq);
        linelist_free(post_seq);
    }
    return ok;
}

static int resolve_exact_hunk_offset(const LineList *orig, size_t min_idx,
                                     size_t preferred_idx, const LineList *seq,
                                     size_t *resolved_idx)
{
    size_t pos, match_count = 0, found_pos = 0;
    if (seq->count == 0) {
        if (preferred_idx >= min_idx && preferred_idx <= orig->count) {
            *resolved_idx = preferred_idx;
            return 1;
        }
        return 0;
    }
    if (preferred_idx >= min_idx && block_matches_exact(orig, preferred_idx, seq)) {
        *resolved_idx = preferred_idx;
        return 1;
    }
    if (orig->count < seq->count || min_idx > orig->count - seq->count) return 0;
    for (pos = min_idx; pos <= orig->count - seq->count; pos++) {
        if (block_matches_exact(orig, pos, seq)) {
            if (++match_count > 1) return 0;
            found_pos = pos;
        }
    }
    if (match_count == 1) {
        *resolved_idx = found_pos;
        return 1;
    }
    return 0;
}

#endif
