# Cordonix 0.11.5

The release adds the read-only `git_snapshot` tool for parallel-work protection
and delivery readback. It returns Git status, current HEAD, optional local and
remote ref SHA comparison, expected-SHA comparison and associated worktrees.
It never commits, pushes, cleans, resets or checks out files.

Single-program execution and native SSH now accept up to 8 MiB of combined
captured output. Large builds should use summary mode with a new capture path.
Ordered execution batches and inline SFTP reads retain their smaller budgets.

Windows native SSH now supports [numbered USM GateShell logins](native-ssh.md#usm-gateshell-with-the-existing-dpapi-vault).
Use a trusted profile and `require_root=true`. Cordonix reads the existing
CurrentUser DPAPI vault, verifies the menu selection and checks the UID
before dispatch. Login prompts stay out of the command output. Check
`remote_outcome` and `exit_code` before repeating an operation.

The Windows release combines WinCNG with static OpenSSL for Ed25519 host
verification and unencrypted OpenSSH Ed25519 key files. Native SSH also
accepts a selected local agent identity and existing known_hosts records.
Verify `native_ssh_crypto=hybrid` in the connected Windows `tool_info`.
The Windows CLI accepts one operation on stdin with `cdx.exe --request -`.

[Named profiles and backend selection](native-ssh.md) are available on
Windows and Linux. Windows MCP adds optional native connection reuse and
loopback forwarding. [OpenSSH SFTP](native-sftp.md) supports streaming
and recursive transfers up to 1 GiB. Linux uses system OpenSSH.

After [updating](install-update.md), check the version and the actual
`ssh` and `sftp` schemas on a fresh MCP connection.

## Cordonix 0.10.0

Select [system OpenSSH](native-ssh.md) with `backend=openssh` and
`action=execute` to reuse a trusted host alias, Ed25519 identity or SSH
agent on Windows or Linux. The system client must already be installed.
Omit the user or port to inherit the corresponding OpenSSH settings.
The client requires strict host verification and runs without prompts.
Check the connected `ssh` schema after updating and reconnect older sessions.

The default Windows backend still supports native probes, pinned SSH
connections, jump and interactive routes. It now reports host key types and
authentication separately, and waits for socket readiness during long output.
When OpenSSH returns 255, inspect the client diagnostics and independently
check the remote state before retrying. Neither backend creates persistent
port forwards. SFTP remains on the Windows native backend.

## Cordonix 0.9.1

The Windows [SFTP tool](native-sftp.md) now accepts an absolute `local_path`
and a remote `path`. Use `upload` or `download` with `allow_write=true` and a
new destination. Set `recursive=true` for a directory, including empty folders.
The client verifies copied files byte for byte. Use `compare` for a read-only
check and inspect `difference_path` and `difference` if the two sides differ.

The inline actions remain available. Each side can contain up to 256 MiB
and 4,096 entries across at most 32 levels. SFTP requires the Windows
`full` profile. See the [installation guide](install-update.md), then open
a new MCP connection and check for `local_path` in the `sftp` schema.

## Cordonix 0.8.0

Agents can now query several kinds of local information in one call and
check Git output before starting dependent steps.

- [Combined reads](combined-reads.md) support up to 16 independent operations with per-item results.
- [File metadata](file-metadata.md) lists ZIP32 entries and reads .NET assembly names and versions from files up to 64 MiB without extracting or loading code.
- [Git assertions and automatic output budgets](execution-assertions.md) let a batch check one exact output line and divide unassigned capture space. A failed check skips later commands. Earlier steps remain in effect.
- [Mixed line endings](single-document-edit-batches.md) can be preserved explicitly with `preserve_mixed_eol:true`. Existing callers retain the strict default.
- MCP `tool_info` reports the active profile and advertised tool names. Compare these with the client-visible list after reconnecting. The current development profiles offer 42 tools in `full`, 34 in `local-code` and 33 in `codex`. The new read-only `git_snapshot` tool combines Git status, ref readback and associated worktrees.

Use the [installation guide](install-update.md) to upgrade. Check the
[archive attestations](release-signing.md) and open a fresh MCP connection
before relying on new fields.

## Cordonix 0.6.0

Cordonix 0.6.0 delivers ordered single-document edit batches, explicit MCP tool
profiles, compact execution results with original-output readback, and two-phase
daily startup updates. The default surface remains 35 tools; `local-code`
advertises 27 using the same retained schemas.

`workspace_edit` accepts either the existing `old`/`new` form or 1..32 `edits`.
Each edit sees the previous temporary result. A stale SHA, wrong match count,
encoding/EOL error, cancellation or shared deadline failure leaves pre-call
memory unchanged. The default preview includes a candidate SHA and a deterministic
changed span capped at 8192 UTF-8 bytes per side with explicit truncation. Applying
a batch changes memory; `workspace_commit` still checks and writes one disk file.
See [the contract and examples](single-document-edit-batches.md).

`--mcp --tool-profile local-code` narrows discovery. `execute_program` can opt
into `result_mode:summary` with a new `capture_log_path`; status, raw-output hashes,
bounded tails and original-log access remain visible. Log publication failure
returns captured full output without replaying the program. The fixed-corpus
harness measures bytes and calls; token usage, provider cost and real agent task
success remain unmeasured. See [usage guidance](mcp-tool-guide.md).

The first launch each local day downloads a verified update into a pending area;
the next stable-launch invocation installs it before starting the new runtime.
Installer fixes preserve the verified archive hash and concurrent log ownership,
bound the Windows apply process, and retain old-version/cleanup receipts. Offline
pending installation and tampered archives have behavioral fixtures. Existing
installations need one launcher migration. Existing MCP connections retain their
running version until reconnection; [installation](install-update.md), hosted CI,
public artifact verification and client adoption remain separate evidence.

## Previous release: 0.5.0

Cordonix 0.5.0 fixes valid directory listings failing when another MCP tool is running, and adds native Windows VNC screenshots. The MCP surface now contains 35 tools. Existing tool argument contracts remain compatible.

## Overlapping MCP requests

A client can submit a batch read, a directory listing and a version query together. In 0.4.1, the first asynchronous call occupies the worker and the others can fail with `-32001: An operation is running`. In 0.5.0, overlapping tool calls wait in a FIFO and execute once in receive order.

- The pending queue is limited to 16 requests, 8 MiB of parsed source/node storage and 30 minutes of waiting per request.
- Queued requests support cancellation before execution. Queue-full, queue-timeout and session-close errors explicitly report `request_started:false`.
- Ping and cancellation remain responsive. Closing a session cancels pending work and cleans up the active operation through the existing ownership model.
- The scheduler retains tool validation, asynchronous dispatch, phone sessions, exact request IDs and existing result/error envelopes. External mutations are never replayed automatically.

Real MCP tests cover a populated directory listing and an asynchronous batch read behind an occupied worker, FIFO ordering, queue bounds, cancellation before file creation and EOF cleanup. See [request scheduling](mcp-request-scheduling.md).

## Native Windows VNC screenshots

`vnc_screenshot` accepts a literal remote IPv4/IPv6 address, optional port (default 5900) and a new PNG output path. Windows supports RFB 3.3/3.7/3.8, None/classic VNC authentication and complete Raw framebuffer capture.

When authentication is required, the client can reuse a current-user Windows credential or show a masked password dialog. Supplied or prompted passwords are saved only after successful authentication; failed authentication does not replace a saved credential. The tool sends a shared framebuffer request without keyboard, pointer or clipboard writes.

PNG publication preserves no-overwrite behavior and exposes image/cleanup outcomes. The implementation reuses existing PNG, proxy and process ownership code without a new third-party dependency. Linux returns `not_supported`. Classic VNC uses its first-eight-Latin-1-character password convention; TLS/VeNCrypt authentication is outside this release. See [the VNC contract](native-vnc.md).

## Upgrade and verification

Use the stable installer described in [Install and update](install-update.md). Existing 0.4.1 processes retain their old scheduler until their client establishes a fresh connection. Installation, a newly started MCP process and adoption by an already-open chat are separate observations.

Windows x64 ZIP and Linux x64 tar.gz packages include these release notes, the scheduling and VNC contracts, checksums, manifests, SPDX inventories and packaging provenance. Detached `.sigstore.json` bundles identify the exact source tag and workflow for each archive; verification is described in [release signing](release-signing.md). This is artifact provenance, not Windows Authenticode or SmartScreen reputation.

Windows/Linux tagged builds must pass their native, real MCP, package, reproducibility and installer gates before publication. Local validation and the final hosted/public/installation results are recorded separately in [HANDOFF.md](../HANDOFF.md).
