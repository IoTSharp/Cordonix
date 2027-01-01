# MCP tool discovery and selection

Use the connected server's tool names and `inputSchema` as the execution
contract. This guide describes the source tree, including development
capabilities; a skill file, successful build or changed configuration does not
add a tool to an already-running MCP connection.

## Discover the connected contract

Call `tool_info` once when verifying the runtime. Record its version, platform
and `runtime=C11`, then inspect the actual `tools/list` for the connection.
Clients can display qualified names such as `mcp__cordonix__data_query`; the
server tool name in `tools/list` is `data_query`. Use the schema actually
returned, including required fields, enums and bounds. Do not infer support
from a fixed total tool count or a source checkout's documentation.

Since 0.8.0, the MCP response includes `tool_profile` and `advertised_tools`
(an array of unqualified names). These describe the server before any client
filtering. Older builds and standalone `--request` results may omit them.
Discover the client's visible names once, then inspect only the signatures
needed for the current task. A profile change takes effect on a new connection.

| Task | First choice | Check before continuing |
| --- | --- | --- |
| Read several files or line ranges | `read_files` | 1–32 items, 1–1000 lines per range, 1–262144 UTF-8 bytes per item. Page by `next_line` and inspect each status. |
| Find paths or search text | `find_files` for names, `search_text` for content | Check uncertain roots with `stat`. Use `find_program` to resolve rg and Git. |
| Inspect or run Git | `git_status` for Git's raw status stream, `execute_program` for other commands | Let Git define status semantics. Inspect raw stdout, `stdout_base64`, exit status, limits and cleanup. Use `execute_program` when a caller needs branch, ref or diff commands. |
| Combine commands | `execute_program` with 1–8 steps | Use `auto_output_budget:true` to allocate omitted output limits. Use `expect_stdout_line` on a Git step for an exact line check. [Examples](execution-assertions.md) |
| Read different kinds of information | [`batch_read`](combined-reads.md) | Up to 16 independent reads with labels, a deadline and a total response budget. |
| Inspect a package or assembly | [`read_metadata`](file-metadata.md) | Select `format:"zip"` or `format:"assembly"`. Limit 64 MiB. |
| Filter JSON, CSV or JSONL | `data_query` in `local-code` or `full` | Require `scan_complete` for totals. |

Combine different tool results in the caller. Correct invalid inputs before
launch. Check effects after an uncertain write. A policy or permission denial
applies across entry points, including scripts and alternate executors.

If the client cannot expose the raw tool list, use its tool-discovery interface
and record the visible tool names and schemas. A missing interface is an
evidence limitation. Testing a separate binary proves that binary's contract,
not the current client's adoption.

The [installation guide](install-update.md) provides stable Windows and Linux
client configuration and the fresh-process procedure. Windows uses
`cdx-launch.exe --launch --mcp` and reads `current.json` for each launch.
Both launchers start a separate update worker on the first launch each day. Linux uses `launch.sh`, then follows `current/cdx`. A direct versioned entry skips startup checks. Updating
either pointer does not replace an existing MCP process. Start a new client
connection under its lifecycle owner; do not terminate shared MCP services.

## Tool profiles and execution projections

The development executable accepts `cdx --mcp [--tool-profile full|local-code|codex]`.
The current development profile advertises 42 tools in `full` and 34 tools in
`local-code`, in the same order with identical retained schemas. `codex` advertises
33 tools. It omits `ssh`, `sftp`, `http`,
`network`, `serial`, `phone`, `screenshot` and `vnc_screenshot`. Every retained
schema is identical to full. Selection is fixed for that process; start a new
connection with another profile to change it. Unknown names exit with code 2 and
an explicit stderr error. Profiles control advertisement; direct `tools/call`
continues to validate the complete supported-tool set and original arguments.

`codex` advertises 32 local coding tools. It keeps typed file reads and edits,
search, Git status, program discovery, bounded execution, process inspection and
diagnostic helpers. It omits `data_query` from `local-code` so ordinary coding
sessions carry a smaller discovery surface while the composite file-operation
schema remains usable.
Choose `local-code` or `full` when those operations or network, device and visual
tools are needed. The profile changes discovery only and does not grant extra
permissions.

`execute_program` keeps `full` as its default result and adds three inputs:

| Input | Default / limits | Behavior |
| --- | --- | --- |
| `result_mode` | `full` or `summary`; default `full` | Selects the representation after one execution; summary requires a log path. |
| `summary_tail_bytes` | 1024; 1..8192 | Maximum captured raw bytes per stream returned in `stdout_tail_base64` and `stderr_tail_base64`. |
| `capture_log_path` | Omitted for ordinary full; required for summary | Absolute new binary file with an existing parent. Existing paths are never replaced. The caller owns retention. |

Both results preserve `status`, `process_status`, known/null `exit_code`, cleanup
and remaining-process observations, declared output encoding, native errors and
`output_truncated`. Summary adds `summary_truncated` for capture bytes omitted
from its tails. This is independent of process truncation: the process might have
produced bytes beyond the capture limit. Tail Base64 preserves arbitrary bytes,
including split multibyte characters; decode only with the declared encoding and
without silent replacement. Full retains decoded stdout/stderr, or each original
Base64 stream when strict decoding fails.

`stdout_bytes` / `stderr_bytes` and their SHA-256 values describe the bounded
captured bytes. `captured_sha256` hashes captured stdout followed by captured
stderr; `digest_scope="captured_stdout_then_stderr"` excludes any uncaptured
output. No digest claims to cover unlimited output or the log header.

The log starts with ASCII `CDX-CAPTURE-1`, then LF-separated `stdout_offset`,
`stdout_bytes`, `stderr_offset` and `stderr_bytes` decimal fields and a blank line.
The raw stdout bytes and raw stderr bytes follow with no added separators. The
response's `capture_log` provides the same offsets, `header_bytes`, total `bytes`,
`written_to_disk` and `cleanup_complete`. These offsets permit independent binary
readback, including embedded NULs or invalid text. Publication reuses the native
flushed temporary-file and no-replace mechanism with its bounded 15-second budget.

Invalid mode, missing summary path or invalid path syntax is rejected before
execution. A later log collision, missing parent, cancellation or write failure
returns the full captured result in the same response (`result_mode="full"`),
with independent `capture_log_status` and publication/cleanup fields. Cancellation
can therefore produce a full fallback. Process status remains authoritative even
when logging fails. No command is replayed to recover output; reconcile an unknown
transport outcome before another execution.

The fixed-corpus source harness is documented in
`tests/acceptance/context_efficiency_baseline.md`. It measures schema/result/wire
bytes, hashes and fixture outcomes. Tiny output can grow under summary because
log/hash metadata costs bytes. Tokenizer/provider usage and real agent task
success require independent measurements.

## Command templates

Use a template when the connected `execute_program` schema advertises it.
The same object works with `cdx --run`. Supply the absolute executable
and working directory, a short `purpose`, and exactly one of `template`
or `args`. For templates, omit `args` entirely, including an empty array.
The executable basename must match the selected tool. This checks a name,
without discovering, installing or authenticating the program.

```json
{
  "program": "C:/Program Files/Git/cmd/git.exe",
  "cwd": "D:/repo",
  "purpose": "检查已暂存的指定文件",
  "template": {"kind": "git_diff", "staged": true, "stat": true, "files": ["src/中文, A[1].cs"]}
}
```

| Kind | Program | Required template fields beyond kind | Optional fields |
|---|---|---|---|
| `git_diff` | git | None | `files`, `staged` and `stat` (both false by default) |
| `git_log` | git | None | `files`, `limit` from 1 to 100, default 10 one-line commits |
| `dotnet_build` | dotnet | Absolute `project` path | `configuration`, `no_restore` (default false) |
| `dotnet_test` | dotnet | Absolute `project` path | `configuration`, `no_restore` (default false) |
| `docker_ps` | docker | None | `all` (default false) |
| `docker_logs` | docker | `container` name or ID | `tail` from 1 to 1000, default 100 lines |
| `gh_pr_view` | gh | `repo` as owner/name and positive integer `number` | None |
| `gh_issue_view` | gh | `repo` as owner/name and positive integer `number` | None |

GitHub CLI execution inherits an explicit caller or parent proxy. When neither exists, Cordonix supplies `HTTP_PROXY` and `HTTPS_PROXY` as `http://127.0.0.1:7890` for that child only. A failed `gh` call reports `failure_kind=network_unavailable` for connectivity errors, `authentication_required` for authentication messages or exit code 4, and `gh_error` for other CLI failures. Network failure does not imply missing login.

Git receives `--literal-pathspecs` and a `--` separator before the file list.
Omit `files` for all files or give 1–32 paths. The template rejects empty,
multiline and code-shaped paths. Installations with other executable names
and commands with other options can use literal `args`. Pass timeout, output
limits, environment, stdin and capture settings at the top level as usual.

An unknown kind, incompatible field, program name mismatch or invalid range
returns `validation_error` with `started:false`. The normal process and
cleanup contract applies once launched. Project files, SDK support, service
connections and permissions are checked by the external program. Builds can
restore dependencies and write artifacts. Templates do not retry failures.

## One-shot execution

Send one object directly to MCP `execute_program`. For a CLI caller, use a JSON
serializer to write the same UTF-8 object to `cdx --run arguments.json` or
pipe it to `cdx --run -` and close stdin. The input limit is 1 MiB. The
child receives only the object's `stdin` field. The older `--request` form
continues to take an envelope with `operation` and `arguments`.

```json
{
  "program": "C:/Program Files/Git/cmd/git.exe",
  "cwd": "D:/repo",
  "args": ["diff", "--stat", "--", "src/one file,a.cs"],
  "purpose": "检查指定文件的改动规模"
}
```

Use the actual program and checkout paths. Each array item is one argument.
Keep commas, quotes, spaces, empty arguments and newlines in the value.
Do not surround an argument with extra shell quotes. External tools are
chosen by absolute path. Cordonix implements execution and receipt handling
in native C11.

`--run` returns operation JSON on stdout and a summary with the observed
status on stderr. Its exit code is 0 for completed, 2 for invalid input or
an inaccessible request file, and 1 for other execution outcomes. Inspect
the child exit code and cleanup in the JSON. Supply a short `purpose` on
every call. For a single-program call, the purpose is included in the progress
message and result metadata summary when the caller supplies
`params._meta.progressToken`. Sequential batches use their ordered program list
for the progress message. Keep secrets out of that field. After each execution,
tell the user the program, purpose and outcome in the conversation.

An invalid argument such as a number in `args[1]` gives `validation_error`,
`started:false` and a field-specific message. Native validation can report
platform errors without a field name. `read_files` reports a bad item such
as `files[1].line_count` before loading any file. Both indices are zero-based.
Do not retry a timed-out mutation on the strength of a missing exit code.

For related independent commands, send `steps` instead of `program`, `cwd`
and `args` at the top level. Supply one to eight complete program objects.
Every step is validated before the first child starts. Steps run in order under
the shared top-level deadline, stop after the first failure or cancellation,
and return each completed result plus explicit `not_run` entries. The sum of
step `output_limit_bytes` values, including defaults, is capped at 262144
bytes. A step may use a command template, a literal argument array, a purpose,
capture logging and one strict output encoding just like a one-shot call.
The batch root accepts `steps`, optional `timeout_ms` and optional
`auto_output_budget`. When enabled, explicit byte limits remain fixed and
the unassigned steps divide the remaining capture budget. See
[Git assertions and budget sharing](execution-assertions.md). Set `output_encoding`
on each step. Each executable and working directory must exist before the batch
starts. A later failure leaves earlier effects in place. Check the individual
steps before deciding what to do next.

Single-program execution can capture up to 8 MiB in one call. Sequential steps
keep their combined 256 KiB capture budget. Use summary mode with a new capture
path for large builds so the returned response stays small. The process still
has a bounded capture and reports output truncation when that bound is reached.

## Output encoding and process failures

Default decoding is strict UTF-8. Choose `cp936` or `gbk` when the complete
stream is known to use CP936. A stream has one encoding for its entire byte
sequence. UTF-8 and CP936 mixed decoding, line fallback and encoding guessing
are rejected. Stream hashes and capture offsets always refer to raw bytes.
On failure, full mode retains the original Base64 stream. Summary mode keeps
the binary capture and tails.

Both projections return `stdout_decode` and `stderr_decode` with an explicit
status. A decoding failure leaves the process status, exit code and raw bytes
available for inspection. Do not replay an operation to recover its output.

`failure_kind` gives the primary execution problem. An unexpected child exit
is `exit_code`. Process errors such as `timed_out`, `cancelled`, `spawn_error`
and `output_limit` retain their names. Cleanup or output decoding alone
can yield `cleanup` or `output_decoding`. A normal result uses JSON null.
A rejected request uses `validation_error` with `started:false`. Inspect
`process_status`, `exit_code`, both streams and cleanup even when the top-level
status is `encoding_error`. Never replay an operation to recover its output.

## Native receipt summary

Run `cdx --summarize-receipts FILE...` with 1–16 absolute paths to execution
projection acceptance receipts. Each document has a 1 MiB parsing budget,
128 groups and 128 calls at most. A shared ten-second budget is checked
around synchronous reads. Escaped NULs in captured data are represented
as text in a private parse copy and counted. The command writes totals
as JSON to stdout and a readable summary to stderr. Exit 0 means all
receipts passed, 1 means a recorded failure, and 2 reports an input or
read error. Prior receipts lack per-task attempts, so the first-attempt
indicator stays unknown.

## Read a captured diagnostic page

Use the original execution's published capture path after checking
`capture_log_status=ok` and `capture_log.written_to_disk=true`.

```json
{"capture_log_path":"D:/repo/build/test.capture","stream":"stderr","max_records":8}
```

`diagnostic_view` accepts either `raw_log` or the path and one stream
(`stdout` or `stderr`). The selected source must be NUL-free and use one
declared encoding, UTF-8, CP936 or `gbk`, up to 1 MiB by default. The reader
validates the complete selected stream before decoding from the requested raw
offset. Decoded text is also limited to 1 MiB. Offsets and SHA-256 refer to
the original captured bytes.
A malformed header returns `invalid_input`. Invalid stream encoding
returns `encoding_error`. Other stream bytes are not decoded. A synchronous
snapshot has the document reader's 8 MiB file limit and cancellation checks
around the read. The original capture remains available.

Each page contains 1..64 records at most. Pass a non-null `next_offset` as
`start_offset` to continue at a line boundary. Both it and record
`source_offset` count bytes from the start of the selected source. Add
`stream_offset` to locate a record in the file. Compare `stream_sha256`
with the original execution's matching stream digest on **every** page.
Each call rereads disk. Stop on a mismatch. `source_bytes` covers the
whole selected stream. Page status and unparsed counts describe this page.
Retain the original process status and `output_truncated` separately.

## Select a tool by the requested result

On installed 0.4.1, await Cordonix calls sequentially within one connection:
overlapping calls can return `-32001` before the tool starts, including valid
directory listings. The 0.5.0 [request scheduler](mcp-request-scheduling.md)
queues overlapping calls with bounded capacity and cancellation. Installation
and a fresh connection are required to adopt that behavior; a successful local
build does not change an existing connection.

| Need | Tool and minimum fields | Result boundary |
| --- | --- | --- |
| Identify the connected runtime | `tool_info` with `{}` | Compare `tool_profile` and `advertised_tools` against visible names. Check version, build revision, dirty flag and update capability. Counters track logical operations per session. |
| Run one local program | `execute_program`: absolute `program`, literal `args`, absolute `cwd` | Bounded execution owns descendants. Inspect exit/status/cleanup; never launch persistent services here. |
| Read Git changes | `git_status`: absolute Git `program`, worktree `cwd` | Returns Git's raw status output and process result. It does not stage, modify or reinterpret Git. |
| Inspect local processes | `query_processes`: optional name/command filters | Windows only, read-only. Partial access and truncated results are not a complete process inventory. |
| Search file contents | `search_text`: absolute rg `program`, `cwd`, `patterns`, `roots` | Fixed strings by default; use `literal:false` for regex. `no_match` differs from failure. |
| Read fresh disk text | `read_file`: absolute `path` | Select line, tail or raw mode. `encoding` defaults to BOM/strict UTF-8 auto detection. |
| List immediate children | `list_directory`: absolute `path` | No recursion; check `truncated`. Use `find_files` for recursive filenames. |
| Normalize an existing path | `resolve_path`: absolute `path` | Lexical normalization; does not resolve to a physical symlink target. |
| Verify declared file encodings | `verify_encoding`: `paths`, explicit `encoding` | Fresh-byte decoding and exact round-trip; `auto` forbidden. Incomplete rows remain `not_run`. |
| Open a memory document | `workspace_open`: absolute `path` | Returns a session-local `document_id`; close after use. Separate CLI requests do not share it. |
| Read memory text | `workspace_read`: `document_id` | Default byte mode or explicit line/tail/raw mode; does not reload disk. |
| Find memory text | `workspace_search`: `document_id`, literal `pattern` | Returns UTF-8 byte offsets, up to 100 matches; no regex. |
| Inspect a memory revision | `workspace_status`: `document_id` | The disk SHA is the loaded/last-committed snapshot, not a fresh disk check. |
| Replace memory text | `workspace_edit`: `document_id`, current `expected_sha256`, `old`, `new` | Expected count defaults 1. Preview by default; `dry_run:false` applies only in memory. |
| Preserve mixed LF and CRLF | `workspace_edit` with `preserve_mixed_eol:true` | Match exact line endings in an existing mixed document. Cutting a CRLF pair or introducing lone CR is rejected. [Examples](single-document-edit-batches.md) |
| Batch ordered edits in one document | `workspace_edit`: `document_id`, initial `expected_sha256`, `edits:[{old,new,expected_count}]` | 1..32 sequential edits, all succeed or memory rolls back; default preview includes bounded before/after text and explicit truncation. Do not mix with top-level `old`/`new`/`expected_count`. [Contract](single-document-edit-batches.md). |
| Convert encoding | `workspace_convert_encoding`: `document_id`, current `expected_sha256`, `encoding` | Lossless memory conversion; preview by default. Commit separately. |
| Save a memory document | `workspace_commit`: `document_id` | Rechecks disk identity/SHA before one-file replacement; inspect `written_to_disk`. |
| Release a memory document | `workspace_close`: `document_id` | Dirty memory requires a successful commit or explicit `discard:true`. |
| Probe or execute SSH | `ssh` takes `target` or a trusted `profile`. Execution requires `action=execute` and `script`. | `backend=auto` selects Windows native for probes, pins, explicit agents, jump or PTY and OpenSSH for aliases and unpinned key files. |
| Use [USM GateShell](native-ssh.md#usm-gateshell-with-the-existing-dpapi-vault) | Windows `ssh`, trusted default profile with `route=gateshell`, `action=execute`, `require_root=true` | Verify `asset_selected`, `root_verified`, remote outcome and exit. With an older MCP, use a verified development binary's `--request -` on stdin before any dispatch. |
| Reuse a verified connection | Windows MCP native `ssh` execute or `sftp` with `reuse_ms` on each call | Direct or jump, one idle connection, 1000–300000 ms. Read `connection_reused` and `connection_retained` separately. |
| Forward a local port | Windows `ssh` with `action=tunnel_create`, a pinned endpoint or trusted OpenSSH identity, `remote_host` and `remote_port` | Use the same MCP session for `tunnel_list`, `tunnel_get`, `tunnel_check` and `tunnel_close`. Bind is loopback only. Verify the application independently. |
| Transfer or compare [files and directory trees](native-sftp.md) | `sftp` with `target` or `profile`, remote `path`, absolute `local_path` and `action` | Use `recursive=true` for directories on either backend. Windows native and OpenSSH stream up to 1 GiB per file or tree. Upload and download require `allow_write=true` and a new destination. |
| Inspect a remote file or send inline bytes | `sftp` with `target` or `profile` and remote `path` | Both backends support `stat`, hex `read` and exclusive `write` with `data_hex` and `allow_write=true`. |
| Make an HTTP request | `http`: `url` | Windows only. No automatic redirects/cookies/auth; transport success and HTTP status differ. |
| Exchange TCP/Telnet/MQTT data | `network`: literal IP `host`, `port` | Windows only. Explicit send permission; no application-delivery claim or TLS fallback. |
| Inspect or use a serial port | `serial`: default `{}` lists ports; other actions need `port` | Windows only. Sending and line configuration are separate opt-ins. |
| Use Bluetooth phone services | `phone`: `action` | Windows only. Device actions require a discovered address; mutating actions preview by default. |
| Filter, project, count or group JSON, JSONL or CSV records | `data_query`: `format` and exactly one `path` or `text` | Native read-only parsing. Field selectors are RFC6901 pointers. Counts describe the examined prefix until `scan_complete=true`. |
| Recursively discover filenames with optional glob filters | `find_files`: absolute ripgrep `program`, absolute `cwd`, absolute `roots` | Uses literal `rg --no-config --files --null`. Ordinary ignore rules apply. Sorted pages require a complete scan; offsets are not snapshots. |
| Read one path's metadata | `stat`: absolute `path`, optional `timeout_ms` | Reports file/directory/link/other, size availability, flags, timestamps and precision. Missing paths retain normalized context. |
| Resolve an executable before launch | `find_program`: bare `name`, optional absolute `candidates` or PATH | Discovery only. Results are absolute, unique and bounded; inspect `scan_complete`, `truncated` and `stop_reason`. |
| Compute a binary SHA-256 | `hash_file`: absolute `path` | Exact bytes, without text decoding. Regular files only; source links/reparse points are rejected. |
| Copy a file to a new destination | `copy_file`: absolute `source`, `destination` | No overwrite; existing destination parent required. Inspect publication, cleanup and metadata flags. |
| Relocate a file within one filesystem | `move_file`: absolute `source`, `destination` | Atomic rename without replacement. No cross-filesystem copy/delete fallback; inspect `source_removed`. |
| Read several known text files | `read_files`: 1–32 `files` items, each with `path` and optional `name` | Ordered fresh disk reads with per-item encoding and line/tail/raw modes. A supplied `name` is copied to the corresponding result. Preserve `partial` and `not_run`; not an atomic multi-file snapshot. |
| Read files, metadata, Git status and search results together | `batch_read` with `operations` | 1–16 fixed readers. Each entry carries `operation`, `arguments` and an optional `name`. See [combined reads](combined-reads.md). |
| List ZIP entries or read a managed PE manifest | `read_metadata` with `path` and `format` | Reads up to 64 MiB, with no code loading or archive extraction. See [file metadata](file-metadata.md). |
| Create a directory | `create_directory`: absolute `path` | `parents` and `exist_ok` default false. Inspect `created` and `directories_created`; parents already created remain after a later failure. |
| Create a new text file | `create_file`: absolute `path`, string `content` | Parent must exist; no overwrite. Use `content` for the body. `encoding` defaults to `utf-8`; `auto` is not supported. |
| Capture a Windows desktop, region or window | `screenshot`: `path` and the selected target's fields | Saves a new PNG. Linux returns `not_supported`. `content_verified=false` requires visual inspection. |
| Capture a remote VNC desktop | `vnc_screenshot`: IP `host`, new PNG `path` | Port defaults to 5900; no password first, then saved current-user credential or masked dialog if required. Check image and credential outcomes separately. Windows only. |

Use `list_directory` for immediate children, `read_file` for one decoded text
read, and `search_text` for matches within files. Keep program paths, arguments,
working directories and file paths in their separate typed fields. A missing
PowerShell expression feature is not a reason to bypass a supported native
operation. Git, ripgrep and compilers remain explicit external executables.

Detailed contracts: [data queries](data-query.md), [file metadata](file-stat.md),
[program discovery](program-discovery.md), [file discovery](file-discovery.md),
[regular-file operations](file-operations.md), [batch reads](batch-read.md), and
[Windows screenshots](native-screenshot.md), and [VNC screenshots](native-vnc.md).

## Parameter and result rules

Use the exact input names from `tools/list`. `create_file` takes `content`, even
though reading tools return `text`. Omit unused fields; JSON `null` is not an
omitted string, boolean or read mode. `read_file` and `read_files` default to
`encoding: "auto"`; new-file creation defaults to `utf-8`. Use the enum spelling
`utf-8`, not `utf8`.

For reads choose `start_line`/`line_count`, `tail_lines`, or `raw:true`.
`workspace_read` alone also supports byte `offset`/`limit`; do not mix byte
fields with line/tail/raw/max_bytes fields. Line numbers start at 1 and byte
offsets at 0. Keep the current `memory_sha256` after each applied edit or
conversion; `expected_sha256` must match that current memory revision.

The document workflow is `workspace_open` → read/search/status → edit/convert
→ `workspace_commit` → `workspace_close`, all in the same MCP session.
`dry_run:false` on edit/convert does not save a file. Commit before a compiler
or Git reads disk. Close without `discard:true` after a successful commit.

Check the [SSH backend](native-ssh.md) in the connected schema. A named
profile supplies all connection fields. Use explicit `backend=openssh` for a
bare IP with the system agent. Check the selected backend and reason. A
native `proxy=auto` decision affects only the first TCP connection. Native
loopback stays direct. For 0.10.0 script execution with existing
OpenSSH identities select `backend=openssh`, `action=execute` and a trusted host
alias or address. Omit the port and user to inherit configuration. An uncertain
remote outcome, including client exit 255, requires independent readback.

For native SSH, choose one credential alias, unencrypted key file or agent
identity per endpoint. Verify host keys using a trusted pin or known_hosts.
Windows `tool_info.native_ssh_crypto` identifies the build. The `hybrid`
variant handles Ed25519 server keys and unencrypted OpenSSH Ed25519 keys.
Use a default named profile for GateShell. Generic interactive menus use
explicit prompts and a selection template. A probe alone never grants trust.

To [reuse a connection](native-ssh.md#reuse-a-verified-connection), first
check that the connected tool advertises `reuse_ms`. Supply it on each
eligible call outside the profile. The server reloads the identity and
trust settings and opens a fresh channel. Unconfirmed dispatch stays
`unknown` even if local cleanup succeeds.

Native handshake failures include `libssh2_message`,
`libssh2_negotiation`, and, when applicable, the CNG API name and status.
The result never includes authentication secrets or raw cryptographic
packet material.

For SFTP path transfers, check that the connected `sftp` schema includes
`local_path` and the intended action. Older versions expose only inline
operations. Omit `data_hex`, `offset` and `read_bytes` when transferring or
comparing paths. Transfers include readback verification. Check for
`status=completed` and `matches=true`. For a mismatch, inspect `difference`
and `difference_path`. See [examples and limits](native-sftp.md).

For `phone`, only adapters/devices/discover/connection_status omit a device
address; discovery requires at least 2000 ms. sms_read/read_code/wait_sms use
the prior sms_list snapshot SHA and identical paging settings.

For `serial`, explicit baud/data/parity/stop fields require `configure:true`;
nonempty transmit bytes also require `allow_send:true`. For `network`,
TCP/Telnet use connect/exchange, MQTT uses connect/publish, and idle_timeout_ms
must not exceed timeout_ms. A successful send does not prove device or remote
application acceptance. Reconcile unknown outcomes before any mutation retry.

For `screenshot`, list_windows accepts only its action and listing limits;
omit capture fields. Region capture needs all x/y/width/height fields. A window
handle is a decimal or `0x` string from list_windows, not a numeric JSON value.
Successful PNG creation still requires visual inspection.

For `vnc_screenshot`, omit `port` for 5900. An absent/empty password tries None
when offered. If authentication is required, a saved credential or a masked
native dialog supplies it; `prompt_for_password:false` returns
`credential_required` so the agent can ask the user. A supplied `password`
is saved only after authentication succeeds and is never echoed by the tool.

All 42 tool descriptions and every named property, including array objects
and SSH/SFTP endpoint definitions, are checked through the real MCP tool list.
The test also checks that required names exist in their property definitions.
Behavioral tests remain responsible for defaults, conflicts, encoding and
mutation boundaries; description coverage alone does not prove hardware or
remote-service acceptance.

## Minimal argument examples

These are MCP tool **arguments**, without a CLI `operation` envelope. Replace
the example absolute paths and executable paths with actual ones before use.

Create a UTF-8 text file with its required `content` field:

```json
{"path":"D:\\project\\new.txt","content":"中文\r\n","encoding":"utf-8"}
```

`read_file` returns `text`, but `create_file` takes `content`. If a create request
uses `text` instead, the validation error names the missing `content` and gives
the rename instruction. Correct that field; changing an already-valid encoding
does not fix a missing body. These diagnostics are development changes until
the runtime is published, installed and a fresh MCP connection loads it.

Count matching CSV rows without creating a fixture file:

```json
{
  "format": "csv",
  "text": "state,id\nfailed,001\nok,002\nfailed,003\n",
  "operation": "count",
  "where": {"field": "/state", "equals": "failed"}
}
```

Discover C source names with the installed ripgrep executable:

```json
{
  "program": "C:/Tools/ripgrep/rg.exe",
  "cwd": "C:/repo",
  "roots": ["C:/repo/src"],
  "globs": ["*.c", "!**/generated/**"],
  "offset": 0,
  "limit": 200
}
```

Read metadata without changing the path:

```json
{"path":"C:/repo/src/main.c","timeout_ms":5000}
```

Resolve one explicit executable candidate before passing it to `execute_program`:

```json
{
  "name": "cdx",
  "candidates": ["C:/tools/cordonix/cdx.exe"],
  "search_path": false
}
```

Hash a regular file:

```json
{"path":"C:/artifacts/app.zip"}
```

Copy and move are writes. Use new destinations in a caller-owned scratch
directory for validation, and preserve the original source when choosing
which operation to run:

```json
{"source":"C:/artifacts/app.zip","destination":"C:/scratch/app-copy.zip"}
```

```json
{"source":"C:/scratch/app-copy.zip","destination":"C:/scratch/app-moved.zip"}
```

Read two known files, retaining independent results:

```json
{
  "files": [
    {"path":"C:/repo/README.md","start_line":1,"line_count":40},
    {"path":"C:/repo/HANDOFF.md","tail_lines":30}
  ]
}
```

Create a new directory, or explicitly accept an existing one:

```json
{"path":"C:/scratch/cordonix-check","parents":true,"exist_ok":true}
```

Capture the current foreground window on Windows to a new PNG:

```json
{"target":"active_window","path":"C:/scratch/cordonix-check/window.png"}
```

For a selected window, first call `screenshot` with
`{"action":"list_windows","max_entries":50}`, then pass the returned
`window_handle` as a string. Refresh handles after an application restart.
Capture success certifies a PNG write, not correct visual content.

On POSIX, use absolute native paths, such as `/usr/bin/rg` and
`/home/user/repo`. Screenshot device support remains Windows-specific.

## Client tool filters

Codex's official [configuration schema](https://github.com/openai/codex/blob/main/codex-rs/core/config.schema.json)
defines `mcp_servers` using `RawMcpServerConfig`, which includes the
`enabled_tools` and `disabled_tools` string arrays. Its plugin MCP overlay
schema explicitly describes an allow-list and a deny-list. Review existing
client filters when a connected server advertises a tool that the agent cannot
invoke. Add intended new names to an existing allow-list and retain deliberate
exclusions. Do not replace an established list with just the new tools.

Older copies of `examples/codex-config.toml` contained a fixed allow-list of
older tools. Reusing that list hides new capabilities. If no allow-list is
intended, omit `enabled_tools`; otherwise extend the existing list with every
required new name. Review `disabled_tools` as well.

For an intentionally restricted Cordonix connection, the following optional
line can go inside its existing `[mcp_servers.cordonix]` table:

```toml
enabled_tools = ['tool_info', 'read_file', 'read_files', 'list_directory', 'create_directory', 'screenshot', 'data_query', 'find_files', 'stat', 'find_program', 'hash_file', 'copy_file', 'move_file']
```

This example restricts the connection to the listed tools. Omit it when no
allow-list is intended. Audit any existing `disabled_tools` independently;
configuration edits still require verification in a fresh client connection.
These are client configuration fields, not arguments accepted by Cordonix.

The configuration field names were checked against the official schema on
November 6, 2026. A particular client's restart controls, automatic schema
refresh and filter support still depend on its installed version. Consult its
[official MCP documentation](https://developers.openai.com/codex/mcp/)
and verify the observed result in a fresh connection.

## Fresh-client smoke check

1. After installation, start a new MCP connection using the stable entry from
   the [installation guide](install-update.md). Record the installation version
   separately from the connected `tool_info` result. Opening a chat can reuse
   a process, so a new chat alone is not a version check.
2. Compare the server's advertised names with `tools/list` and the client's
   visible names. Check the top-level descriptions for batch limits even when
   a client simplifies nested schemas. Record any filtering separately from
   platform support.
3. With `full` or `local-code`, run the inline CSV `data_query` above. Require `count:2` and
   `scan_complete:true`. Record the returned status and scan fields; a partial
   scan does not prove a total count.
4. For file workflows, run `find_files` against a small known fixture and hash
   one known regular file. Require `scan_complete:true` before consuming a
   discovery page. Compare a known digest when validating hashing behavior.
   Read two known files with `read_files` and inspect every per-item result.
5. When writes are part of the authorized check, create a caller-owned scratch
   directory, copy one regular fixture there, verify its complete digest, then
   move that copy to another new path. Check `written_to_disk`,
   `source_removed`, `cleanup_complete` and copy metadata flags. Unsupported
   filesystem atomic operations are explicit boundaries, not reasons to use a
   replacing or copy/delete fallback. Screenshot checks on Windows also need
   inspection of the saved PNG.

Keep a compact receipt containing client identity, selected installation,
connected version/platform, required tool names and schema fields, smoke-check
results, and `PASS`/`FAIL`/`UNKNOWN`/`NOT_RUN` for each gate. A one-shot
`cdx --request` result can supplement that receipt but cannot certify that the
current Codex connection loaded the tool.

After a lost response to a mutation, inspect its effects before retrying.
`copy_file` can publish a destination and then report incomplete temporary-name
cleanup; `move_file` can already have removed its source. A transport timeout
does not prove either operation failed.

## git_snapshot

`git_snapshot` is a read-only repository snapshot for parallel-work protection
and delivery readback. It carries the raw `git_status` result, reads HEAD
directly with `git rev-parse`, and can include local/remote ref comparison, an
optional expected SHA, and associated worktrees. Git status semantics remain
owned by Git.

```json
{
  "program": "C:/Program Files/Git/cmd/git.exe",
  "cwd": "D:/GitHub/Cordonix",
  "remote": "origin",
  "ref": "refs/heads/main",
  "expected_sha": "<40-or-64-hex-sha>",
  "include_worktrees": true,
  "untracked": "all",
  "max_entries": 200,
  "timeout_ms": 30000,
  "output_limit_bytes": 262144
}
```

`remote` requires `ref`. The remote comparison uses `git ls-remote` and does
not update local refs. Inspect the raw `git_status`, `head_status`, `worktrees_status`,
`local_ref_status`, `remote_ref_status`, `sha_equal`, `expected_match`,
`cleanup_complete`, and truncation fields before using the snapshot as proof.
The tool never commits, pushes, cleans, resets, checks out, or retries a Git
write.
