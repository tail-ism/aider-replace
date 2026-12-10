https://github.com/tail-ism/diff-patch/commit/tools.diff


# Atomic Unified Diff Patcher (Windows, Strict C89)

A deterministic, two-phase unified aider replace patcher (`aider_replace.c`) and comprehensive validation suite (`aider_test.c`) built in strict ANSI C (C89) for Windows.

## Build & Run

### MSVC
```bat
cl /W4 /D_CRT_SECURE_NO_WARNINGS aider_replace.c /Fe:aider_replace.exe
cl /W4 /D_CRT_SECURE_NO_WARNINGS aider_test.c /Fe:aider_test.exe
aider_test.exe
```

### MinGW / GCC
```sh
gcc -std=c89 -Wall -Wextra aider_replace.c -o aider_replace.exe
gcc -std=c89 -Wall -Wextra aider_test.c -o aider_test.exe
./aider_test.exe
```

### CLI Usage
```bat
aider_replace.exe <target_directory> <patch.diff> [--check]
```
* Exit `0`: All operations applied (or already idempotently applied / verified under `--check`).
* Exit `1`: Validation, security, or I/O failure. Zero files are modified on disk when validation fails.

---

## Architectural Invariants (Agent Handoff)

1. **Strict 1:1 Determinism (No Fuzzy Matching)**
   * Supports both standard `@@ -old +new @@` unified hunks and line-count-free `<<<<<<< SEARCH` / `=======` / `>>>>>>> REPLACE` blocks.
   * Context (`' '`), deletion (`'-'`), and `SEARCH` lines match sequentially 1:1; shifted `@@` hunks and `SEARCH` blocks require a unique exact match (`match_count == 1`).
2. **Two-Phase Atomic Execution**
   * **Manifest Scan (`build_manifest`)**: Single-pass index of file headers, byte offsets (`ftell`), hunk counts, `SEARCH/REPLACE` blocks, and path safety.
   * **Phase 1 (`MODE_VALIDATE_SILENT`)**: Executes all matches, `VFileCache` sequential multi-block chaining, parent-directory collision checks, and idempotency checks in memory with zero disk writes.
   * **Phase 2 (`MODE_COMMIT`)**: Runs only after Phase 1 succeeds across every manifest entry.
3. **Idempotency Guarantees**
   * Re-applying an already-applied patch (full or partial multi-hunk) exits `0` without duplicating lines or corrupting offsets.
   * `OP_CREATE` over an existing file succeeds only if content, trailing newline state, and EOL style (`LF` vs `CRLF`) match identically; otherwise it aborts atomically.
   * `OP_DELETE` succeeds if the target is already absent (cleaning up empty parent directories up to, but never including, `<target_directory>`).
4. **Windows Path & Security Hardening**
   * Unquotes C-style octal/escaped git paths (e.g., `"a/caf\303\251.txt"`), strips `a/` and `b/` prefixes, and collapses `.` segments.
   * Normalizes trailing spaces and dots per segment to match Win32 path canonicalization and prevent duplicate-target bypasses (`foo.txt` vs `foo.txt .`).
   * Rejects `..` traversal, rooted/UNC paths, drive letters (`C:`), NTFS Alternate Data Streams (`:`), case-insensitive duplicate targets, cross-file renames (`---` != `+++`), and Windows reserved DOS device names (`CON`, `PRN`, `AUX`, `NUL`, `COM1`-`COM9`, `LPT1`-`LPT9`, including with extensions or trailing dots).
5. **Formatting & Buffer Fidelity**
   * Dynamic line reader (`DynLine`) handles arbitrarily long lines without fixed `MAX_PATH` or `MAX_LINE_LEN` truncation.
   * Preserves target file line endings (`LF` vs `CRLF`) regardless of the `.diff` file's EOL style, and honors `\ No newline at end of file` markers across additions, deletions, and trailing context lines.

---

## Intentional Scope Limits

* **Cross-file renames/copies** (`--- a/old` / `+++ b/new`) are rejected rather than implicitly deleting/renaming files.
* **Binary patches** (`GIT binary patch`) and **mode-only (`chmod`) diffs** without hunks are not supported.
* **File size / path length**: Diff offsets use C89 `long` (2 GB limit on Windows) and Win32 ANSI `MAX_PATH` (260 chars).

---

## Test Suite (`aider_test.c`)

Contains **34 test groups (108 assertions)** covering:
* **Core Operations**: Create, modify, delete, empty file creation/deletion, single-line hunk shorthand (`@@ -1 +1 @@`), and dynamic lines > 10 KB.
* **Idempotency & Atomicity**: Full re-run idempotency, multi-hunk partial idempotency with cumulative offset shifts, pure `+` / `-` hunks (including zero-context and EOF boundaries), `--check` dry-run mode, and multi-file atomic rollback.
* **Formatting & Encoding**: UTF-8 BOM + extended git headers, C-octal escaped UTF-8 paths, cross-EOL (`CRLF` diff on `LF` target and vice versa), and `\ No newline at end of file` preservation, addition, and removal.
* **Security & Malformed Input**: Traversal (`..`), drive letters, UNC paths, NTFS ADS (`:`), reserved DOS devices, case-insensitive and canonicalized duplicate targets, truncated hunks, out-of-bounds hunk lines, overlapping hunks, and parent file-vs-directory collisions.
