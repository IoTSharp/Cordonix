# Cordonix Project Rules

## Purpose and boundaries

Cordonix (`cdx`) implements typed local execution and workspace operations in C11 on Windows (MSVC) and Linux (GCC/POSIX). Start with the affected contract in `include/cdx/` and its implementation in `src/cdx-core/` (processes), `src/cdx-workspace/` (documents) or `src/cdx-protocol/` (dispatch). Check platform support before promising the same behavior on both systems.

The core must not execute command strings through `cmd`, PowerShell, Bash, WSL, or another shell. It may launch an explicitly supplied native executable with a literal argv array. Git, ripgrep, compilers and language tools remain external programs; this project does not reimplement them.

`apply_patch` remains the preferred ordinary UTF-8 source-edit path in Codex. The project’s document core handles strict encoding, hash-checked edits, in-memory sessions and explicit commits for files that need those guarantees.

## Source and document contracts

- Keep program, arguments, working directory, file path, text content, encoding and expected hash in separate fields.
- Reject NULs, line breaks in path fields, code-shaped path values, ambiguous edit counts and stale hashes before writing.
- Preserve raw bytes, BOM, encoding and EOL style. Never use silent replacement or ignored decode errors.
- Keep `dirty_in_memory`, `written_to_disk`, `file_changed`, `unknown`, `timed_out` and `no_match` distinct.
- A timeout after an external mutation may be UNKNOWN; do not automatically retry a mutation.

## Engineering decisions

Apply these rules to source, tests and documentation. Implement authorized requirements and demonstrated defects within scope without requesting the same approval again.

- Before implementing a speculative defense, document the concrete failure, likelihood, affected boundary and maintenance cost. Propose the smallest change and wait for human confirmation.
- Preserve the language, build system and workflow. New tools, dependencies, frameworks, generators or processes require a reason, explicit scope and human approval.
- Validate external input once at each trust boundary. Pass confirmed values internally. Keep the normal path visible and separate complex checks, cleanup and recovery. Extract helpers or types for reuse, complexity or an independent domain concept.
- Comment only implicit invariants, surprising decisions and protocol or filesystem constraints.
- For generated artifacts, including reproducible AI outputs, edit the generator, template, schema or parameters and regenerate. Edit ordinary maintained C source directly, including AI-assisted source.
- Exercise observable behavior through the real implementation. Prefer bounded fixtures and local processes to mocks. Never duplicate the business algorithm in tests.

## C implementation

- Implement Cordonix features, examples and new acceptance logic in C11. Limit C++ to a necessary, explicitly scoped component. Do not add managed scripts or SDK dependencies to implement project features. External tools requested by callers remain separate programs.

- Use standard C11 where possible and isolate Windows APIs in platform files.
- Windows process ownership uses `CreateProcessW`, suspended startup, Job Object assignment before resume, bounded pipe readers and verified cleanup.
- Windows paths use UTF-16 APIs; UTF-8 conversion is strict. CP936/GBK is explicit and round-trip checked.
- File commits use a same-directory temporary file, flush, metadata checks and atomic replacement. Multi-file atomicity is not claimed without a journal or filesystem transaction.
- Avoid unbounded allocations, implicit locale conversions, global mutable caches and process-name cleanup.

## Validation

- Every loop, batch, wait and retry has a small bound, a wall-clock limit and a cancellation path.
- The Windows build uses the verified MSVC path and C11 warnings as errors. Debug validation should include static analysis and sanitizer coverage where the toolchain supports it.
- Test fixtures cover Unicode, spaces, quotes, `$()` literals, newlines, CP936, UTF-8 BOM, CRLF, mixed EOL, stale hashes, ambiguous matches, timeouts, cancellation, descendant cleanup and output limits.
- Windows uses `eng\build.cmd` and the final gate `eng\test.cmd`. Run these scripts in the development terminal. Cordonix `execute_program` rejects batch entry points.
- Linux uses `sh eng/build-linux.sh` and `sh eng/test-linux.sh`. Both platforms' test entry points build first. Check [CI](.github/workflows/ci.yml) for packaging and installation jobs. Keep test binaries and fixtures under `build/`.
- Report the platform, command and observed result for each applicable gate. Keep unrun checks explicit. Native tests, installed runtime and fresh Codex MCP interoperability are independent. For MCP changes verify the connected runtime and its advertised schema using the [MCP guide](docs/mcp-tool-guide.md).

## Git and delivery

- Preserve unrelated changes and keep generated binaries, `.vs`, build directories, caches and local receipts out of Git.
- Commit or publish only with explicit authorization for that action. Use Conventional Commits.
- Update README, ROADMAP, HANDOFF and CHANGELOG when a public contract or gate changes.
