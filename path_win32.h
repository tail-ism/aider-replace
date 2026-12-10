#ifndef PATH_WIN32_H
#define PATH_WIN32_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int safe_path_join(char *dst, size_t dst_size, const char *dir, const char *rel)
{
    int n;
    if (!dst || dst_size == 0) return 0;
    n = (!rel || rel[0] == '\0')
        ? _snprintf(dst, dst_size, "%s", dir)
        : _snprintf(dst, dst_size, "%s\\%s", dir, rel);
    if (n < 0 || (size_t)n >= dst_size) {
        dst[dst_size - 1] = '\0';
        return 0;
    }
    return 1;
}

static int is_windows_reserved_device(const char *seg, size_t seg_len)
{
    char base[16];
    size_t i = 0;

    while (seg_len > 0 && (seg[seg_len - 1] == ' ' || seg[seg_len - 1] == '.')) seg_len--;
    if (seg_len == 0) return 0;

    while (i < seg_len && seg[i] != '.' && seg[i] != ':') {
        if (i >= sizeof(base) - 1) return 0;
        base[i] = seg[i];
        i++;
    }
    base[i] = '\0';

    if (_stricmp(base, "CON") == 0 || _stricmp(base, "PRN") == 0 ||
            _stricmp(base, "AUX") == 0 || _stricmp(base, "NUL") == 0 ||
            _stricmp(base, "CONIN$") == 0 || _stricmp(base, "CONOUT$") == 0) return 1;

    if ((_strnicmp(base, "COM", 3) == 0 || _strnicmp(base, "LPT", 3) == 0) &&
            base[3] >= '1' && base[3] <= '9' && base[4] == '\0') return 1;

    return 0;
}

static int is_safe_rel_path(const char *path)
{
    const char *p = path;
    if (!path || path[0] == '\0') return 0;
    if (strcmp(path, "/dev/null") == 0) return 1;
    if (path[0] == '\\' || path[0] == '/' || strchr(path, ':') != NULL) return 0;

    while (*p) {
        const char *seg_start = p;
        size_t seg_len = 0;
        while (*p && *p != '\\' && *p != '/') {
            p++;
            seg_len++;
        }
        if (seg_len == 0) return 0;
        if (seg_len == 1 && seg_start[0] == '.') return 0;
        if (seg_len == 2 && seg_start[0] == '.' && seg_start[1] == '.') return 0;
        if (is_windows_reserved_device(seg_start, seg_len)) return 0;
        if (*p == '\\' || *p == '/') {
            p++;
            if (*p == '\0') return 0;
        }
    }
    return 1;
}

static int normalize_diff_path(const char *raw, char *out, size_t out_size)
{
    const char *p = raw;
    char unquoted[MAX_PATH], norm[MAX_PATH];
    size_t u = 0, n = 0;
    int quoted = 0;

    if (!out || out_size == 0) return 0;
    out[0] = '\0';
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        quoted = 1;
        p++;
    }

    while (*p && *p != '\r' && *p != '\n') {
        if (quoted) {
            if (*p == '"') {
                p++;
                break;
            }
            if (*p == '\\' && *(p + 1) != '\0') {
                p++;
                switch (*p) {
                case 't':
                    if (u >= sizeof(unquoted) - 1) return 0;
                    unquoted[u++] = '\t';
                    p++;
                    continue;
                case 'n':
                    if (u >= sizeof(unquoted) - 1) return 0;
                    unquoted[u++] = '\n';
                    p++;
                    continue;
                case 'r':
                    if (u >= sizeof(unquoted) - 1) return 0;
                    unquoted[u++] = '\r';
                    p++;
                    continue;
                case '\\':
                    if (u >= sizeof(unquoted) - 1) return 0;
                    unquoted[u++] = '\\';
                    p++;
                    continue;
                case '"':
                    if (u >= sizeof(unquoted) - 1) return 0;
                    unquoted[u++] = '"';
                    p++;
                    continue;
                default:
                    if (*p >= '0' && *p <= '7') {
                        int val = 0, digits = 0;
                        while (*p >= '0' && *p <= '7' && digits < 3) {
                            val = (val * 8) + (*p - '0');
                            p++;
                            digits++;
                        }
                        if (u >= sizeof(unquoted) - 1) return 0;
                        unquoted[u++] = (char)val;
                        continue;
                    }
                    break;
                }
            }
        } else if (*p == '\t') break;

        if (u >= sizeof(unquoted) - 1) return 0;
        unquoted[u++] = *p++;
    }
    unquoted[u] = '\0';

    if (!quoted) {
        while (u > 0 && (unquoted[u - 1] == ' ' || unquoted[u - 1] == '\t')) unquoted[--u] = '\0';
    }
    if (strcmp(unquoted, "/dev/null") == 0) {
        if (out_size < 10) return 0;
        strcpy(out, "/dev/null");
        return 1;
    }

    p = unquoted;
    if (strncmp(p, "a/", 2) == 0 || strncmp(p, "b/", 2) == 0 ||
            strncmp(p, "a\\", 2) == 0 || strncmp(p, "b\\", 2) == 0) p += 2;

    while (*p) {
        const char *seg_start = p;
        size_t seg_len = 0;
        while (*p && *p != '/' && *p != '\\') {
            p++;
            seg_len++;
        }

        if (seg_len == 1 && seg_start[0] == '.') {
            /* collapse "." */
        } else if (seg_len == 2 && seg_start[0] == '.' && seg_start[1] == '.') {
            if (n > 0) {
                if (n >= sizeof(norm) - 1) return 0;
                norm[n++] = '\\';
            }
            if (n + 2 >= sizeof(norm)) return 0;
            norm[n++] = '.';
            norm[n++] = '.';
        } else if (seg_len > 0) {
            size_t trimmed_len = seg_len;
            if (!is_windows_reserved_device(seg_start, seg_len)) {
                while (trimmed_len > 0 && (seg_start[trimmed_len - 1] == ' ' || seg_start[trimmed_len - 1] == '.'))
                    trimmed_len--;
            }
            if (trimmed_len == 0) return 0;
            if (n > 0) {
                if (n >= sizeof(norm) - 1) return 0;
                norm[n++] = '\\';
            }
            if (n + trimmed_len >= sizeof(norm)) return 0;
            memcpy(norm + n, seg_start, trimmed_len);
            n += trimmed_len;
        } else if (n == 0) {
            if (n >= sizeof(norm) - 1) return 0;
            norm[n++] = '\\';
        }
        if (*p == '/' || *p == '\\') p++;
    }
    norm[n] = '\0';

    if (strlen(norm) >= out_size) return 0;
    strcpy(out, norm);
    if (!is_safe_rel_path(out)) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

static int validate_parent_dirs(const char *base_dir, const char *rel_path)
{
    char rel_copy[MAX_PATH], full_check[MAX_PATH], *p;
    if (strlen(rel_path) >= sizeof(rel_copy)) return 0;
    strcpy(rel_copy, rel_path);

    for (p = rel_copy; *p; p++) {
        if (*p == '\\' || *p == '/') {
            char saved = *p;
            DWORD attr;
            *p = '\0';
            if (rel_copy[0] != '\0') {
                if (!safe_path_join(full_check, sizeof(full_check), base_dir, rel_copy)) return 0;
                attr = GetFileAttributesA(full_check);
                if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;
            }
            *p = saved;
        }
    }
    return 1;
}

static int ensure_parent_dirs(const char *filepath)
{
    char tmp[MAX_PATH], *p;
    if (strlen(filepath) >= sizeof(tmp)) return 0;
    strcpy(tmp, filepath);

    for (p = tmp; *p; p++) {
        if (*p == '\\' || *p == '/') {
            char saved = *p;
            if (p > tmp && *(p - 1) == ':') continue;
            *p = '\0';
            if (tmp[0] != '\0' && strcmp(tmp, ".") != 0) {
                DWORD attr = GetFileAttributesA(tmp);
                if (attr == INVALID_FILE_ATTRIBUTES) {
                    if (!CreateDirectoryA(tmp, NULL)) return 0;
                } else if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;
            }
            *p = saved;
        }
    }
    return 1;
}

static void cleanup_empty_parent_dirs(const char *base_dir, const char *rel_path)
{
    char dir_rel[MAX_PATH], full_dir[MAX_PATH], *slash;
    if (!is_safe_rel_path(rel_path) || strlen(rel_path) >= sizeof(dir_rel)) return;
    strcpy(dir_rel, rel_path);
    while ((slash = strrchr(dir_rel, '\\')) != NULL) {
        *slash = '\0';
        if (dir_rel[0] == '\0') break;
        if (!safe_path_join(full_dir, sizeof(full_dir), base_dir, dir_rel)) break;
        if (!RemoveDirectoryA(full_dir)) break;
    }
}

#endif
