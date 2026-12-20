# Single-document edit batches

`workspace_edit` can apply 1–32 ordered literal replacements to one open document
using its current memory SHA-256. The complete batch either changes memory or
leaves the original memory revision intact. `workspace_commit` remains the
explicit disk-write operation.

Use ordinary `apply_patch` for small, maintained UTF-8 source edits. The workspace
route is useful when several replacements need one revision check, or when the
file's explicit CP936, BOM, EOL and disk-conflict guarantees matter.

## Preview, apply and commit

Open the document in the current MCP session with `workspace_open`. Use the
returned `document_id` and `memory_sha256` in the request.

```json
{
  "document_id": 1,
  "expected_sha256": "<current memory_sha256>",
  "edits": [
    { "old": "alpha", "new": "gamma", "expected_count": 1 },
    { "old": "gamma", "new": "delta", "expected_count": 1 }
  ],
  "dry_run": true,
  "timeout_ms": 15000
}
```

Each edit sees the preceding edit's candidate text. In this example the second
replacement finds `gamma` created by the first. Matches within one edit are
literal, left-to-right and non-overlapping. Each edit searches only the text
available when it starts. There is no fuzzy matching or position-based overlap
resolution.

`dry_run` defaults to `true`. A successful preview returns `status: "preview"`,
the candidate byte counts and a bounded difference, while memory SHA, dirty state
and disk remain unchanged. Review the difference and apply the same batch with
`dry_run: false` against the still-current SHA. A successful application returns
`status: "ok"`, the resulting memory SHA and `written_to_disk: false`.

Call `workspace_commit` with the document ID to write the applied revision.
Commit verifies the original disk identity and SHA before replacement. A changed
file returns `file_changed`, preserves the external writer's bytes and leaves
the candidate dirty in memory. Close the document after committing, or explicitly
discard dirty memory with `workspace_close` and `discard: true`.

## Parameters and limits

| Parameter | Contract |
| --- | --- |
| `document_id` | ID returned by `workspace_open` in this same MCP session. |
| `expected_sha256` | Current memory SHA, checked against the starting revision. |
| `edits` | Array of 1–32 replacement objects, applied in array order. |
| `edits[].old` | Nonempty exact UTF-8 anchor, not a regular expression. |
| `edits[].new` | Exact replacement text. An empty string deletes matches. |
| `edits[].expected_count` | Required exact occurrences, default 1, range 1–10000. |
| `dry_run` | Boolean, default `true`. Set `false` to change memory only. |
| `preserve_mixed_eol` | Top-level boolean, default `false`. Enables literal edits to a revision containing both LF and CRLF. |
| `timeout_ms` | Whole-batch deadline, default 15000 ms, range 1–60000 ms. |

Supply either top-level `old`, `new` and optional `expected_count` or an
`edits` array. Mixing the forms, including top-level `expected_count` with
`edits`, is a validation error. The existing 8 MiB document limit and strict
encoding rules apply. CP936 replacements must be representable without loss.

## Editing mixed line endings

Both forms reject mixed line endings by default. To edit a file containing
`first\r\nremove\nlast\r\n`, preview the following request with the live
document ID and memory SHA. The first edit removes one complete LF line.
The second replaces the last line with two explicitly terminated lines.

```json
{
  "document_id": 1,
  "expected_sha256": "<current memory_sha256>",
  "preserve_mixed_eol": true,
  "edits": [
    { "old": "remove\n", "new": "" },
    { "old": "last\r\n", "new": "one\ntwo\r\n" }
  ],
  "dry_run": true
}
```

The candidate is `first\r\none\ntwo\r\n`. The flag applies to the starting
revision for this request only. The batch can temporarily have a single line
ending style. After application `workspace_read` reports the actual resulting
`eol`, including `none` if all line breaks were removed.

- Copy exact anchors from the current revision. Include both characters when
  replacing a CRLF. A match beginning or ending inside a CRLF fails.
- Write LF as `\n` and CRLF as `\r\n` in JSON. The editor leaves surrounding
  bytes, encoding and BOM intact and never guesses a line ending.
- A bare CR in the source or replacement returns `mixed_eol`. The opt-in
  retains the existing restrictions for a uniform LF or CRLF input.
- The same SHA, exact occurrence count and rollback checks apply. An invalid
  later edit leaves the entire starting revision intact.

Native callers can use `cdx_document_edit_utf8_ex` and
`cdx_document_edit_batch_utf8_ex` with `preserve_mixed_eol=1`. Existing C
entry points retain the strict default.

## Result and difference

A batch result reports `edit_count`, `completed_edits`, zero-based
`failed_edit_index` (or `null`), and bounded `edits` records with `index`,
`status`, `expected_count` and `actual_count`. Per-edit success describes candidate
processing; a failing batch never partially applies those earlier candidates to
the live document. Later unprocessed edits are reported as not run.

`bytes_before` and `bytes_after` count the document's encoded bytes, including a
BOM. `memory_sha256` describes the actual current memory revision, so a preview
or failed batch retains the original SHA. A successful batch's `preview_sha256`
describes the complete candidate encoded bytes, including their BOM; it equals
the resulting memory SHA after application. `dirty_in_memory` and
`written_to_disk` retain their separate meanings.

`diff` describes one changed UTF-8 byte span after common prefix and suffix:

| Field | Meaning |
| --- | --- |
| `prefix_bytes` | Unchanged UTF-8 bytes before the changed span. |
| `removed_bytes` | Full number of old UTF-8 bytes in that span. |
| `added_bytes` | Full number of new UTF-8 bytes in that span. |
| `before` / `after` | Leading text of the respective span, each at most 8192 UTF-8 bytes. |
| `truncated` | `true` when either span exceeds its preview budget. |

Span boundaries and preview endings respect UTF-8 and CRLF boundaries. The
difference is a deterministic bounded preview, not a minimal line diff. Text
between distant edits can be included in the span. A truncated preview does not
change whether the batch can be applied; inspect full candidate memory after
application using bounded `workspace_read` pages before committing when needed.

An ambiguous match, missing anchor, stale SHA, encoding error, cancellation or
timeout preserves the starting live memory and disk. A timeout is not permission
to repeat a disk mutation. This feature provides one-document memory
transactions; it does not claim multi-file atomicity or persistent sessions
across separate CLI invocations.

## Verification

Run `eng\test.cmd` on Windows or `sh eng/test-linux.sh` on Linux. Both gates
run `tests/workspace/test_edit_batch.c` for byte preservation, mismatch rollback,
strict defaults and explicit mixed edits, plus `tests/protocol/test_stdio.c` for
MCP validation and memory readback. The existing stdio receipt harness can
also exercise the compiled executable independently.

```text
python tests/protocol/edit_batch_stdio.py --executable build/bin/cdx.exe --output build/edit-batch-windows
python3 tests/protocol/edit_batch_stdio.py --executable build/linux/bin/cdx --output build/edit-batch-linux
```

The harness has a 128-call / 100-check bound, a maximum 120-second wall-clock
budget, signal cancellation and owned-process cleanup. `--pilot` runs the small
schema and legacy compatibility check first. Outputs must be new directories
under `build/`; raw RPC frames and receipts remain there, while task-created
document fixtures are removed. Receipts separate source behavior from installed
runtime adoption, packaging and public release.

For a small reproducible traffic comparison, add `--measure-only` with a new
output directory. This mode performs six equivalent legacy edits and one
six-edit batch, checks identical final text and memory SHA, and counts the exact
request and response UTF-8 bytes for the edit RPCs. It has a twenty-RPC bound and
keeps the original frames. Initialization, opening, reading and closing are
retained in the receipt but excluded from the edit-only comparison. A fixed
six-edit task does not establish token, billing or general workload savings.
