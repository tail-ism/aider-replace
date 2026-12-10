# AGENTS.md — Architectural & Maintainer Guide for AI Agents

This repository contains a strict ANSI C (`C89`) atomic unified & `SEARCH/REPLACE` diff patcher for Windows (`aider_replace.c` + modular headers `path_win32.h`, `hunk_io.h`, `manifest.h`, `apply_create.h`, `apply_modify.h`, `apply_sr.h`) and its integration test suite (`aider_test.c`).

## Core Philosophy
- **Code is disposable; invariants are permanent.** Rewrite freely when needed, provided every invariant and test assertion below holds.
- **Zero fuzzy matching.** Context, deletion, and `<<<<<<< SEARCH` lines require exact 1:1 line-for-line equality. Shifted `@@` hunks and `<<<<<<< SEARCH` blocks align only on a unique exact match (`match_count == 1`).
- **Strict ANSI C (C89) + Win32 API only.** No C99/C11 constructs (`//` comments, mid-block variable declarations, `snprintf`, `stdbool.h`, `stdint.h`). Compile cleanly under both `cl /W4` and `gcc -std=c89 -Wall -Wextra`.

---

## Architecture & Execution Pipeline

### 1. Single-Pass Manifest Indexing (`build_manifest`)
- Scans the `.diff` file once in binary mode (`"rb"`), recording byte offsets (`ftell`) for each `--- ` header.
- Strips optional UTF-8 BOM (`0xEF 0xBB 0xBF`) on line 1.
- Classifies operations into `OP_CREATE`, `OP_DELETE`, or `OP_MODIFY`. Cross-file renames/copies (`minus_rel != plus_rel` where neither is `/dev/null`) are explicitly rejected.
- Enforces **manifest-level uniqueness** (`_stricmp` case-insensitive) after full path canonicalization so duplicate or aliased targets cannot bypass validation.
- Validates hunk line-count bounds (`old_rem`, `new_rem`) and rejects out-of-bounds hunk body lines (`+`, `-`, `' '`) appearing after a hunk closes without a new `@@` header.

### 2. Two-Phase Atomic Execution (`run_manifest_pass`)
- **Phase 1 (`MODE_VALIDATE_SILENT`)**: Executes all file loads, directory-vs-file collision checks (`validate_parent_dirs`), and hunk applications strictly in memory with **zero disk writes**.
- **Phase 2 (`MODE_COMMIT`)**: Runs only if Phase 1 produces `0` errors across every manifest entry.
- **`--check` (`MODE_CHECK_VERBOSE`)**: Runs Phase 1 with verbose per-file diagnostics and exits without touching disk.

### 3. Determinism & Idempotency Rules
- **Multi-hunk partial idempotency**: Tracks `cumulative_delta` across hunks within a file so already-applied earlier hunks shift expected offsets accurately for subsequent pending hunks.
- **Full idempotency**: Re-applying an already-applied patch returns exit code `0` without duplicating lines or modifying files.
  - `OP_CREATE`: Succeeds as a no-op if the target file exists with identical lines, `eol_style`, and `has_trailing_newline`; fails if content or EOL differs.
  - `OP_DELETE`: Succeeds as a no-op if the target file is already absent (and cleans up empty parent directories); fails if the file exists with unaccounted trailing lines.
  - Pure `+` / `-` blocks: Checked against `orig` (and trailing context when present) before failing on mismatch.

### 4. Win32 Path Canonicalization & Security (`normalize_diff_path` / `is_safe_rel_path`)
- Unquotes C-style git paths (including octal UTF-8 escapes like `\303\251`), strips `a/` and `b/` prefixes, collapses `.` segments, and trims trailing spaces/dots per segment to mirror Win32 kernel path normalization.
- Rejects:
  - Parent traversal (`..`), rooted/UNC paths (`\`, `/`), drive letters (`C:`), and NTFS Alternate Data Streams (`:`).
  - Windows reserved DOS device names (`CON`, `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`, `CONIN$`, `CONOUT$`), including variants with extensions or trailing spaces/dots (`COM1.txt .`).

### 5. Line Buffer & File Fidelity
- `DynLine` grows dynamically via `realloc`—never reintroduce fixed-size line buffers (`fgets` with static arrays).
- Preserves each target file's original line ending (`EOL_CRLF` vs `EOL_LF`) regardless of the `.diff` file's line endings.
- Tracks and honors `\ No newline at end of file` markers across additions, deletions, and trailing context lines.
- `cleanup_empty_parent_dirs` removes emptied subdirectories bottom-up after `OP_DELETE` and halts at non-empty directories or `base_dir`.

---

## Build & Verification Commands

All changes must compile with zero warnings and pass all **34 test groups** in `aider_test.c`:

```bat
:: MSVC
cl /W4 /D_CRT_SECURE_NO_WARNINGS aider_replace.c /Fe:aider_replace.exe
cl /W4 /D_CRT_SECURE_NO_WARNINGS aider_test.c /Fe:aider_test.exe
aider_test.exe

:: MinGW / GCC
gcc -std=c89 -Wall -Wextra aider_replace.c -o aider_replace.exe
gcc -std=c89 -Wall -Wextra aider_test.c -o aider_test.exe
aider_test.exe
```

## Guardrails for Future Modifications
1. **Never name temporary test files after DOS devices** (e.g., `com1.diff`, `nul.txt`)—Windows `fopen` opens the character device and fails.
2. **Keep `build_manifest` and `process_*_entry` state machines in sync.** Any change to header parsing, `in_hunk` transitions, or `\ No newline` handling must be reflected in both the manifest indexer and the execution pass.
3. **Preserve intentional scope exclusions** unless explicitly requested: binary patches, symlink/mode-only diffs, cross-file renames, >2 GB diffs (`long` `ftell` offsets), and `>MAX_PATH` paths.
