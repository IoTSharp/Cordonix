# Handoff

## Git status passthrough and GitHub CLI network classification

The current source keeps `git_status` as a read-only entry point but returns Git's raw status output, exact Base64 bytes and process result. Cordonix no longer derives branch, rename, untracked or worktree meaning from that stream. `git_snapshot` reads HEAD directly with `git rev-parse` and carries the raw status result.

`execute_program` identifies `gh` commands, defaults `HTTP_PROXY` and `HTTPS_PROXY` to `http://127.0.0.1:7890` only when the caller and parent process have no proxy configured, and preserves explicit proxy settings. Failed GitHub CLI calls classify network failures separately from authentication failures so connectivity cannot trigger repeated login guidance.

## Cross-session experience extraction and git_snapshot

The development source now contains `git_snapshot`, a read-only Git evidence
tool for branch/HEAD state, optional local and remote ref comparison, expected
SHA checks and associated worktrees. It uses the caller's absolute Git
executable with literal arguments and never commits, pushes, cleans, resets or
checks out files.

The cross-project analysis and four extracted Codex skills are documented in
[`docs/experience-extraction-2026-12.zh-CN.md`](docs/experience-extraction-2026-12.zh-CN.md).
The final Windows `eng\\test.cmd` run after the tool-count and NUL-record fixes
returned exit 0. The adapter gate passed 28/28, tool profiles 89/89, MCP stdio
377/377, and edit-batch full 45 checks. A rebuilt CLI directly returned current
HEAD, worktrees, and `HEAD` local ref SHA through `git_snapshot`.

This slice has not run the Linux gate, sanitizers, packaging, publication,
remote CI, installed-client adoption, or a fresh connected MCP runtime. The
current open Cordonix connection still reports its previously loaded runtime.

## SFTP large streamed transfers

The current source raises the SFTP path-transfer limit to 1 GiB per file or
tree on both Windows native and OpenSSH backends. This directly covers the
805,217,792-byte field image that previously stopped in local validation with
`OpenSSH path transfers are limited to 64 MiB`, before any remote connection
or write. Transfers still use bounded blocks, exclusive creation, readback
verification, cancellation and no-replay handling. The rebuilt dedicated
OpenSSH loopback acceptance passed 43/43 path checks, including the
67,108,867-byte individual transfer, 1 GiB+1 refusal boundary, recursive-tree
checks and cancellation cleanup. The full `eng\test.cmd` rerun was later
blocked by unrelated parallel `git_snapshot` link changes.

## Verbose build and SSH output

The source tree raises the single-program and native SSH combined capture
ceiling to 8 MiB. Ordered execution batches remain capped at 256 KiB in total,
and inline SFTP reads remain capped at 256 KiB. For a verbose build, use
summary mode, a new capture path and an explicit output limit that fits the
expected log. Check output truncation, capture status and the child exit result
independently.

## SSH in 0.11.0

Use [GateShell](docs/native-ssh.md#usm-gateshell-with-the-existing-dpapi-vault) for
numbered menu login with the Windows DPAPI vault. Check the server's live
route enum before using MCP. With the matching local binary, pass one
operation on stdin to `--request -`. Always inspect the JSON response.
Run the Windows SSH driver described in the SSH guide with
`CDX_GATE_FIXTURE=1` for the isolated DPAPI test, or
`CDX_IDENTITY_FIXTURE=1` for private key, known_hosts and named-pipe agent
coverage. Each run uses an ephemeral localhost server.
Add `CDX_ED_AGENT=1` to test an Ed25519 agent against an RSA host.
For Ed25519 server keys and private files, set `CDX_ED_FIXTURE=1` with
`CDX_IDENTITY_FIXTURE=1` and use the hybrid build. Verify
`native_ssh_crypto=hybrid` in Windows `tool_info`. The release keeps
WinCNG for the existing algorithms and links OpenSSL statically for
Ed25519. A single authorized read-only field check confirmed menu selection,
host trust, a root UID and a complete command receipt on the development build.

The current build also provides `action=diagnose` and `action=bootstrap_key`. Use `diagnose` before changing a route. Use `bootstrap_key` for a one-time protected-credential migration to a public key. It opens a second connection with the private key and returns `key_installed` and `key_auth_verified` separately. Treat a partial result as evidence to reconcile before any repeat.

The current build also provides Windows `action=xshell_scan` and `action=xshell_connect` through the existing `ssh` tool. The scan returns up to 10,000 bounded session metadata rows and password storage status. The connect action reads a selected session natively, uses compatible saved password or key material, and performs a Cordonix SSH login. Xshell is not started. Cordonix clears password memory after use, and the operation requires an independent host-key pin or known_hosts file. Existing SSH, SFTP, profile and trust routes remain available.\n\nFor Windows [interactive SSH](docs/native-ssh.md#select-an-asset-through-an-interactive-bastion),
inspect `stage` and `error_kind` alongside `remote_outcome`. The Windows
stdio suite exercises terminal replies, including SSO refusal and partial
completion lines. Use the SSH loopback suite for the actual PTY exchange.
A site-specific helper that owns a separate vault still owns its login
and receipt handling. Verify its remote exit independently of its local
process status and keep login transcripts out of captured output.

Check the connected full-profile schemas for `backend=auto`, `profile` and
the five `tunnel_*` actions. The installed 0.10.0 connection inspected during
development lacks those additions. Use [SSH selection](docs/native-ssh.md)
and [SFTP verification](docs/native-sftp.md) for the new source build.
Profiles are read-only, credentials remain external, and automatic selection
makes one decision before any connection. OpenSSH SFTP reports the final
protocol reply and client exit code independently.

The Windows loopback C11 driver exercises native and OpenSSH identities.
It checks two simultaneous binary TCP streams per backend, active close,
strict host trust and lease expiry. The session owns four listeners. Native
multiplexes up to eight clients per listener. OpenSSH runs as a foreground
child in a Job Object. The Windows IP Helper API checks listener ownership.
Verify application traffic separately from `tunnel_check`.

Windows MCP can retain one verified native transport across requests.
Pass `reuse_ms` (1000–300000) on each `ssh` execute or `sftp` call.
The session reloads the profile and identity and checks the route, proxy
policy, host keys and users on both hops. Only a direct first TCP hop
qualifies. Each request gets a fresh channel. Check `connection_reused`,
`connection_retained` and `remote_outcome`. See [reuse rules](docs/native-ssh.md#reuse-a-verified-connection).
A fresh local `build/bin/cdx.exe --mcp` advertised 41 tools with
`reuse_ms` on both tools. The connected 0.10.0 lacks that option.

Run the SFTP driver with `--openssh` for the system client and without it
for native transfers. OpenSSH streams up to 1 GiB per file or tree with
one 32 KiB block per request. The driver verifies 12,582,915 bytes, including
a recursive transfer, refusal to overwrite, a changed last byte in the
second pass, cancellation after a block, cleanup and rejection at 1 GiB + 1.
Peak per-process memory in the Windows job around the three successful
file operations was 3,891,200 bytes before and after on the regular build
and 76,668,928 to 79,482,880 bytes on ASan. These are local observations.
The compile-time 300 KiB bound covers the stream structure only.

The intermittent native libssh2 -8 was reproduced and fixed. WinCNG
returned a fixed-width ECDH secret and the C11 bignum retained leading-zero
bytes in its length. The bit count already ignored those bytes. SSH mpint K
could therefore carry an incorrect length, which changed the client exchange
hash and caused STATUS_INVALID_SIGNATURE while verifying the RSA
rsa-sha2-512 host signature. src/cdx-core/ssh_wincng.c now normalizes the
secret width before libssh2 constructs the exchange hash. The vendored
libssh2 source remains unchanged.

### Local Windows results

- `eng/test.cmd` passed with 370/370 MCP checks. The separate
  `tests/protocol/tool_profile_stdio.py` gate passed 13/13.
- Regular and ASan clients passed the standard loopback suites. Counts
  were 28 native SSH, 39 SSH driver, 43 OpenSSH SFTP, 30 native SFTP path,
  11 native inline and 6 proxy checks. The peer observed one authentication
  with channels 0 and 1. The disconnect fixture executed its append once,
  returned an unknown outcome and left no reusable connection.
- MSVC static analysis passed on nine SSH, SFTP and schema sources. Broader
  analysis flagged unchanged execution cleanup in `operations.c` (C6001)
  and CLI input handling in `run_file.h` (C6011).
- Linux gates, installed-client adoption and business servers remain
  unverified. Keep the normal Windows gate separate from the optional
  loopback clients and handshake sample.
- The fixed regular build completed 512 independent native handshake probes
  with 512/512 success. The Paramiko fixture recorded the same exchange hash
  as the client on every probe. The corrected driver also bounds failed
  handshake fixture lifetime and listener capacity for this stress run.
- The final ASan client passed 39/39 SSH driver checks, 30/30 native SFTP
  path checks and 43/43 OpenSSH SFTP path checks after the ECDH fix. Its
  successful OpenSSH file-operation memory check grew from 77,303,808 to
  80,121,856 bytes.

### Next SSH development work

1. Validate the fixed OpenSSH streaming and native handshake behavior on an
   authorized Linux runner. Linux gates and installed-client adoption remain
   unverified. Further
   candidates include profile health checks, connection diagnostics,
   incremental sync and Linux tunnel ownership.

## SSH client choice (0.10.0)

Check `tools/list` on a fresh full-profile connection. For an existing OpenSSH
identity use `backend=openssh`, `action=execute` and a trusted alias. Keep native
probes, pinned endpoints and SFTP on the default backend. No authentication
failure triggers a second client. See the [SSH guide](docs/native-ssh.md) for
the Windows Ed25519 loopback gate and how to interpret an ambiguous exit.
Source, installed build and field acceptance require separate verification.

## WinGet review for 0.9.1

Use [the WinGet guide](docs/winget.md) to regenerate the three manifests for
[PR #513132](https://github.com/microsoft/winget-pkgs/pull/513132). The
templates use schema 1.28.0 and link the [privacy policy](https://github.com/IoTSharp/Cordonix/blob/main/PRIVACY.md).
The upstream package directory determines the proposed PR title. A release
tag alone does not establish WinGet catalog availability.

## Windows SFTP file and directory transfers (0.9.1)

The [SFTP contract](docs/native-sftp.md) adds three actions to the existing
`full` profile tool. Check a fresh connection's `tools/list` for `local_path`,
`recursive` and the `upload`, `download` and `compare` actions. The earlier
0.8.0 schema advertises only `stat`, `read` and `write`.

Use a new destination for either transfer direction. A successful transfer
includes a content check. On interruption, inspect both paths with read-only
`compare` before deciding how to handle any partial destination. Local loopback
checks, installed-client adoption and deployed-server acceptance are separate.

Windows `eng\test.cmd` passed on an isolated rerun. A prior concurrent run
failed one existing `verify_encoding` EOF cancellation check. A fresh
`build\bin\cdx.exe --mcp` advertised the six SFTP actions on the 41-tool
full profile. The [loopback checks](docs/native-sftp.md#run-the-windows-loopback-checks)
passed 28/28 path checks and 11/11 inline checks on regular and MSVC ASan
clients. Ubuntu `sh eng/test-linux.sh` passed with the native ripgrep checks
skipped. SFTP still returns `not_supported` on Linux.

## Local query and edit support (0.8.0)

The current build adds `batch_read` and `read_metadata` to every profile
(41/33/32), plus three optional arguments on existing tools.
Use `workspace_edit.preserve_mixed_eol` only on a file that already mixes
LF and CRLF. Use `expect_stdout_line` on Git steps and `auto_output_budget`
on the batch. The installed 0.7.6 launcher continues to use the earlier contract.

Local verification on 2026-12-20 used `0.7.6-dev.readers` built from
`5e4837d` plus the working changes. Windows `eng\test.cmd` and WSL Ubuntu
`sh eng/test-linux.sh` passed 322 MCP checks each. Windows passed all 26
adapter checks. Ubuntu ran 17 Git checks and skipped native rg because it was
absent. Windows also passed the 13 profile and 12 execution projection checks.
Fresh development sessions returned every advertised name in the matching
profile. A live read-only batch covered all 13 supported readers. The real
SonnetDB.Core 5.3.0 nupkg and its 19,746,304-byte DLL exercised both metadata
formats. This evidence covers local builds. Recheck packaged and connected
clients separately after publication.

## Agent tool discovery (development)

Both MCP entry points use the same tool registry and initialization guidance.
The initial discovery build used the 39/31/30 profile memberships.
The [fresh-client check](docs/mcp-tool-guide.md#fresh-client-smoke-check)
compares server names and client visibility. Use `full` to advertise every
tool. Standalone requests and pre-change clients may lack the new fields.

Local validation on 2026-12-20 used `0.7.6-dev.discovery`. Windows
`eng\build.cmd` and `eng\test.cmd` passed, including 287 real MCP checks.
The new executable returned 39, 31 and 30 unique names matching the three
corresponding tool lists. WSL Ubuntu `sh eng/test-linux.sh` passed with
native ripgrep checks skipped because rg was absent. A separate Windows
connection through the installed 0.7.6 launcher advertised 39 tools with
`full` and completed the CSV count. Existing Codex connections still showed
30 tools. The development changes have no published release yet.

## v0.7.6 execution result projection (2026-12-20, Asia/Shanghai)

Removed the presentation-only `call_summary` property from expanded
`execute_program` results and ordered batch step results. The caller
`purpose` field remains available to progress messages and result metadata.
The Windows stable-version gate passed with `CDX_VERSION=0.7.6`, including
the 281-check MCP suite, the 90-check presentation suite and the 83-check
tool-profile suite. Publication, installation and fresh-client adoption remain
open until the tagged workflow and local install readback complete.

## Codex local workflow optimization source batch (2026-12-20, Asia/Shanghai)

The source tree adds the `codex` MCP tool profile for ordinary local coding
sessions. It advertises 30 typed file, search, Git, process, execution and
diagnostic tools. `local-code` and `full` remain available, and direct tool
calls keep the complete validation set. The Windows environment wrapper now
avoids repeated Visual Studio PATH expansion, and the final test wrapper uses a
known Git path before a bounded `where.exe` fallback.

Windows `eng\build.cmd` and `eng\test.cmd` passed with `CDX_VERSION=0.7.5` and
MSVC 14.52.37025. The profile unit checks passed inside the final gate. The
Linux stdio profile fixture passed 13 checks, including the 30-member profile.
The Windows Python-to-cdx fixture was NOT_RUN because the current execution
policy blocked its direct launch. Linux and Windows package gates passed with
73 payload files and 75 SPDX files.

v0.7.5 was published from commit `b3d6abdee2c661633ca71eed5a08c7030702f35b`.
The tagged workflow [50586181438](https://github.com/IoTSharp/Cordonix/actions/runs/50586181438)
passed the Windows and Linux gates, package/SPDX/reproducibility/installation
checks, both attestations, and GitHub publication. Gitee source mirroring
passed. Its first asset upload timed out with exit 28 after a partial upload.
The credential-backed publisher reused the existing release and uploaded the
eight missing assets without replacing any existing attachment. Public
readback confirms 14 Gitee assets and target commit
`b3d6abdee2c661633ca71eed5a08c7030702f35b`. GitHub and Gitee releases are
[v0.7.5 on GitHub](https://github.com/IoTSharp/Cordonix/releases/tag/v0.7.5)
and [v0.7.5 on Gitee](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.7.5).

Fresh installed-client adoption and a provider credential readback remain
separate gates. The stable launcher initially pointed to v0.7.4 before the
post-release local installation step below.

After the release, the v0.7.4 native updater returned a bounded
`download_failed` result even when pointed at the verified v0.7.5 release
endpoint. The downloaded GitHub Windows ZIP and sidecar were independently
checked against SHA-256, the extracted executable returned `Cordonix cdx 0.7.5`,
and the version directory plus `current.json` pointer were installed locally
without replacing the old 0.7.4 directory. A fresh v0.7.5 MCP process returned
protocol `2025-06-18`, version `0.7.5` and the 30-tool `codex` profile. The
already-open MCP connection remains on 0.7.4 until it is reconnected.

Machine-level Codex changes are recorded in
`docs/codex-optimization-2026-12-20.zh-CN.md`. They include the compact
`codex` default, explicit Node paths for npx MCP servers, disabled redundant
memory/sequential-thinking/time servers, a direct `.codex` Impeccable hook, a
lower auto-compaction threshold and command-backed Sonnet.VIP authentication.
The helper is backed by Windows Credential Manager. Historical backups and
SQLite may still contain old credentials and require provider-side rotation and
retention cleanup.

## v0.7.4 publication and local adoption (2026-12-15, Asia/Shanghai)

Published from commit `666b77c299a44b44863ca563817ddfcc52572d42`. The tagged
workflow [49459669113](https://github.com/IoTSharp/Cordonix/actions/runs/49459669113)
passed the Windows and Linux C11 gates, portable package checks, SPDX checks,
reproducibility checks, native installation checks and both Sigstore attestation
steps. GitHub Release [v0.7.4](https://github.com/IoTSharp/Cordonix/releases/tag/v0.7.4)
contains the twelve named build and attestation assets. The Windows ZIP SHA-256
is `f61d99d660c3171a12ec8bc00706365b883504a559adca49103d54888a8e1b32`. The
Linux archive SHA-256 is `e613938cb5374a21450e653e1c9494e398bcd9a4af4e130f3a85f4d88171cda2`.

Gitee source mirroring passed, while its asset job timed out twice at the API
request boundary. The existing Gitee release was completed with the verified
GitHub archive and checksum files, then the missing Windows Sigstore bundle was
uploaded through the credential-backed publisher. Public readback confirmed
tag `v0.7.4`, target commit `666b77c299a44b44863ca563817ddfcc52572d42`, and
the twelve formal assets on [Gitee](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.7.4).
The two Gitee archives matched the GitHub hashes.

The native updater prepared 0.7.4 from GitHub with the stored proxy and verified
the SHA-256. The stable launcher applied it from 0.7.2, and
`C:\Users\mysti\AppData\Local\Cordonix\current.json` now points to the 0.7.4
archive. A fresh stable MCP process returned version 0.7.4, build revision
`666b77c299a44b44863ca563817ddfcc52572d42`, `build_dirty=false`, 39 tools, and
a completed two-step `execute_program` result with `count=2`, `attempted=2` and
zero `not_run` steps. Existing 0.7.2 MCP processes were left running and were
not terminated by this task.

## Release candidate 0.7.4 (2026-12-15, Asia/Shanghai)

The [v0.7.3 run](https://github.com/IoTSharp/Cordonix/actions/runs/49454303314) stopped before publication because the Linux package omitted the first-call guide. The tag remains on `280eeaa`. Both package inventories now include the guide. Batch validation checks the native program and working directory before any step runs. The CLI uses the batch outcome directly so NUL-separated output preserves a successful exit.

## Native execution reliability (2026-12-15, Asia/Shanghai)

Local development based on `6d1a030`. See [eight supported templates](docs/mcp-tool-guide.md#command-templates)
and the [C11 workflow](docs/first-call-reliability.zh-CN.md#八个命令模板).
The project implements execution features, examples and new acceptance logic
in C11. Existing platform and CI runners remain in place. No managed SDK
is required to build or run these additions.

- Both native gates passed 260/260 MCP stdio and 87/87 presentation checks.
  `eng/test.cmd` and `eng/test-linux.sh` supply an absolute Git path to the
  native first-attempt corpus. Both recorded 4/4 tasks with zero retries and
  cleaned the temporary repository. Ubuntu lacked native rg. Git adapter
  coverage there was 17/17. Physical serial hardware remains separate.
- Windows initialization hit the command-line length limit with the full inherited
  PATH. A shorter process-local PATH worked. A hidden screenshot test run failed
  two checks. The standalone suite and the complete gate passed using normal
  test-window visibility with no extra console.
- Strict output decoding now requires one encoding per stream. UTF-8 is the
  default, while CP936 and its `gbk` alias are explicit choices. The removed
  `utf-8-cp936-lines` mode is rejected. Check `process_status`, `failure_kind`
  and stream reports before considering another operation. Diagnostic readback
  validates the complete selected stream before raw-byte paging.
- Ordered `execute_program` batches validate all steps before launching the
  first child, run up to eight steps under a shared deadline, stop after the
  first failure and retain `not_run` entries for skipped steps. Windows MCP
  stdio covers 276/276 checks and presentation covers 90/90.
- `--summarize-receipts` read two previous projection receipts with 28 checks,
  88 calls, zero retries and two escaped NULs. Their first-attempt metric is
  unknown. Current GitHub, Docker and external project template fixtures check
  literal argv only. Hosted CI, packaging, installation and desktop rendering
  remain unverified for this source.

## First-call reliability and visible execution (2026-12-14, Asia/Shanghai)

Local changes on main based on `6d1a030`. The connected runtime at inspection
was 0.7.2, clean `beeca0c`. No installation or publication took place. Read the
[usage study](docs/first-call-reliability.zh-CN.md), [one-shot CLI](docs/mcp-tool-guide.md#one-shot-execution)
and [summary contract](docs/call-summaries.md) before continuing.

- `--run` accepts the same object as MCP execution and supports stdin with
  `-`. The CLI gets status and exit code directly from execution, so escaped
  output or a NUL separator cannot invalidate the receipt by reparsing it.
  Execution and read-batch errors identify the rejected request field where known.
- Windows VS 2026 used the configured MSVC 14.52.37025. `eng/test.cmd` with an
  explicit ripgrep path built the native binary and exited 0. The outer capture
  reported `encoding_error` with process status `completed`. The preserved
  59,666 bytes contained passing summaries for 219/219 real MCP checks,
  82/82 presentation checks and 11/11 diagnostic checks. Physical serial tests
  remain separate. The build wrapper recorded no active children after cleanup.
- WSL Ubuntu `eng/build-linux.sh` passed with GCC. The existing
  `tests/protocol/execution_projection.py` passed 14 groups and 44 calls on
  **each** platform, with no retries and cleanup complete. Final local receipts
  are under `build/verify-01a273f2-done/` and `build/verify-01a273f2-linux/`.
  For the same first diagnostic record, the last runs measured 226 bytes for
  the capture request and 3,865 bytes inline. These are request frames only.
- Agent guidance requests a
  visible program, purpose and outcome for each call. A prior user observation
  showed a static collapsed title. Current Desktop adoption, overall first-call
  success and model costs are unmeasured. Full Linux CI and release checks remain open.

## v0.7.2 legacy endpoint compatibility

Legacy Windows settings can use GitHub's `releases/latest` endpoint. The native installer and daily updater now accept that single-object response as well as a release array. The Windows acceptance fixture covers both response formats.

Published `v0.7.2` from `beeca0cff33f404769e14f06685f31e9e2b2dc3e`. The Windows and Linux checks, tagged package gates, GitHub publication, and Gitee source mirror passed. The Gitee upload job timed out on the Windows ZIP. The publisher supplied the missing ZIP, checksum, and Sigstore bundle from GitHub. Public readback confirmed twelve named release assets on each host. Both archives downloaded from Gitee matched the GitHub SHA-256 values, and the GitHub archives passed Sigstore verification for the tag and source commit. [Main CI](https://github.com/IoTSharp/Cordonix/actions/runs/46571032458) · [Tagged workflow](https://github.com/IoTSharp/Cordonix/actions/runs/46571526489) · [GitHub Release](https://github.com/IoTSharp/Cordonix/releases/tag/v0.7.2) · [Gitee Release](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.7.2)

The installed native updater downloaded 0.7.2 from GitHub and the stable launcher applied the pending package. The Windows ZIP SHA-256 was `9de04fbd96c50926f3f6632f5194bfd4b7a55d612bfd5aea687d220281eab26d`. A fresh Codex App Server connection through `cdx-launch.exe --launch --mcp` returned 0.7.2, the release revision and `build_dirty=false`. An already-running connection continued serving 0.7.1.

## v0.7.1 native Windows installation

The standard Windows path starts from the verified release ZIP and registers `cdx-launch.exe --launch --mcp`. The install/update contract, copyable prompt and structured workflow mapping are in [installation](docs/install-update.md), [prompt](examples/cordonix-install-update-prompt.md), and [migration](docs/shell-free-workflows.md). The Windows loopback acceptance calls native binaries with a System32-only child PATH and checks read-only discovery, mirror fallback, SHA-256 rejection, installation, the two update phases, MCP stdout and opt-out. Existing Windows packaging and compatibility gates remain part of release CI.

## v0.6.3 release and local adoption (2026-12-01, Asia/Shanghai)

Published `v0.6.3` from `e68e587e5de09199a8f43d64c25e3b6709bb09ad`. The main and tag CI runs passed. The tagged release completed the Windows and Linux package gates, GitHub publication and Gitee source mirroring. The Gitee asset job failed after publishing nine assets. The publisher added the Windows ZIP, checksum and Sigstore bundle from the original GitHub release. The archive passed SHA-256 and GitHub attestation verification against the tag and source commit. Public readback confirmed matching sets of 12 assets. [Tagged workflow](https://github.com/IoTSharp/Cordonix/actions/runs/46561148514) · [GitHub Release](https://github.com/IoTSharp/Cordonix/releases/tag/v0.6.3) · [Gitee Release](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.6.3)

The Windows installer fell back to Gitee after the GitHub API rate-limited the anonymous request. The installed pointer selects `0.6.3`, with Windows ZIP SHA-256 `41ba3be9fe457b68d91510c3ce06cefa0d62931688d8d621248ee63f7b07270e` and automatic updates enabled. The installer reported access denied while removing the previous `0.6.2` executable, which remains available to existing processes.

A fresh local Codex App Server session used the configured stable launcher. It read `0.6.3`, the tagged revision and `build_dirty=false`, then ran `hostname.exe` and received `call_summary` first in the result JSON with exit code 0. Collapsed Codex Desktop row rendering remains unverified.

## Execution summaries (2026-12-01, Asia/Shanghai)

The linked HealthChecks chat used `execute_program` for both GitHub API calls and public Issue or PR comments. The shared C11 formatter now shows `gh`, the requested action and a repository or item number when it can derive one. `execute_program` accepts an optional `purpose` and puts `call_summary` first in MCP result JSON. The same summary remains available through result metadata and opt-in progress. GitHub tests use formatter inputs or invalid execution arguments to exercise the presentation without a live write.

Windows `eng/test.cmd` passed with MSVC C11, including 201 MCP stdio checks. An independent fresh stdio connection to `build/bin/cdx.exe` confirmed `purpose` discovery and the first `call_summary` field on a validation failure without a progress token.

## v0.6.2 release and local adoption (2026-11-20, Asia/Shanghai)

Committed the named `read_files` contract as `a5dbf48`, fixed the portable
package inventory regression as `00317be`, pushed `main`, and published tag
`v0.6.2` at `00317be92b5f9d0ffc4a6a392e407529d3dd7b60`.

The tagged Windows/Linux CI run `44675854749` passed. The release workflow
`44675854688` passed its version, Windows, Linux, GitHub Release and Gitee source
jobs. Its Gitee release job reported failure after a partial release remained
from the earlier failed tag attempt, so the configured Gitee publisher was run
against the existing `IoTSharp/Cordonix v0.6.2` release. It uploaded the missing
Windows ZIP, checksum and Sigstore bundle, and public Gitee readback now reports
all 12 formal assets, target commit `00317be`, and the expected tag. GitHub
public readback reports the same 12 formal assets.

The Windows installer updated `C:\Users\mysti\AppData\Local\Cordonix` from
0.6.1 to 0.6.2 using GitHub, with SHA-256 verification and auto-update still
enabled. `current.json` points to 0.6.2 and the stable `launch.ps1` returns
`Cordonix cdx 0.6.2`. A fresh MCP probe of the installed binary reports 39 tools,
`build_revision=00317be92b5f9d0ffc4a6a392e407529d3dd7b60`, `build_dirty=false`,
and `read_files.files.items.properties.name`. The old 0.6.1 executable remains
on disk because an existing process holds its file lock. Future sessions use
the stable launcher and the 0.6.2 `current.json` pointer. Existing sessions keep
their process lifecycle.

## Named bounded batch reads (2026-11-20, Asia/Shanghai)

`read_files` now accepts an optional per-item `name` and copies it to the
corresponding ordered result. It can replace a scripted set of
`Get-Content -LiteralPath ... | Select-Object -Skip M -First N` reads while
preserving caller headings. Use `start_line = M + 1` and `line_count = N`, with
absolute literal paths and `encoding: "utf-8"` for UTF-8 source files. Focused
stdio coverage checks named and unnamed items. Build, full test, installed
runtime adoption and the user's LaneApp readback remain separate gates.

## SSH/SCP compatibility wrappers (2026-11-17, Asia/Shanghai)

Added root-level `ssh-wrapper.cmd` and `scp-wrapper.cmd` to match the existing
LaneApp deployment helper shape. Each wrapper selects the Windows OpenSSH
client and private key from explicit environment overrides or the documented
defaults, checks both paths, applies fixed 10-second connection and
`BatchMode=yes` automation defaults, forwards `%*` unchanged, and preserves
the child exit code. The wrappers are external compatibility launchers; they
do not change the native Cordonix SSH/SFTP contract, runtime package, or
libssh2 implementation.
Focused validation used the installed OpenSSH client without opening a remote
connection (`ssh-wrapper.cmd -G -p 2222 user@host`), exercised the SCP client
override, and checked the missing-client and missing-key exit classifications;
deployed host, real remote mutation, and transfer acceptance remain NOT_RUN.

## Native current-time operation (2026-11-16, Asia/Shanghai)

The development tree now exposes read-only `current_time` through CLI/MCP. It reads
the native realtime clock and returns seven-digit ISO 8601 fractional seconds at a
fixed `offset_minutes` (default `480`, formatted `+08:00`) plus the same instant in
UTC. It replaces the PowerShell `[DateTimeOffset]::Now.ToOffset(...)` expression
without launching a shell or script. Windows uses `GetSystemTimePreciseAsFileTime`;
POSIX uses `clock_gettime(CLOCK_REALTIME)`. The full surface is 39 tools and
`local-code` is 31. Windows real stdio coverage includes default +08:00, explicit
-05:30 and fractional-offset rejection; release, package and installed-client
adoption remain separate gates.

## CDX-14D/E/F local implementation batch (2026-11-15, Asia/Shanghai)

The user authorized the next roadmap batch with three genuinely parallel, non-overlapping
workers. The coordinator owned shared protocol/schema/CLI/build wiring, documentation and
final gates. The workers changed only their assigned files:

- `project_facts`: fixed-capacity facts with candidate/active/revoked state, evidence
  counters, contradiction/revoke handling, deterministic context rendering and normalized
  failure fingerprints. Focused Windows/WSL tests pass 14/14.
- `failure_loop`: ASCII fingerprint normalization, monotonic turn validation, repeated
  failure reminders, progress reset, and persistent replay blocking after UNKNOWN/TIMED_OUT.
  Focused Windows/WSL tests pass 10/10.
- `diagnostic_views`: bounded search/build/test log parser retaining path/location/code,
  raw-log offsets, unparsed lines and explicit `ok`/`partial`/`unknown`/`output_limit`.
  Focused Windows/WSL tests pass 10/10.

The three operations are exposed as `project_facts`, `failure_loop` and `diagnostic_view`.
They use no model, host hook, shell or new dependency. At that point the development
surface was 38 tools (30 `local-code`); the later native `current_time` addition is
recorded above. Direct-call validation remains independent of advertisement.
Windows `eng/build.cmd`, the three focused tests, and pilot/full new-tool CLI requests pass.
The Windows full gate reached all new tests and the preceding shared checks before stopping
on one transient ANCS deadline case (31/32); the bounded `eng/test-phone.cmd` rerun passed
66/66 and 32/32. The later stdio checks were not inferred from that interrupted run.
Linux `eng/build-linux.sh`, the three focused tests, and the batch stdio acceptance pass.
The latest full Linux script is NOT_RUN/FAIL at its bounded `test_process_query` compilation
after the larger source set exceeded the prior 30-second compile bound; no runtime failure
was inferred. Public release, package, installation and already-open-client adoption remain
NOT_RUN.

Files added: `include/cdx/context.h`, `include/cdx/project_facts.h`,
`include/cdx/failure_loop.h`, `include/cdx/diagnostic_views.h`,
`src/cdx-protocol/context.c`, the three `src/cdx-core` implementations, and three focused
tests under `tests/core`. Shared changes are limited to protocol dispatch/schema, CLI tool
validation, explicit Windows/Linux source lists, focused test wiring, and profile/stdio
count expectations. No task-owned process or temporary source file remains outside ignored
`build/` outputs.

## 0.6.0 publication and this computer's upgrade (2026-11-15, Asia/Shanghai)

Released clean `ea8b86d93f7a667042155150718d1d4c9a1f586c` as annotated
`v0.6.0` (tag object `bf2a10a6cc9fe6ce2334190aaf72a893219deab4`).
GitHub and Gitee main/tag refs were independently read back. This release
delivers CDX-14G / CDX-12B, the previously accepted CDX-14A/B/C and the staged
daily updater. CDX-14D/E/F remain open.

- PASS: source CI `43617337308`, attempt 2, both platforms. Attempt 1's Windows
  screenshot fixture failed two linked color assertions; the screenshot source
  was unchanged, an independent local check passed 26/26, and one rerun passed.
  The precise runner cause remains UNKNOWN; no speculative screenshot change
  was introduced. Linux passed on the original attempt.
- PASS: tag CI `43618071222`, both platforms, and release `43618071180`,
  attempt 2, all six jobs including signing, package/SPDX, reproducibility and
  installer checks. Release attempt 1 uploaded nine Gitee assets then timed out.
  Public reconciliation identified exactly three missing Windows ZIP/checksum/
  bundle files. The credential-backed `gitee-release-publisher` uploaded those
  three verified GitHub downloads once; public readback and the failed-job rerun
  then passed. Existing tags, archives and attachments were preserved.
- PASS: 12 uploaded public asset pairs are byte-identical across both hosts.
  Four archive copies pass their checksums, all 67 payload hashes, embedded/
  sidecar metadata equality and clean source identity. Exact-tag Sigstore policy
  accepts four originals and rejects four byte-modified copies. Receipts are
  `build/stage-20261115/public/receipt.json` and `attestation-final`.
- PASS: this computer upgraded 0.5.0 -> 0.6.0 through the stable installer using
  GitHub at 01:08 Asia/Shanghai. The Codex package-local pointer, archive SHA,
  executable version and clean source identity agree. Existing source/proxy/
  enabled/API settings are unchanged. A fresh invocation of the original stable
  launcher passed seven real MCP calls, advertises 35 tools, applies a two-edit
  batch in memory, reads its exact result and proves disk unchanged. Receipt:
  `build/stage-20261115/installed-readback.json`.

Windows ZIP SHA-256:
`af45018ae31ed7d7689b8ea2de29d65090c7e663d181844a6f481f1a022ff5f8`.
Linux archive SHA-256:
`bf05bd05f36fc70e7acc245666541ba70fc2791f3f325e09d045f720c33da3f1`.
Installed executable SHA-256:
`37ea8be111771b8285c651278965d2e76a2357a21a366c8c6c8a29b24c46112b`.

The old 0.5.0 executable remains locked by running processes, so old-version
cleanup is deferred and reported explicitly. The next stable launch retries
retired-directory cleanup; existing chat processes are preserved and require
reconnection to adopt the new runtime. Adoption by this already-open Codex
client remains UNKNOWN. WinGet upstream acceptance and Windows Authenticode
are independent gates and are not claimed here. Task process fixtures/attestation
jobs report cleanup; only ignored receipts/public artifacts are retained.

## 0.6.0 batch-edit delivery (2026-11-15, Asia/Shanghai)

The user authorized one worthwhile roadmap phase with multiple implementation
agents, commit/push, a formal release and upgrade of this computer. The selected
phase is CDX-14G / CDX-12B, because ordered edits directly reuse the mature
single-document encoding/hash/commit contract. CDX-14D/E/F remain follow-ups.
Three concurrent workers own native implementation/tests, independent real stdio
acceptance, and review/repair of the existing staged updater; the coordinator
owns protocol/schema integration, package/doc wiring and delivery.

`workspace_edit.edits` accepts 1..32 sequential literal edits and one initial SHA.
The default is a read-only preview. Applying changes memory only; any failure,
deadline or cancellation rolls the entire batch back to its previous clean/dirty
state. Results retain per-step counts, the failed zero-based index, final candidate
SHA and one UTF-8 changed span (8192 bytes per side, truncation explicit).
Legacy single-edit calls and the 35/full versus 27/local-code tool counts remain
compatible. Disk writes still require the existing conflict-checked commit.

The original 12-file dirty updater/document change is included deliberately as
the staged 2026-11-14 continuation below. Actual Windows fixtures reproduced
and fixed a missing installed archive SHA and concurrent loser deletion of an
owner's pending-apply logs. The apply worker now has a 180-second bound and
identity/cleanup evidence. Installer suites pass Windows 32/32 and Linux 32/32,
including offline apply and tampered pending archives. Package payload lists now
include both the context-efficiency plan and batch-edit contract; exact expected
counts are 67 payload, 69 SPDX and 70 archive entries.

Independent review found and repaired resulting CR-only EOL acceptance in the
new batch path. Real stdio acceptance also found missing outer MCP `isError`
on anchor failure; deterministic edit failures now retain the proper envelope.
Timed-out/cancelled edits are errors with complete memory rollback; process
execution's uncertain-outcome semantics retain their existing behavior.

Current receipts belong to ignored `build/stage-20261115/`. Initial failed
fixtures remain there: native tests initially used forbidden relative paths;
the first one-millisecond timeout fixture was faster than Windows clock
resolution and was replaced with a bounded expensive actual match scan.
No failed attempt is counted as acceptance. Final local, hosted, public and
installed-runtime results will be appended after their respective checks.

Final local gates: Windows `eng/test.cmd` PASS in 117.8 seconds, Linux
`eng/test-linux.sh` PASS in 59.4 seconds with real rg enabled. Shared MCP is
197/197 Windows and 198/198 Linux; native batch tests 43/43 on each platform;
real batch MCP 45 checks / 87 RPC on each, including actual cancellation after
the workspace edit was moved to the existing asynchronous worker. Receipts:
`windows-final4.*`, `linux-final4.*`, and `build/edit-batch-{windows,linux}*/`.
The existing context harness tests (12), profile checks (11), execution projection
(12 groups / 27 calls) and fixed baseline also pass on the current Windows binary.

MSVC C11 `/W4 /WX /analyze` on core/tests and operations/tools PASS; Windows
ASan PASS 43/43; Linux ASan/UBSan PASS 43/43 with no diagnostics. Both portable
package gates PASS with reproducible archives, all payload/SPDX hashes, relative
document links and extracted executable checks. The first package failure found
an old plan's relative link to an unpackaged test; that source link now points
to the repository, preserving a self-contained documentation package.

The six-edit efficiency fixture passes on both platforms with identical final
text/SHA and unchanged disk: legacy uses 6 edit RPC / 1446 request bytes /
1806 response bytes (3252 total); batch uses 1 / 404 / 1047 (1451 total).
These are exact serialized UTF-8 bytes including preview/count/hash metadata,
not token, billing, latency or general agent success claims. Measurement receipts
are `acceptance/measurement-{windows,linux}/receipt.json` under this batch root.

The installed baseline was verified live as clean 0.5.0 / `00e07a0` through
the Codex package-local root. Existing clients' processes are preserved; a
new stable-launcher process is required to adopt the released runtime.

## Staged daily updater change (2026-11-14, Asia/Shanghai)

The working tree now changes the daily startup update flow on Windows and Linux. The hidden first-launch worker checks release metadata and downloads a SHA-256-verified package into `.update-pending/` with `pending-update.json` marked `ready`; the next stable-launch invocation applies that package before starting the current runtime, removes the replaced version directory when the filesystem permits, writes `last-update-notice.json`, and reports the old/new versions on stderr. The current MCP process is not forcibly stopped; a fresh launcher invocation adopts the new version. Existing installations require one launcher migration. This source change is uncommitted and has not been installed, pushed or published.

Local installer fixtures pass 28 Windows checks and 30 Linux checks, including first-launch download, next-launch installation, old-version cleanup and agent notification. The full Windows `eng\\test.cmd` gate passes (197 MCP checks, 26 adapter checks and 12 PowerShell checks); the Linux `eng/test-linux.sh` gate passes (198 MCP checks), with native Linux rg explicitly NOT_RUN in this WSL environment. The package test was run with version `0.0.2` and remains FAIL against the repository's stale fixed-count assertion: the produced archive has 69 entries/66 manifest files while the test requires 68/65. No package baseline was changed for this updater task.

## CDX-14A/B/C local implementation acceptance (2026-11-13, Asia/Shanghai)

The three requested implementation agents ran concurrently with separate ownership:
A owned the profile helper/tests, B the execution projection/tests, and C the measurement
harness/corpus/tests. The coordinator owns CLI/schema/build integration and documentation.
The planning section below is preserved as the original handoff, superseded by this acceptance
record for implementation status. Branch remains `main` at
`22956e8841833da5e6ed61c548f19c0a83f34e9d`; no commit, push, installation or publication occurred.
The initial ROADMAP edit and all five planning documents are preserved and updated.

Implemented contracts:

- `cdx --mcp [--tool-profile full|local-code]`: full is the default, advertises 35 tools;
  local-code advertises 27. Retained schema objects are identical, unknown profile exits 2
  with a clear error and no protocol output, and hidden tools retain direct-call validation.
- `execute_program`: default `result_mode=full`; opt-in summary requires a new absolute
  `capture_log_path`, uses `summary_tail_bytes=1024` (1..8192), and retains process/encoding/
  cleanup/truncation outcomes, per-stream counts and SHA-256, concatenated captured-byte
  digest and bounded Base64 tails. The ASCII log header describes exact raw stream offsets.
  Native flush/no-replace publication is reused. Log failure returns the full captured result
  with independent publication/cleanup status, in the same response without replay.
- `context_efficiency_baseline.py`: fixed five-case corpus, 1..5 repetitions and bounded
  stdio/process lifecycle; exact array/inner-result/wire bytes and hashes, calls/retries,
  expected fixture success, failures, transport UNKNOWN and median/P95. Unknown samples
  preserve null response bytes/hash; failed transports cannot dispatch another request.
  Optional explicitly named tokenizer uses at most two sessions of 60 samples each; partial
  failure cannot publish an aggregate. It remains an acceptance utility outside the C11 core.

Final local evidence is under ignored `build/context-efficiency-20261113/`:

| Gate | Result and receipt |
| --- | --- |
| Windows final gate | PASS: `eng/test.cmd` exit 0 in 117.7 s under a 240 s Job-owned launcher. `windows-final-gate.json/.log`; shared stdio 197/197, native profile 46/46, process 40/40, adapters 26/26, PowerShell 12/12. |
| Linux final gate | PASS: `timeout --kill-after=5s 240s sh eng/test-linux.sh` exit 0. `linux-final-gate.log`; shared stdio 198/198, native profile 46/46, process 39/39, Git adapter 17/17. Native Linux rg/find_files cases NOT_RUN because rg is absent. |
| Fresh profile stdio | PASS: 11/11 each platform. `windows-profiles/receipt.json`, `linux-profiles/receipt.json`; default/full exact equality, exact 27 members, unchanged member schemas, hidden direct-call and unknown tool/profile checks. |
| Fresh execution projection stdio | PASS: 12 groups / 27 execute calls each platform. `windows-projection/receipt.json`, `linux-projection/receipt.json`; preflight zero-side-effect failures, existing/missing log paths, one execution on fallback, Unicode/CP936, invalid encoding, expected/unexpected exit 23, output limit, timeout, cancel and stopped descendants. |
| Harness tests | PASS: 12/12 on Windows and Linux, including queue timeout/broken pipe UNKNOWN without replay, final aggregation, expected-status mismatch and optional tokenizer batching/partial failure. |
| Final measurement | PASS: five repetitions per platform, 152/152 checks; 25 full + 25 requested-summary execution cases, 15 tools/list calls, 90 total RPC including setup and hidden direct-call checks. Twenty owned MCP processes cleaned per platform, 0 retries, 0 unknown samples. `windows-baseline.json`, `linux-baseline.json` plus raw archives. |
| Static analysis | PASS: GCC `-fanalyzer -Wall -Wextra -Werror -pedantic` on modified operations.c/tools.c. |
| Sanitizer | PASS: separate Linux C11 build with AddressSanitizer + UndefinedBehaviorSanitizer; `asan-projection/receipt.json` passes 12 groups / 27 calls, clean stderr and owned process cleanup. |

Final measured binary SHA-256: Windows
`94a0e697295e58d86491e88c18571f2b4d13acd2b6d882fc47a9f18117269c95`;
Linux `11014833dad34e937592c10a1343491214eb6f617f6e37a0dd8f2af5a9d06bea`.
Both are dirty development builds, separate from the installed 0.5.0 connection.

Byte measurements include the cost of hashes, log metadata and fallback. On both platforms,
the tools array is 63,569 bytes for default/full and 39,309 for local-code; complete wire frames
are 63,614 and 39,354 bytes. For the fixed execution mix (25 samples per requested mode),
Windows full/summary median wire bytes are 955/1,232 and P95 9,118/1,397; Linux median is
950/1,214 and P95 9,112/1,378. Small output grows under summary; larger capture output shrinks.
Cancellation's full fallback is included in the requested-summary group. Five repeats do not
establish statistical significance or latency improvement. Actual tokenizer/provider usage,
billing and real agent task success remain **NOT_MEASURED**.

Earlier failures remain visible in ignored receipts: the old binary lacked profile selection;
the initial Linux pilot found literal `\\n` in the log header; subsequent pilot corrected the
header/payload hash and offsets. The first cancellation probe arrived before execution and
exposed cancellation being classified as path validation, now fixed by doing lexical validation
before observing process cancellation. Log cancellation then correctly returns full fallback.
The coordinator's first Windows wiring accidentally omitted the existing file_operations.c;
the linker failed, the source list was restored, and final gates pass. A profile test originally
used an empty HTTP request that is `not_supported` on Linux; a definite type error now tests
shared validation. No failure was hidden or counted as successful acceptance.

CI and tag-release source workflows now include profile/projection stdio checks and the bounded
baseline. The new plan is in both package source manifests. Remote CI, package creation/install,
installed-client adoption and release/public readback are **NOT_RUN** for this change. No
third-party dependency, model SDK, agent hook or script interpreter was added to the C core.
CDX-14D/E/F/G and broader roadmap stages remain open.

All task-owned MCP/process fixtures report cleanup; raw responses, capture logs and receipts are
retained deliberately under ignored build/. Temporary fixture scripts are removed by their
tests. An independently appearing `.publishing/` directory is outside this task's ownership and
is preserved. No shared runtime or other chat's processes were replaced or terminated.
Final native UTF-8/no-NUL/round-trip verification passes 28/28 owned files and `git diff --check`
passes. A bounded independent Windows PID/creation-time readback confirms all 25 final MCP
processes exited (`windows-process-readback.json`); the broader process snapshot was partial
and is not used to claim a machine-wide absence of processes. The task-created Python cache
and temporary gate/compiler helper scripts were removed; build receipts and test artifacts stay.

## Active context-efficiency implementation handoff (2026-11-12, Asia/Shanghai)

The user authorized recording the worthwhile TokenEconomizer follow-ups and starting a new
Cordonix chat with multiple implementation agents. The current batch is CDX-14A (tool profiles),
CDX-14B (compact execution with raw-output readback) and CDX-14C (reproducible measurements).
Project facts, loop reminders, grouped diagnostics and edit batches retain follow-up IDs in
ROADMAP.md. See [the implementation plan](docs/context-efficiency-plan-2026-11-12.zh-CN.md).

Baseline: branch `main`, HEAD `22956e8841833da5e6ed61c548f19c0a83f34e9d`, initially clean and
tracking `origin/main` at +0/-0. The connected runtime is clean 0.5.0 from `00e07a0`; that is a
separate binary from the upcoming source changes. No model token or billing saving is measured.

The planning chat owns the uncommitted changes to ROADMAP.md, README.md, HANDOFF.md,
CHANGELOG.md and the new plan. They are authorized handoff work for the new implementation
coordinator to preserve and update. New chat ID: `01a1cf54-d258-7722-96a3-c7cc248b3a5b` on the
existing local `D:\GitHub\Cordonix` project. Its first turn has started. The coordinator must
settle shared interfaces, start three actual workers with disjoint file ownership, serialize
shared schema/build/document edits, and finish the applicable Windows/Linux native/MCP gates.

This entry records planning and dispatch, not implementation acceptance. Documentation checks
belong to the planning chat; implementation tests and their PASS/FAIL/UNKNOWN/NOT_RUN results
belong to the new chat. Commit/push, paid model calls, dependency installation, release and
replacement of shared installed services require their respective authorization. The planning
chat leaves no build/process artifacts to recover; the earlier article browser was closed and
its owned temporary files removed.

## 0.5.0 release and local installation (2026-11-10, Asia/Shanghai)

Published source `00e07a0e9c462b8013b037a329abbeb82d27af40` as annotated
`v0.5.0` (tag object `a3bccc86cde9f79a995558c5fb855e96ebc4401d`). The user
authorized commit/push, formal publication and installation on this computer.
This release combines the bounded MCP scheduler with the previously committed
VNC screenshot tool, for 35 tools. Both source remotes and the peeled release
tag were independently read back.

- PASS: source CI `42841491646` and tag CI `42842326374`, Windows/Linux native,
  real rg, MCP, VNC/platform, package, SPDX, reproducibility and installer gates.
- PASS: release workflow `42842326686`, attempt 2, all six jobs. Attempt 1
  published GitHub and mirrored the source/tag, then a Gitee upload timed out
  after three assets. Public readback identified exactly nine missing files;
  the credential-backed Gitee publisher uploaded those nine from the verified
  GitHub downloads. The failed job rerun reused all existing assets and passed.
  No published archive or tag was rebuilt, moved, deleted or overwritten.
- PASS: all 12 uploaded asset pairs downloaded publicly from GitHub and Gitee
  match byte for byte. Four archives pass SHA-256, embedded/sidecar manifest
  equality, 65 payload-file digests and clean `00e07a0` build identity checks.
  Windows ZIP SHA-256 is
  `95cda06025f201961c18cfc92122bf53ce686634751de2fe3cbb802eea6bdb11`;
  Linux tar.gz is
  `b4f6a8663b3512502141259a9f3e36bdf1a0806916a79177163769cf877d1eae`.
- PASS: exact-tag Sigstore policy verifies all four original public archives;
  all four modified copies are rejected. This is artifact provenance;
  Windows Authenticode and SmartScreen reputation are separate.
- PASS: the stable installer upgraded this computer from 0.4.1 to 0.5.0 at
  23:30 Asia/Shanghai. GitHub TLS failed in that installer invocation; its
  existing auto fallback selected the identical Gitee archive. The pointer,
  installed CLI and raw executable hash were independently checked. The hash
  is `24459953dccaf2fba242a3e7034955a474453b2beae49b43f9772d1268e834b5`.
  Existing enabled/source/proxy/update-API settings are unchanged.
- PASS: installed Windows runtime real MCP **198/198**, VNC loopback **54/54**;
  the downloaded Linux runtime real MCP **198/198** with a 0.5.0 test driver.
  The first additional Linux check used the old development driver and failed
  only its compiled version-string assertion (197/198); both logs are retained.
  Local Linux rg remains unavailable; hosted real-rg gates pass independently.
- PASS: a fresh MCP process through the configured PowerShell 7 stable launcher
  reports clean source `00e07a0`, version 0.5.0 and 35 tools, and completes
  overlapping directory/batch/version requests while ping remains responsive.

Public releases: [GitHub](https://github.com/IoTSharp/Cordonix/releases/tag/v0.5.0)
and [Gitee](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.5.0).
The install root is `C:\Users\mysti\AppData\Local\Cordonix`; its stable
entry is `launch.ps1`, and `current.json` points to `versions/0.5.0/cdx.exe`.
Existing chat-owned MCP processes were preserved: this chat's existing
connection still reports 0.4.1, so client reconnection is the remaining adoption
step for that connection. Installing a version does not hot-replace a session.

Receipts, public downloads, signatures, full checks and cleanup evidence are
retained under ignored `build/release-0.5.0/`. WinGet automation reports success
in `42844669536`; upstream catalog review/indexing remains a separate gate.

## MCP overlapping directory-listing repair (2026-11-10, Asia/Shanghai)

The linked standard-protocol documentation chat submitted `tool_info`,
`read_files` and `list_directory` concurrently. Its installed 0.4.1 connection
rejected version/listing calls with JSON-RPC `-32001: An operation is running`;
the same directory succeeded sequentially. An independent installed-binary
reproduction confirms that the calls were rejected before filesystem work.
The earlier FIFO commit `145af3c` is not an ancestor of the current main branch.

Integrated its bounded queue into the current Windows/Linux dispatchers,
retaining existing validation, asynchronous tool selection, phone sessions,
result/error envelopes and owned-process cleanup. Limits remain 16 pending
calls, 8 MiB of parsed source/node storage and 30 minutes of queue waiting.
Cancellation, expiry, capacity and shutdown identify requests that never ran.
Real MCP tests now also enumerate a populated directory behind a blocked
operation and run an asynchronous batch read from the queue. Scheduling docs,
tool guidance and both package manifests/count gates are updated together.

Validation:

- PASS: installed 0.4.1 reproduces two `-32001` responses. With the local build,
  the same overlap lists the actual `D:\EEB` directory and reads tool info;
  ping remains responsive. Receipts: `build/mcp-directory-20261110/before.json`
  and `after.json`.
- PASS: MSVC C11 `/W4 /WX` and full `eng/test.cmd` with actual Windows rg,
  exit 0; real MCP **198/198**. First full run stopped on the existing ANCS
  60 ms discovery deadline case; its independent **32/32** rerun and the full
  rerun both passed without changing phone code. Both full logs are retained.
- PASS: Ubuntu `/usr/bin/gcc` strict C11 and `eng/test-linux.sh`, exit 0;
  real MCP **198/198**, Git adapters **17/17**. Native Linux rg is unavailable;
  its discovery/adapter gates remain NOT_RUN.
- PASS: MSVC `/analyze /analyze:external- /W4 /WX` on the Windows dispatcher
  and shared queue. Linux dispatcher/shared queue instrumented with ASan/UBSan,
  leak detection and halt-on-error passes **198/198** through the normal real
  MCP driver. Other Linux objects retain their normal build instrumentation.
- PASS: both portable-package gates at `0.4.1-dev`: 65 payload files and 67
  SPDX files, repeatable archives and contained document links; Linux **539**
  checks. Package signatures were NOT_RUN. Detailed logs and task receipts
  remain in `build/mcp-directory-20261110/`.

The shared VNC work was committed independently as `7957638` during validation;
the reviewed dispatcher and regression changes remain local and unstaged.
This task did not commit/push, publish a release, replace the installed runtime
or restart shared MCP services. Existing installed 0.4.1 connections still
require sequential calls until a runtime containing this fix is installed
and a fresh client loads it. See [request scheduling](docs/mcp-request-scheduling.md).

## VNC operations screenshots (2026-11-08, Asia/Shanghai)

Implemented the user's IP/port/password screenshot flow as `vnc_screenshot` in
the native C11 CLI and MCP surface (35 tools). Port defaults to 5900. Without
a password the client selects None when offered; when VNC authentication is
required it reads the current user's credential, then asks through a masked
native dialog if missing. `prompt_for_password:false` returns
`credential_required` for an agent-mediated question. Supplied/prompted
passwords are saved only after authentication succeeds. Wrong passwords do
not replace saved credentials, and no authentication retry occurs.

Windows supports RFB 3.3/3.7/3.8, None/classic VNC authentication and complete
Raw framebuffers. It shares WIC PNG encoding and no-overwrite publication
with local screenshots, uses the existing proxy and owned-process cores, and
adds no third-party dependency. Only a shared framebuffer request is sent;
there are no keyboard, pointer or clipboard writes. Linux explicitly returns
`not_supported`. See [the complete contract](docs/native-vnc.md), including
classic VNC's first-eight-Latin-1-character password behavior and unsupported
TLS/VeNCrypt authentication.

Validation on the final implementation:

- PASS: MSVC C11 `/W4 /WX` build and full `eng/test.cmd`, exit 0; existing MCP
  suite **175/175**, local screenshot regression **26/26**, real rg discovery
  **18/18**, `NOT_RUN=0` for that discovery gate.
- PASS: real loopback RFB through MCP **68/68**, including an actual connection
  with omitted port to 5900, all three protocol versions, independent DES
  response vector, decoded PNG pixels, fragmented/overlapping updates,
  current-user credential save/readback/reuse, rejected-password preservation,
  malformed inputs, timeouts and asynchronous cancellation.
- PASS: real native masked dialog acceptance, dismissal, MCP cancellation and
  timeout. Synthetic test passwords were persisted only after authentication;
  all owned credential aliases were deleted and independently read back absent.
- PASS: MSVC `/analyze /W4 /WX` on changed capture/protocol sources, with Windows
  SDK headers excluded via `/analyze:external-`; no source warning suppression.
  AddressSanitizer runtime executes the **54/54** noninteractive RFB/MCP checks.
- PASS: Ubuntu `/usr/bin/gcc` strict C11 build and **2/2** Linux VNC MCP/platform
  checks. Full Linux native regression was not run for this Windows-only feature.
- PASS: Windows/Linux portable package gates, both containing the new guide
  and request example, with 64 payload files and 66 SPDX files. Linux package
  validation reports **530** checks. Signing/publication are not included.

Receipts are under ignored `build/vnc-validation/`: `native-gate-final.json`
and `.log`, `vnc-final-tests.json`, `final-tests-run.json`, `analyze-final.json`,
`asan-tests.json`, `asan-run.json`, and `linux-vnc-tests.json`. The full Windows
gate emits mixed GBK compiler and UTF-8 fixture text: its execution wrapper
reports `encoding_error`, while `process_status=completed`, `exit_code=0`, and
all actual test summaries pass. Original Base64 is retained; the readable log
decodes each line strictly, without replacement or rerunning the gate for
decoding. Process receipts confirm zero remaining owned descendants; socket,
temporary screenshot and test-credential fixtures clean up after each run.

At this validation checkpoint, source was uncommitted on `main` based on `96a1ccc`. The local development
binary is `build/bin/cdx.exe`; installed `current.json` and this chat's runtime
remain 0.3.1 / `0c50aab`. No installed MCP process was replaced. Hosted CI,
real remote-server/field acceptance, release publication and installed-client
adoption are **NOT_RUN**; no remote VNC endpoint was supplied for this task.

## 0.4.1 publication and OSChina receipts (2026-11-08, Asia/Shanghai)

Version 0.4.1 is published from clean source `d8a67cf60d47bb9c4f11b57da55f5c8942ae1ec9`. Its annotated tag object is `2f8b46d55dae6b00c4aefa99c7ca4e8f36d3c51d` on GitHub and Gitee. [Main CI](https://github.com/IoTSharp/Cordonix/actions/runs/42393871424), [tag CI](https://github.com/IoTSharp/Cordonix/actions/runs/42394247743), and [release workflow attempt 2](https://github.com/IoTSharp/Cordonix/actions/runs/42394247803) pass. Windows/Linux native/MCP, package, SPDX, reproducibility, installer/update and signing gates are complete. The failed v0.4.0 tag remains unchanged at `12a3787`; it has no published release assets.

Releases: [GitHub v0.4.1](https://github.com/IoTSharp/Cordonix/releases/tag/v0.4.1) / [Gitee v0.4.1](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.4.1). Independent download of all 24 attachments confirms that the 12 asset pairs match by size and SHA-256; all four archive checksum files pass. Four original archives pass exact repository/workflow/tag/source OIDC verification, and four one-byte tampered copies are rejected. Downloaded Windows and Linux executables both report 0.4.1, the clean release revision and `update_command=--checkupgrade`. The public Windows MCP list has 34 tools and all 244 named properties documented; its `text`/`content` regression rejects before writing. Local Windows MCP is 175/175, and hosted Linux gates pass. Existing installed MCP processes were not replaced.

Archive hashes: Windows ZIP `988475769dd60c46018c1b7dea97a54a30a544deae347d8c4476f4f0ac6ca9fc`; Linux tar.gz `c1368de5cd458de4efbed045a751dadf4cee7d896c5c13297d10b24789dca4a4`. The first Gitee job timed out uploading the Windows archive. Readback confirmed nine attachments; the existing publisher, authenticated as maikebing, uploaded only the three missing original GitHub files. The failed job alone was rerun after complete readback and passed without replacing assets. Previous GitHub 0.3.1 asset IDs, digests, sizes and timestamps remain identical to the pre-release snapshot.

The user explicitly requested OSChina news and a companion tweet after release. [News 503467](https://www.oschina.net/news/503467) is submitted and under editorial review (`rawStatus=0`); author 7172, title, release URL and complete HTML match the frozen payload. It is associated with the verified Cordonix software entry 77697 / `cordonix`, whose source is the canonical Gitee repository. [Tweet 30402017](https://www.oschina.net/osc-tweet/30402017) is accepted; independent API readback matches the full text and the one new release-card image (`rawState=1`). Its anonymous page returns a shell without the text/image, so webpage public visibility remains unverified. Both channels were submitted once, and the actual news ID was reconciled into both publication ledgers. The image was rendered locally; the image API had no configured credential and received no generation request.

The automatic [WinGet workflow](https://github.com/IoTSharp/Cordonix/actions/runs/42395249014) passed and opened [PR #474302](https://github.com/microsoft/winget-pkgs/pull/474302). Microsoft catalog acceptance remains pending. Consolidated evidence: ignored `build/release-v0.4.1-receipt.json`, detailed downloads/signatures/runtime/OSChina receipts in `build/release-v0.4.0-01a1b6b2/`, and tool-guidance audit/validation in `build/tool-guidance-01a1b6b2/`. This documentation follow-up does not change the immutable release tag or rebuild its assets.

## Complete MCP guidance gate (2026-11-08, Asia/Shanghai)

Before publishing 0.4.1, the user requested a review of every tool's instructions. The real pre-change list had 34 tools, with 167 missing named-property descriptions across 25 tools. The scoped metadata repair fills all missing descriptions, including nested array objects and SSH/SFTP endpoint definitions, and clarifies document ID lifetime, memory versus disk hashes, read modes, conditional action arguments, actual defaults and mutation outcomes. The selection guide now covers all 34 tools. The existing real MCP suite checks tool descriptions, nested property descriptions and required names with count/depth/time bounds. No operation behavior or dependency was added.

Local Windows `eng/test.cmd` passes 175/175 MCP checks; portable-package validation and MSVC `/analyze /W4 /WX` pass. The new pilot fails against the pre-audit binary and passes against the rebuilt source. Fresh `tools/list` readback verifies 244/244 named properties documented, zero missing descriptions, and all 34 tools present in the guide. Linux CI identified two schema string literals beyond the strict C11 4095-byte portable limit. Redundant SSH/phone overview prose was shortened while retaining every field description, and Ubuntu `/usr/bin/gcc -std=c11 -Wall -Wextra -Werror -pedantic -fsyntax-only` now passes. The tool-list exchange fits the existing MCP fixture without raising its frame limit. Audit artifacts and native execution receipts are under ignored `build/tool-guidance-01a1b6b2/`. Hosted validation of the final source remains required before tagging 0.4.1.

## 0.4.1 release preparation (2026-11-08, Asia/Shanghai)

The user authorized choosing a version and publishing the recent changes. Version 0.4.0 includes the new native daily startup updater from `d103f62` and the create-file diagnostics from `40426dc`; no existing MCP tool or field is removed. The latest public version was verified as 0.3.1 before publication, and the proposed 0.4.0 tag was absent. Both hosted Windows/Linux jobs for `40426dc` passed [CI run 42390206388](https://github.com/IoTSharp/Cordonix/actions/runs/42390206388), including native/MCP tests, packages, SPDX, reproducibility and installer/update fixtures.

The initial v0.4.0 tag points to `12a3787`; [tag run 42390954763](https://github.com/IoTSharp/Cordonix/actions/runs/42390954763) rejected both platform packages because the newly linked release notes were missing from the fixed package lists. No release was published and the tag is retained unchanged. The repair uses the stable `docs/release-notes.md` path and includes it explicitly in both package lists. Version 0.4.1 is the new release target. Main-branch CI must pass before its tag is created.

Repair CI then passed Linux and exposed the Windows test's old fixed file-count baseline. That baseline now includes the added note (65 archive entries, 62 payload files and 64 SPDX files); its JSON receipt reports observed counts. The local Windows package test passes, including deterministic archive bytes, all document links, manifest/SPDX hashes and execution after Unicode-path extraction. The existing tagged workflow builds clean Windows/Linux packages, generates Sigstore provenance and publishes the same assets to GitHub and Gitee. This preparation checkpoint does not claim that the corrected tag workflow or public-download verification has completed. Retain previous tags/assets and active installed MCP processes. Task-owned release receipts belong under ignored `build/release-v0.4.0-01a1b6b2/`.

## Create-file argument diagnostics (2026-11-08, Asia/Shanghai)

An active chat called `create_file` with `path`, `encoding: "utf-8"` and `text`, then succeeded after changing only `text` to `content`. Independent disk readback matched the successful request. This repair separates path, content, encoding-type, encoding-name and actual `auto` failures; the demonstrated typo explicitly requests renaming `text` to `content`. The tool and its property descriptions now state the required body name. Existing valid calls, default UTF-8, strict encodings and no-overwrite behavior are preserved.

Scope: `src/cdx-protocol/operations.c`, `src/cdx-protocol/tools.c`, `tests/protocol/test_stdio.c` and the related documentation. The new pilot reproduces the diagnostic failure against installed 0.3.1 and passes against the rebuilt source. Windows `eng/build.cmd` and final `eng/test.cmd` pass with the real `CDX_RG`; MCP is 174/174. MSVC C11 `/W4 /WX /analyze` passes both changed implementation files, and the ASan CLI passes the same 174/174 real MCP checks. A fresh local `tools/list` readback contains the updated property descriptions. Validation logs and receipts are under ignored `build/create-file-validation-01a1b6b2/`; bounded execution reports zero active owned descendants after cleanup.

Linux validation, release publication and installation were not run for this repair. The connected runtime is still formal 0.3.1 / `0c50aab`; committing and pushing these source changes does not update active MCP connections. Applying the new descriptions and diagnostics to other chats requires installing a release containing this fix and starting a fresh MCP connection through its lifecycle owner.

## Daily background upgrade and installed adoption (2026-11-07, Asia/Shanghai)

The user subsequently authorized installation and requested a separate `cdx --checkupgrade` instance on each day's first startup. This supersedes the synchronous five-second/hourly design in the historical local checkpoint below. Windows/Linux CLI now accept `--checkupgrade [--install-root absolute-directory]`, `--help` lists it, and `tool_info.update_command` advertises it. The command reads the installer's typed `update-request.json` and uses the existing process core with full deadlines and descendant cleanup. Linux generates its Python updater from the shell installer source, keeping shell executables prohibited in its process core. Stable launchers claim the local calendar day, start one background instance and continue the main program; subsequent same-day launches skip it. Default updates require no scheduler. Legacy explicit enable flags may add a daily backup task.

This machine is now installed at formal 0.3.1 / clean `0c50aab494cf7ea7602a194c3b78d9580e34510a`, downloaded from GitHub with SHA-256/runtime checks; 0.0.5 remains on disk. The first verified directory rename failed with access denied while the old pointer remained intact and the destination was absent. A bounded sharing/access retry under those confirmed conditions allowed publication. No uncertain update was replayed. The installer and stable launcher were migrated to generation 3. Formal 0.3.1 lacks the new native command, so its daily worker uses the independent PowerShell updater compatibility path; later packages with the actual capability field select the native command automatically.

Fresh MCP initialization, tools/list and tool_info through the real installed launcher pass: 0.3.1, clean source, 34 tools. Only the obsolete 19-tool Cordonix allow-list was replaced in the user's Codex config; its existing command, args, timeouts and other tables remain. Official OpenAI config-reference documentation was fetched and confirms enabled_tools filters the surface. The already-running desktop MCP connection remains 0.0.5 and was not killed. Receipt: `build/installed-0.3.1-adoption.json`.

The optional Windows task registered but real execution failed (first result 64, then `0x8007010B` after explicit working-directory setup); registration alone was insufficient. This owned backup task is disabled. The default daily startup path is independently verified on the real installation: launch returned 0.3.1 in 137 ms, a separate worker completed a GitHub `up_to_date` check, and a second same-day launch retained the worker record. This was a controlled first-start test, not a next-day natural firing claim. Receipt: `build/installed-daily-start.json`. The task failure is retained as evidence rather than reported as a passing execution.

Current native Windows build and final `eng/test.cmd` pass with real rg. Windows installer fixtures pass 27 checks and Linux passes 29, covering background updates, same-day suppression, next-day inputs, slow/offline sources, locks and updater-generation adoption; the Linux fixture also installs the actual native runtime and verifies bounded `--checkupgrade` cleanup. Both portable-package gates pass; Linux records 504 checks. Updated gates require the native capability and real command execution so future releases cannot omit it. MSVC `/analyze /W4 /WX` passes the changed CLI and operation provider. It initially reported C6262 for the Windows 64 KiB path stack buffer; the buffer now uses bounded heap storage and explicit cleanup, with no warning suppression. The final full Windows gate passes after that repair. Receipts include `build/daily-native.log`, `daily-install.log`, `daily-package.log`, `daily-analyze.log` and `package-linux-test.json`. Publication of this native command, a future natural next-day launch and active desktop reconnection remain separate gates. Source is uncommitted; no new formal release was published.

## Historical automatic-update local checkpoint (2026-11-07, Asia/Shanghai)

The canonical checkout fast-forwarded from `92aba4f` to `01e4f579dadbdaebc802285bed62fc035ccc6c49`; GitHub and Gitee main refs agree. Live GitHub latest is v0.3.1 (direct API timed out; the bounded proxy retry passed). The connected MCP and the real installation pointer remain 0.0.5. A read-only Task Scheduler lookup found no task under this installation's expected directory hash, explaining the missing automatic checks. The installed runtime/configuration were not replaced.

This local change enables hourly tasks by default, preserves explicit disable/re-enable preferences, adds Windows logon checks and bounded startup checks on both platforms, persists source/proxy settings and last-check outcomes, and serializes updates with a per-installation lock. Startup checks reserve request time for Gitee and are throttled hourly; the full scheduled updater bypasses that throttle so a recent failed short startup attempt cannot indefinitely postpone a slow download. Verified packages can advance the updater generation without an older installer overwriting it. Linux now returns `launch.sh`; existing `current/cdx` callers retain timer-only behavior. Native C and the MCP surface are unchanged.

- Windows `eng/build.cmd` and final `eng/test.cmd`: PASS with MSVC C11 warnings as errors. The final full run sets the real external `CDX_RG`; native discovery reports `NOT_RUN=0`. An earlier run omitted that environment variable and skipped the MCP real-rg case; the final rerun closes that gap. Physical serial and other hardware acceptance remain separate.
- Windows isolated installer/launcher gate: PASS, 24 checks. Linux WSL Ubuntu installer/launcher gate: PASS, 25 checks with actual GCC fixtures and the real systemd definition parser. Both cover automatic verified upgrade, Gitee fallback after HTTP failure and slow GitHub, hourly throttling, full scheduled checks after a recent startup failure, exclusive ownership, offline launch, checksum/runtime mismatch, opt-out persistence, registration failure and updater generation adoption.
- Windows real Task Scheduler registration and independent readback: PASS for a disposable task; the task was deleted in `finally`. Natural timer/logon firing is NOT_RUN. Linux user-manager registration is NOT_RUN; isolated unit generation and `systemd-analyze --user verify` pass.
- Windows portable-package gate: PASS for a local 0.0.1 test build, including deterministic ZIP, 61 payload files, SPDX hashes, Unicode-path execution, linked documentation and examples. This is a test artifact, not a new release. Linux package, new signature/publication and fresh desktop adoption are NOT_RUN for this change.

Receipts remain under ignored `build/`: `update-build.log`, `update-native.log`, `update-install.log`, `update-package.log` and `install-windows-tests/results.json`. Installer fixtures reclaim their HTTP servers, downloads and version directories. The installation guide, bilingual READMEs, roadmap, changelog, client guide and copyable installation prompt describe default behavior, channel differences and one-time migration for deployed old installers. Source changes remain uncommitted; formal publication, migration of existing installations and new-client adoption require their own delivery steps. Do not describe this source change as already updating users.

## 0.3.1 patch and WinGet installation investigation (2026-11-06)

The user authorized fixes and a new 0.3.1 release after the immutable 0.3.0 delivery, then requested repair of [WinGet PR #472173](https://github.com/microsoft/winget-pkgs/pull/472173). Source changes on `codex/patch-0.3.1` were merged through PR #3; this publication record is a separate follow-up on `codex/release-0.3.1-acceptance` in the same managed worktree. Source changes are limited to metadata/discovery, their tests, gate wiring and related documentation; the original checkout and old tags/assets are retained.

Current source fixes the four real-fixture regressions below. POSIX stat and executable discovery retain supplied absolute spelling, including symlinks and dot segments, instead of substituting a different filesystem entry or interpreter identity. Windows FILETIME supports representable negative Unix nanoseconds; missing inherited PATH is empty. Native discovery additionally rejects legacy executable formats, propagates normalization failure and checks the deadline/cancellation after its last miss. A harmless 128-byte DOS fixture is incorrectly selected by the downloaded 0.3.0 binary. A separate fault harness exercises the actual discovery implementation with normalization IO_ERROR/TIMED_OUT and bounded late cancellation/deadline; the original implementation fails all four checks.

Local Windows `eng/test.cmd` and isolated ext4 Linux `eng/test-linux.sh` pass, including 165/166 real MCP checks. Metadata tests pass 17/24, executable discovery 20/21, and interruption/error checks 4/4 on each platform. A real symlinked Python venv launches with its original `sys.prefix`; the returned stat path identifies the size-15 target, final dangling links remain links, and missing-parent traversal stays missing. MSVC `/analyze /W4 /WX`, Windows ASan and Linux ASan+UBSan pass. Both portable packages, Unicode extraction, deterministic archives and official SPDX 2.3 checks pass (Linux package: 501 checks). Ignored evidence is under `build/patch-v0.3.1/`. Remote CI and signed publication remain subsequent gates at this local checkpoint. Follow-up review reproduced incorrect hidden-name flags for trailing separators and terminal dot segments. Four real directory spellings, including symlink/`..` into a hidden parent, now preserve the returned path and report the correct flag; the original candidate failure is retained in `linux-hidden-before.json`.

WinGet PR #472173 head is `ee0b6787cd5795b9a8c92cb3effc65b67889d423`. Public checks 01–07 pass, including Installers Scan; check 08 Installation Validation fails and the bot applies `Validation-Defender-Error`. Its operation `WinGetSvc-Validation-472173-1` ran from 08:25:12Z to 09:31:10Z, without a public threat name, affected-file detail or Defender definition version. A fresh download matches the manifest and published ZIP hash `67119af4030deaae73d7cc4b8e307d86451f73073c702a23d3d4ca1400f74e82`; WinGet 1.29.380 validates the three generated manifests. Local installation stops before installing because LocalManifestFiles is disabled and requires administrator rights to enable; this host's Defender service/antivirus is not enabled. This is not a local installation/Defender PASS or a confirmed false positive. The report is under ignored `build/patch-v0.3.1/winget-investigation.md` and was [posted to the PR](https://github.com/microsoft/winget-pkgs/pull/472173#issuecomment-6682697322) after user authorization, requesting detection details and revalidation. Upstream response and any Defender adjudication remain separate gates.

### 0.3.1 publication acceptance

[PR #3](https://github.com/IoTSharp/Cordonix/pull/3) merged feature commit `5ad0b6fc6730dd730569a92a86effce7e3f08acd` as `0c50aab494cf7ea7602a194c3b78d9580e34510a`. Feature-head push/PR CI, merged-main CI and tag CI pass on Windows/Linux. Annotated tag `v0.3.1` has object `0f1121f0a1fb6d10d961f8e0a782c5106346190c` on both hosts and peels to the clean merge source. The [tagged release workflow](https://github.com/IoTSharp/Cordonix/actions/runs/42205858042) completed on attempt 2: both builds, package/SPDX/reproducibility/install gates, OIDC signing, source mirror and release publications pass.

Releases: [GitHub v0.3.1](https://github.com/IoTSharp/Cordonix/releases/tag/v0.3.1) / [Gitee v0.3.1](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.3.1). Readback downloaded 24 files; all 12 uploaded assets match by bytes and SHA-256, and all four archive checksums pass. Four original archives pass independent Sigstore verification with the exact repository, workflow, source SHA, tag, GitHub-hosted runner, OIDC issuer and SLSA predicate policy. Four altered copies are rejected; verifier processes and altered fixtures are cleaned up. Official SPDX 2.3 checks pass in the tagged build. Both platforms' downloaded executables expose all 34 MCP tools and the clean release revision.

| Public package readback | Windows x64 | Linux x64 |
|---|---|---|
| Version / source | 0.3.1 / clean `0c50aab` | 0.3.1 / clean `0c50aab` |
| MCP tools / real protocol checks | 34 / 165 passed | 34 / 166 passed on WSL Ubuntu ext4 |
| Actual CLI patch regressions | Missing PATH and real 1960 timestamp pass | 10 checks pass, including venv launch, symlink traversal and four hidden-directory spellings |
| Archive SHA-256 | `a90b2af00d7b0ae28a883b2d5fb2496f9502c1eecccbc03bececd7f3623dc4b7` | `b3308a712247de203295be77a4e194aba317b4594bc436bae1d1cfe05a6d0d28` |
| Executable SHA-256 | `7c4c93fa0b76800083fad1a079cfaf93ce42756094f0730abf237ac959b05638` | `f2d1d1aeab88b970eccf96e8f5e7c161d4c4d6a0f007155a0e410eaf45e4376d` |

The first Gitee upload timed out after 30 seconds. Readback confirmed nine payloads and three missing Windows files. Bounded recovery used the user's `maikebing` GCM credential only in process memory, verified release/tag/source and GitHub asset hashes, and uploaded only the missing originals. The failed job alone was rerun and passed; published assets were not rebuilt, replaced or retagged. GitHub asset IDs, digests, sizes, creation/update timestamps and release publication metadata for v0.3.0/v0.2.0 match the protected snapshots; both hosts retain their original annotated tag objects and peeled commits.

The successful [automatic WinGet workflow](https://github.com/IoTSharp/Cordonix/actions/runs/42207184901) verified the published Windows archive and submitted [0.3.1 PR #472267](https://github.com/microsoft/winget-pkgs/pull/472267). Microsoft installation validation, review and catalog indexing remain independent gates. The older #472173 now has `Needs-Attention`, retaining `Validation-Defender-Error`; no maintainer response or rerun was observed after the authorized report. This is an escalated investigation, not a corrected/passing Defender result.

Ignored evidence under `build/patch-v0.3.1/` includes `acceptance-local-final.json`, `acceptance-release.json`, `release-readback/receipt.json`, `release-signature-v0.3.1.json`, Windows/Linux `*-public-info.json`, `*-public-mcp.log`, `*-public-regressions.json` and `public-pre-epoch.json`. The connected desktop runtime remains 0.3.0; installed-client adoption and Windows Authenticode remain separate. This follow-up records completed delivery after the immutable release tag.

## Capability gaps batch (2026-11-06, Asia/Shanghai)

### 0.3.0 publication acceptance

[PR #1](https://github.com/IoTSharp/Cordonix/pull/1) merged implementation commit `6ab2c404e2d806defa5130ef31ae2808790e8a9f` as `5b4363005b5bba94b38388d75cae6af33f1b4c0e`. Tag `v0.3.0` resolves to that merge commit on GitHub and Gitee. The feature-head push/PR CI, merged-main CI and tag CI all pass on Windows/Linux. The [tagged release workflow](https://github.com/IoTSharp/Cordonix/actions/runs/42183576083) completed successfully on attempt 3; both builds, package/SPDX/reproducibility/install gates, OIDC signing, source mirror and both release publications pass.

Releases: [GitHub v0.3.0](https://github.com/IoTSharp/Cordonix/releases/tag/v0.3.0) / [Gitee v0.3.0](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.3.0). Readback downloaded 24 files: all 12 uploaded assets are byte-identical between hosts, and all four downloaded archive checksums pass. Four original archives pass the existing independent Sigstore runner with exact repository, release workflow, source SHA, tag, GitHub-hosted runner, OIDC issuer and SLSA predicate policy; four altered copies are rejected. Verifier-owned processes and altered fixtures are cleaned up. Official SPDX schema checks passed in the tagged workflow. Published v0.2.0 retains its original 12 GitHub asset digests and publication timestamp.

| Public package readback | Windows x64 | Linux x64 |
|---|---|---|
| Version / source | 0.3.0 / clean `5b43630` | 0.3.0 / clean `5b43630` |
| MCP tools / real protocol checks | 34 / 165 passed | 34 / 166 passed on WSL Ubuntu ext4 |
| Archive SHA-256 | `67119af4030deaae73d7cc4b8e307d86451f73073c702a23d3d4ca1400f74e82` | `419a9215354c01030c1d426a4849772c4eef5c2b6fb2cfff289429687331c74f` |
| Executable SHA-256 | `adc839415aea9819bb5d504ac5d1afdb8639cb1be72ad92cb3d79dfa18779ada` | `c69d7b033215b30a779d7009b3c13f53789da2b98446d65585f74f30e4bc597f` |

The first two Gitee upload attempts timed out after 30 seconds. State readback confirmed nine uploaded assets and three missing Windows files. A bounded local recovery used the user's existing `maikebing` GCM credential in process memory, checked the release/tag/commit and downloaded GitHub hashes, then uploaded only the missing original files without replacement. The final CI attempt read back the complete release and passed. A local form-token attempt failed before publication; subsequent release readback preceded the successful header-authenticated upload. Failure logs remain available; no release was rebuilt or retagged.

Ignored receipts remain under `build/capability-gaps-next/`: `acceptance-local.json`, `acceptance-release.json`, `release-readback/receipt.json`, `release-signature-v0.3.0.json`, `windows-public-info.json`, `linux-public-info.json` and `linux-public-mcp.log`. The connected desktop session remains 0.2.0; no shared runtime was replaced. Fresh desktop adoption, Windows Authenticode, broader deployments and unmeasured token/cost/RSS/physical-IO claims retain their separate status. This documentation follow-up records completed publication after the immutable release tag.

### Confirmed 0.3.0 regressions found after publication

The automated review on PR #1 prompted independent checks against the downloaded clean release binaries. The publication and cryptographic gates above remain PASS; they do not close these behavior defects:

- Both platforms: removing inherited PATH and supplying the existing absolute `cdx` candidate returns `io_error`, `checked:0`; explicit candidates are skipped. A missing PATH should act as an empty inherited search list.
- Windows: a real file's modification time was set and read back as `1960-01-01T00:00:00Z`; `stat` reports `modification_time_ns:null` although `-315619200000000000` is representable by its signed-epoch contract.
- POSIX: with `a/link -> b/child`, querying `a/link/../file` reports path `a/file` but the metadata of `b/file`. The real fixture returns size 15 while the returned path identifies a size-1 file.
- POSIX: discovering a real venv's symlinked `bin/python3` selects `/usr/bin/python3.12`; launching that result changes `sys.prefix` from the venv to `/usr`. Physical-path output follows the current schema but breaks the discovery-to-launch workflow for that interpreter.

Linux reproductions and all inputs are retained in `review-repro-linux.json` and the isolated ext4 `build/review-repro-v0.3.0/`; Windows uses `review-no-path.json`, `review-pre-epoch.json`, `review-pre-epoch.txt` and `review-set-time.ps1`. The combined result is `known-regressions.json`. At this historical checkpoint the final-probe cancellation/deadline, normalization-error propagation and legacy Windows executable comments were unverified, and a patch release required user authorization. The user subsequently authorized 0.3.1; its repair and delivery evidence appear above. Published 0.3.0 tags and attachments remain unchanged.

### 0.3.0 local acceptance and delivery candidate

This continuation uses the managed worktree `C:\Users\mysti\.codex\worktrees\capability-gaps-next\Cordonix` on branch `codex/capability-gaps-next`. The original checkout remains unchanged. The candidate adds `stat` and `find_program`, bringing the development MCP schema to 34 tools; it does not replace the retained installed runtime or publish a release.

- Full Windows `eng/test.cmd` and WSL Ubuntu ext4 `eng/test-linux.sh`: PASS, with actual external rg configured. Windows uses MSVC C11 `/W4 /WX`; Linux uses GCC 13.3 with strict warnings. Real MCP fixtures cover all 34 titled tools, stat file/directory/missing/link results, executable discovery and asynchronous discovery cancellation.
- Focused native data/stat/program/file-operation/file-discovery checks pass on both platforms. The stat corpus includes Unicode/spaces, actual links, cancellation and an extended POSIX timestamp. The discovery corpus includes duplicate removal, serialized output budgets and an original-path `missing/../program` regression.
- MSVC `/analyze /W4 /WX`: PASS for data query, stat, program discovery, operation dispatch and tool schemas, without suppressions. Windows ASan and Linux ASan+UBSan with leak detection pass the three changed feature harnesses.
- C6001 reproduction and repair remain under `build/capability-gaps-next/msvc-c6001/`. New regressions preserve explicit unavailable timestamps and actual POSIX traversal; both tools are registered in the asynchronous MCP worker lists.
- Both package manifests include the two new contracts; package gates exercise stat and executable discovery under extracted Unicode paths and validate deterministic archives, relative links and SPDX hashes. Counts are 61 payload files, 63 SPDX file entries and 64 archive files/relationships.
- Local receipts and source hashes belong to ignored `build/capability-gaps-next/`. Linux uses an isolated, byte-checked ext4 source copy at `/home/maikebing/cordonix-capability-gaps-next-20261106`; the Windows worktree `.git` path is not usable directly by Linux Git. The pinned external Linux rg archive matches the repository's existing reviewed checksum.
- At this local acceptance checkpoint, Git delivery, remote CI, signing and dual-host publication are subsequent gates. Installed-runtime replacement and fresh desktop adoption remain separate. No dependency or shared-service change was introduced.

| Current local gate | Windows | Linux ext4 |
|---|---|---|
| Data / stat / program discovery | 53/53, 15/15, 16/16 | 55/55, 16/16, 17/17 |
| Regular-file operations / real-rg discovery | 36/36, 18/18 | 39/39, 21/21 |
| Real MCP stdio | 165/165 | 166/166 |
| Git/rg adapters | 26/26 | 29/29 |
| ASan / ASan+UBSan | All three changed feature harnesses PASS | All three changed feature harnesses PASS, leak detection enabled |
| Portable package | PASS, Unicode-path tool readback and deterministic ZIP | PASS, 501 checks and deterministic tar.gz |
| Official SPDX 2.3 schema | PASS | PASS |

The Linux asynchronous-cancellation test initially stopped at the harness's 16 KiB single-write limit before a product call. It now uses the existing bounded chunked writer; the preserved failure is `linux-async-harness-before.log` and the full rerun passes. All 35 changed/new text files pass strict UTF-8, no-NUL and byte-roundtrip checks; `git diff --check` passes. Existing desktop MCP remains the retained 0.2.0 session; no shared process was restarted. The published v0.2.0 release is retained and the authorized new release version is 0.3.0.

### Historical 0.2.0 wave


The user explicitly authorized implementation with multiple agents after the skill/session audit. This batch runs in the attached `capability-gaps` worktree at base `8f0cd5851d7836558ef57a23112d3e327509ab0a`, preserving the original checkout's concurrent MCP-semantics work. Three workers owned structured data, regular-file operations and rg discovery; the coordinator owns shared schemas, dispatch, build/test/package wiring and root documentation. Cross-review found no blocking issue; native gates subsequently exposed and corrected actual platform/test issues. The user subsequently authorized commit, push, merge to main and a new release, and requested complete MCP descriptions and client-discovery guidance. Implementation commit `0e10f19` was pushed and its remote SHA verified. Merge commit `a946988` integrates main's `92498a9` MCP argument/error semantics with all five new async tools. The delivery candidate is v0.2.0; tag publication and dual-host readback remain the subsequent delivery steps. Installation replacement and shared-service shutdown are outside this batch.

The preceding v0.2.0 wave added five development tools (32 total): `data_query`, `find_files`, `hash_file`, `copy_file`, `move_file`. This continuation adds `stat` and `find_program` as described above. See [batch scope and evidence](docs/capability-gaps-20261106.zh-CN.md) and the linked contracts for precise bounds, encoding/number handling, scan completeness, metadata and publication outcomes. No new core dependency was added.

Final delivery-source gates pass with the expanded schema descriptions: Windows data 53/53, file operations 36/36, discovery 18/18, real MCP 158/158, Git/rg 26/26 and phone session 32/32; Linux ext4 data 55/55, file operations 39/39, discovery 21/21, real MCP 158/158 and Git/rg 29/29. Full gate receipts are `windows-delivery-gate-v2.log` and `linux-delivery-gate-v2.log`. Both portable-package gates pass with 59 payload files, 61 SPDX file entries and 62 archive entries/relationships; the final documentation package refresh checks 480 Linux assertions (`linux-delivery-package-v3.log`). The first expanded data-query schema exceeded ISO C11's 4095-byte string guarantee and failed strict GCC compilation. Descriptions were shortened, detailed guidance retained in documents, and all three providers then passed `-std=c11 -Wall -Wextra -Werror -pedantic`; no compiler check was relaxed. C6001 was open at that checkpoint; the 0.3.0 analysis result above supersedes it.

The packaged [tool guide](docs/mcp-tool-guide.md) documents selection, exact arguments, completeness/publication flags, platform limits, filtering and fresh-client verification. All five tools' input properties have descriptions with actual-schema test coverage. The previous `examples/codex-config.toml` fixed allow-list hid new tools; the example now omits that optional list and uses stable launch paths. Existing deliberate user filters require individual review. A bounded official Codex schema readback confirmed the filter fields, but did not capture the complete upstream schema or prove desktop UI refresh behavior.

Fresh ephemeral Codex CLI evidence (`codex-adoption-configured/events.jsonl`) confirms four successful real tool calls against the development binary: `tool_info`, inline CSV `data_query` with count 2 and `scan_complete=true`, README `hash_file`, and `find_files` with a completed scan and a three-item page. Its tool-info revision was `a946988`, dirty development source. The client did not produce a final completion before the 150-second owner deadline and was terminated with only its own descendants; this is successful tool invocation evidence, not a normally completed CLI session. Earlier isolated-config attempts failed provider connectivity/authentication before calls and are retained separately. The existing desktop connection remains independently 0.1.0 / clean `6bf1e14` / 24 tools; it was not replaced.

The following local-acceptance receipts predate the final documentation/schema additions and are retained as historical evidence, including sanitizer results and initial package counts.

Final Windows `eng\test.cmd` passes (exit 0, `build/capability-gaps/windows-final-gate-v2.log`): data 52/52, file operations 35/35, discovery 17/17, real MCP 155/155, Git/rg adapters 26/26 and PowerShell 16/16. The preceding complete run failed the existing 60 ms ANCS discovery-backoff fixture (31/32); that failure remains in `windows-final-gate.log`. The unchanged full rerun passes 32/32 phone-session checks. No phone code or fixture was changed.

Latest-source Linux ext4 `eng/test-linux.sh` passes (exit 0, `linux-final-gate.log`): data 54/54, file operations 38/38, discovery 20/20, real MCP 155/155 and Git/rg adapters 29/29. Windows AddressSanitizer passes the three new harnesses (52/35/17); Linux ASan+UBSan passes them (54/38/20), with file operations rerun after the metadata change. Current drvfs focused tests pass data 54/54, file operations 39/39 and discovery 19/19 plus one explicit NOT_RUN: that filesystem maps the invalid-byte filename fixture, while ext4 tests the real encoding-error path. Drvfs also rejects atomic no-replace moves and rounds timestamps despite successful setters. Copy now reports `metadata_checked` and `metadata_preserved` from actual readback of the documented fields.

The historical v0.2.0 receipt left MSVC C6001 at `data_query.c` group-value cleanup open. The current continuation repairs that path with explicit slot allocation/initialization and bounded cleanup; the current `/analyze /W4 /WX` result is PASS and the original/fixed diagnostics remain under `build/capability-gaps-next/msvc-c6001/`.

Both portable-package gates pass with 57 payload files, 59 SPDX file entries and 60 archive entries/relationships. Windows checks deterministic ZIP/Unicode extraction, relative document links and both packaged query examples; Linux passes 454 checks. Final receipts are `windows-package-final.log` and `linux-package-final-verified.log`. Signature, release publication, installation replacement and fresh installed-client adoption are NOT_RUN; the connected retained runtime still exposes its original 24 tools. All 39 changed/new text files pass strict UTF-8/NUL/round-trip verification and `git diff --check` passes. Native memory documents were committed to disk and closed before builds.

Ignored receipts belong to `build/capability-gaps/`. The managed Windows worktree's `.git` file cannot be consumed directly by WSL Git, so Linux validation uses a byte-checked isolated ext4 checkout of the task source (277 files). The main Linux gate source manifest is `434bf7800ac0f16486a31c0bbdb5cee43723a4e336e4d20c2781b5d8c6b2021f`. Package preparation retains the source bytes and matches the source checkout's local `core.filemode=false` / `core.autocrlf=false`; the initial Linux package failure on more than 100 synthetic permission changes is preserved. Final package preparation refreshes only task-source bytes and documentation. Test ripgrep is checksum-verified and remains under ignored build paths; no system tool, installed MCP, unrelated process or original-checkout edit was replaced.

## CDX-11E and deferred follow-ups (2026-11-06, Asia/Shanghai)

The first practical MCP compatibility slice is now implemented in the Windows and POSIX stdio adapters. `tools/call` validates the request envelope before dispatch: `params` must be an object, `name` must be a registered tool string, and `arguments` must be absent or an object. Unknown tools and malformed calls return JSON-RPC `-32602`. Deterministic operation failures add outer `isError: true` while preserving the inner operation JSON and status; partial, preview, no-match, unsupported-platform and unknown-outcome results stay text results so their domain evidence remains available. The real stdio fixture covers unknown-tool, argument-type and domain-validation cases on both binaries.

Validation is complete for the current tree: `eng\build.cmd` and `eng\test.cmd` pass on Windows, including 148/148 MCP checks; `eng/test-linux.sh` passes in WSL, including 148/148 MCP checks and 17/17 Git adapter checks. Native Linux ripgrep checks are explicitly `NOT_RUN` because no `rg` is installed. `git diff --check` and strict UTF-8/NUL/round-trip checks remain required before delivery.

The earlier CDX-11B2 decision deferred resumable snapshot listings and grouped context: the available activity receipts showed discovery frequency but no real `truncated=true` directory/search result, continuation failure or repeated-context task. The separately authorized capability-gap batch above adds bounded rg file discovery with offset pages and a fresh scan per call; stable cursors and grouped context remain deferred. Reopen those slices after one of the concrete observations is captured.

CDX-12A is deferred. The current terminal lifecycle already supplies one active worker, bounded timeout/cancellation, EOF cleanup and explicit unknown outcomes. No client deadline mismatch requiring cross-request status/output has been demonstrated. Reopen when a bounded real task outlives a client call or requires reconnectable output, then compare the official Tasks contract against the existing cleanup behavior before adding state.

## Native screenshots (2026-11-06, Asia/Shanghai)

The user requested investigation of the WinForms demo chat's screenshot failures and completion of a missing screenshot tool. Read-only review of chat `01a1ac8f-af09-7452-98e3-8986ec22f6b2` found repeated `CS1069` compilation errors: the subsequent `Add-Type` compilation did not receive `System.Drawing.Common` references. The command still printed a desired PNG path after failing. No screenshot was needed to identify that logged cause.

Added native Windows C11 `screenshot` capture/listing with system GDI/WIC, typed targets/methods, pointer-safe string handles, physical pixels, new-file PNG publication and the existing bounded process runner. Capturing/encoding runs in an owned child; the parent publishes only completed PNG bytes. There is no PowerShell/.NET capture dependency, automatic method fallback or UI focus/minimize action. [Contract, limits and example](docs/native-screenshot.md). Linux explicitly returns `not_supported`. Development exposes 27 tools; the retained installed 0.1.0 session still has its original schema.

Owned changes are screenshot C API/platform/protocol source, CLI worker/async dispatch, tool registration/summary, Windows/Linux build and test wiring, native/MCP fixtures, screenshot documentation/example and the corresponding root-document/package additions. Pre-existing first-wave changes were preserved. Another chat committed that first-wave work during this task, moving `main` from `92aba4f` to `2812734`. At local acceptance this screenshot batch was uncommitted; the user subsequently authorized its commit and push. No installation, release publication, message to the other chat or shared-service shutdown was performed.

Native screenshot checks pass 26/26, including independent PNG decoding and pixels from an occluded target, path/collision handling and deterministic blocked-child timeout/cancellation cleanup. The blocked child is an explicit test-executable fixture, not a claim that this host's `PrintWindow` blocked on the fixture application. Real Windows MCP checks pass 145/145, including capture and asynchronous cancellation. The tool list is 34331 UTF-8 bytes; the demonstrated 32 KiB test-client truncation was repaired by raising its bounded buffer/read loop to 64 KiB. Linux `eng/test-linux.sh` passes, including 145/145 MCP checks and the screenshot `not_supported` boundary; its missing native ripgrep remains NOT_RUN and Git passes 17/17.

Final `eng\test.cmd` passes (exit 0, `build/screenshot/windows-verified-gate.log`), including 26/26 native screenshot checks, 145/145 MCP checks, 15/15 Git-only adapter checks and 16/16 PowerShell checks. Because ripgrep is absent from the gate's PATH, a separate run of the unchanged adapter workflow with the known Codex-bundled rg passes 26/26 Git/rg checks; its temp fixture remains outside the source checkout. An intervening rerun failed the pre-existing 60 ms ANCS discovery-deadline fixture; unchanged focused tests pass 32/32 and the final complete rerun passes. The failed run remains in `windows-final-gate.log`; no phone code or test was changed. New screenshot core/protocol MSVC `/analyze /WX` passes after moving a reported 128 KiB stack buffer to bounded heap storage. Only SDK-header annotation warning C28253 is disabled for that analysis invocation; initial diagnostics and the analysis command are retained. AddressSanitizer passes 26/26 (`analysis.log`, `asan-build.log`, `asan.log`). Both package gates pass with 52 payload / 54 SPDX / 55 archive entries; Windows verifies extracted Unicode paths and linked documents, and Linux passes 414 checks. Signature/publication/installation/fresh Codex app adoption are NOT_RUN. All 28 changed files pass strict UTF-8/NUL/round-trip checks; `git diff --check` passes. Native memory documents were committed to disk and closed before builds. Ignored receipts/fixtures belong to `build/screenshot/`; existing MCP processes and the demo chat remain with their lifecycle owners.

## First-wave local acceptance (2026-11-06, Asia/Shanghai)

Continued the authorized three-stage program from `main` at `92aba4f83360d345f8da67cce3394c9a7902c4e3`, preserving the existing five root-document edits and two planning documents. Three disjoint workers implemented HTTP representation, batch reads and independent acceptance; cross-review preceded final gates. No commit, push, release, installation replacement, new dependency, device access or production action was performed. This closes the stated local first-wave slices, not the entire three-stage program.

- CDX-11A: HTTP `representation=both|text|base64` keeps the old default and strict decoding/outcome fields. Failed text decoding retains Base64 in the same response without network replay. [Contract and decision](docs/native-http.md).
- CDX-11B1: Windows/Linux `read_files` validates 1–32 items before opening files, shares a deadline/cancellation signal and preserves ordered successful/error/`not_run` results. Returned text defaults to 1 MiB (maximum 4 MiB); JSON-quoted result content is capped at 4 MiB under the unchanged global 8 MiB capacity. These are output budgets, not disk-IO budgets. One existing decoder/document is live at a time; source loading can still reach 8 MiB and synchronous IO is not forcibly interrupted. [Contract, alternatives and memory bounds](docs/batch-read.md).
- Independent review reproduced an ext4 regression in the first batch draft: lexical normalization changed `missing/../present` from `not_found` to success and changed the file reached through `link/../present`. The repair opens the validated original path. Before-repair evidence is `cdx11a/posix-path-parity-before.json`; final Linux normal and sanitizer acceptance exercise both cases on ext4 `/tmp`.
- CDX-11D: built CLI/MCP exposes 26 titled tools; the retained installed MCP is separately 0.1.0 / clean `6bf1e14` / 24 tools. Both package manifests now include missing README-linked documentation, call summaries, batch/audit docs and the batch example. Development payload/SPDX/archive counts are 50/52/53; old 0.1.0 counts remain historical. Package tests check relative Markdown file targets and run a rebased batch example from the extracted Unicode/space path.
- CDX-11E: official HTTP readback confirms latest redirects to `2026-07-28`; overview/versioning and legacy lifecycle/tools specifications are retained as `coordinator/mcp-*.json`. Text-only output is supported by the declared legacy contract; changing the version string does not implement modern request negotiation. Outer `isError`/unknown-tool mapping is an open gap. No protocol migration was made. The local Python environment has no `mcp` SDK; no dependency was installed. See [compatibility audit](docs/mcp-compatibility.md).

| Current-tree gate | Result / evidence under `build/three-stage-20261105/` |
|---|---|
| Windows `eng/test.cmd` | PASS, exit 0; 140 real MCP checks, 26 Git/rg checks and existing native/encoding/process/phone/PowerShell suites; `coordinator/windows-final.log` |
| Linux `eng/test-linux.sh` | PASS, exit 0; 143 real MCP checks and 17 Git checks; native Linux rg is absent and explicitly NOT_RUN; `coordinator/linux-final.log` |
| Existing ext4 gate | PASS, 14 checks including metadata policy and EOF cleanup; `coordinator/linux-ext4.json` |
| Independent three-round MCP corpus | Windows 25/25 cases, 725 predicates; Linux 15/15 cases, 292 predicates; `cdx11c/candidate-v6{,-linux}.json` |
| HTTP/proxy/TLS protocol fixture | PASS, 71/71 on normal and ASan clients; `coordinator/http-final.json`, `coordinator/http-asan.log` |
| MSVC static analysis | PASS with `/analyze /W4 /WX` for operations, HTTP, schema and Windows CLI; `coordinator/analyze.log` |
| Sanitizers | Windows ASan same 25 cases/725 predicates; Linux ASan/UBSan with leak detection same 15/292 on ext4; `coordinator/{windows,linux}-asan-v6.json` |
| Portable packages | Windows and Linux PASS, repeat-package hashes equal, 50 payload/52 SPDX records, relative links and batch example checked; final counts and receipts in `coordinator/` |

The coordinator independently re-parsed 700 archived response frames across the four normal/sanitizer receipts, checking raw hashes, response IDs, byte counts, exact inner JSON, current source/harness/binary hashes and all verdicts; `coordinator/independent-audit.json` records that check. Final normal Windows binary SHA-256: `209c62aa4e10d5bdca558af8734700d4e7c94d29e64d384a485241466256f953`; Linux: `e1eecac4bf57bf757757d70ce596d79ca168f514009994879340a87bc4b4edff`. Both report dirty `0.1.0-dev` builds of the retained base revision. Final harness SHA-256: `329bd929895224d3d04204d3f8f199419987be18c355b1dc7ce0b653ca6e2cf9`. CI now runs the independent corpus separately from native gates; remote CI is NOT_RUN for this uncommitted work.

Measurements do not support a universal output reduction. For six ordinary files (91 selected UTF-8 bytes), Windows calls drop 6→1 while full MCP bytes rise 2,985–2,993→3,462–3,463. Linux likewise rises 2,979–2,987→3,048–3,049. For a fixed 54,000-byte valid UTF-8 HTTP body, both→text decreases full MCP bytes 169,036→97,015 (about 42.6%) while preserving the body. Invalid text keeps Base64 and has no meaningful reduction. The 32-file maximum case retains three bodies, one output-limit and 28 not-run states; its smaller output is not a lossless saving. Tokens, provider usage/cost, RSS and physical IO remain NOT_MEASURED; three rounds do not establish statistical significance. Reproduction and per-round metrics are in `tests/acceptance/three_stage_baseline.md`.

Earlier observations are retained: stale 19-tool baseline receipts are OBSERVATION; v2 is a harness-argument failure before product calls; v3 exposes a code-shaped test path; v4 is INTERIM with missing oracles; v5 rejects a valid timed-out current item because its oracle was too strict. The first sanitizer attempt has the same Windows oracle failure and a Linux receipt-directory collision before product launch. None is final acceptance. Corrected v6 requires normal exit zero, no forced termination, unchanged fixtures/source/binary and completed fixture cleanup. Cordonix native tools were actually used for reads, searches, Git status, encoding checks, bounded native execution and official HTTP retrieval; `.cmd`/WSL entry points use the existing terminal after the installed runtime's pre-start rejection.

Next gated work is CDX-11E's explicit error classification and actual client compatibility, including comparison with the official Tasks extension before CDX-12A background-job design. CDX-11B2 and stages two/three remain planned; they are not claimed complete or implemented without task/engine evidence. Installed-client adoption, remote CI, release/signing, physical/deployed-device coverage and model-cost measurements remain separate. Final source/encoding/package receipts and task-owned cleanup are recorded under `coordinator/`; no in-memory document is left dirty.

## Evidence-led three-stage implementation handoff (2026-11-05)

The user authorized putting the assessment into the roadmap, creating one new implementation chat and starting multiple agents, with real end-to-end closure. The user's additional instruction is to decide independently from facts, data, algorithms and business tasks rather than agree with every suggested feature. The active CDX-11/12/13 program is in ROADMAP and `docs/implementation-plan-2026-11-05.zh-CN.md`; the dated competitive assessment remains evidence input, not a mandatory architecture.

- Baseline reconciled: fetched origin/main and fast-forwarded from `494f609` to `92aba4f83360d345f8da67cce3394c9a7902c4e3`, preserving the untracked assessment. The merge's verbose output exceeded its capture budget, so its exit was unknown; no mutation was retried. Subsequent git_status confirmed HEAD=origin/main=`92aba4f` and `git diff --quiet HEAD --` exited 0. The only pre-planning dirty path was the assessment. Installed MCP is independently verified as 0.1.0 / clean `6bf1e14` / 24 tools; source has 25 including existing directory creation.
- Planning ownership: ROADMAP, this HANDOFF, CHANGELOG, README/README.zh-CN navigation, the implementation plan and the assessment's dated follow-up. No implementation is claimed by this planning entry; the new implementation coordinator owns these shared files after dispatch. Preserve the earlier directory/communication/phone features and historical receipts.
- First wave: three disjoint workers for optional HTTP output representation (CDX-11A), bounded batch reads (CDX-11B1), and reproducible baseline/independent acceptance (CDX-11C). Coordinator verifies capabilities/protocol assumptions, owns shared CLI/schema/build/stdio wiring and runs final combined gates serially. Stage two and three follow documented dependencies and business-value checks; not every speculative capability is automatically implemented.
- Independent source review supports that scope. Batch reads must enter both CLI worker dispatch paths to receive real MCP cancellation; their aggregate budget must include result serialization and the outer MCP text escaping under the existing 8 MiB JSON limit. Exercise quote/backslash/newline-heavy files. Reuse the existing reader and benchmark fixtures; preserve raw bytes and outcome states in HTTP. These are evidence-backed correctness requirements, not new speculative defenses.
- Decisions must include the reproduction, existing alternative, algorithm/cost, compatibility, acceptance and disconfirming evidence. Bytes, tokenizer counts, provider usage, elapsed time and task success are different metrics. The assessment's 30%/20% suggestions are not locked performance gates or measured results.
- Required code delivery gates: current-tree Windows `eng/test.cmd`, applicable Linux/rg/ext4 checks, real changed-protocol fixtures, independent fresh CLI/MCP readback, relevant package/example checks and truthful document updates. `/analyze`/sanitizer use existing toolchain support. Prior PASS counts are historical; source/test/package/install/release states remain separate.
- New work is local implementation/validation only. No commit/push/tag/release, installed-server replacement, production changes or device actions are authorized by this planning handoff. New dependencies or speculative defenses follow AGENTS; finish unrelated authorized work instead of treating one blocked item as the whole project. No task-owned persistent process or in-memory dirty document was created by planning.

Planning validation: all seven owned Markdown files passed strict UTF-8/no-NUL/byte-roundtrip verification; the 15 roadmap IDs are unique and all occur in the implementation plan; new README navigation resolves to the existing plan and roadmap heading; `git diff --check` exited 0. Git status showed only the five owned root-document edits and the two untracked assessment/plan files. No C build was run for this documentation-only change. The creation result in the originating chat identifies the new chat; its coordinator should record its own identity and implementation evidence here after accepting ownership. No parent writes to these shared files are planned after dispatch.

## Native directory creation for the next release (2026-11-04)

The user authorized implementing the missing directory operation and explicitly reserved publication for the next version. The local baseline is clean `main` at `f9bbf652f70d86b04a628b022c72b50a5a278497`. After local acceptance, the user explicitly authorized committing and pushing the 20 owned paths to `origin/main` on 2026-11-04; all 20 matched the saved validation hashes before this delivery-note update. No tag, version bump, release publication or installed-runtime switch is part of this batch. Current builds report `0.1.0-dev`; the retained installed MCP connection still reports 0.0.5.

The first push, `158e6a2`, exposed a Windows Server 2022 difference in [CI 41802155114](https://github.com/IoTSharp/Cordonix/actions/runs/41802155114): the file-ancestor directory check failed while all Linux steps passed, including native rg, ext4, packaging, SPDX, reproducibility and installation. Parent candidates retained a trailing separator that can obscure a file entry on older Windows. The follow-up removes that separator before probing while preserving drive roots, and adds status/native-error/count output on a failed native assertion. The Windows full gate and Linux 22-check native fixture are rerun after this repair; exact-commit remote completion is reconciled separately. The original remote failure log is retained under `build/directory-create-20261104/ci-first-windows-failure.log`.

- Added `create_directory` to the native C API, CLI, MCP schema and cancellable Windows/POSIX worker. The development surface now has 25 tools, preserving the existing query result structure and old enum values. `path` is absolute/literal, `parents` and `exist_ok` default false, and `timeout_ms` defaults 5000 with a 1..60000 bound. Windows calls `CreateDirectoryW`; POSIX calls `mkdir` with 0777 subject to umask. No dependency or interpreter fallback was added.
- A successful call returns the normalized absolute path, `type=directory`, leaf `created` and total `directories_created`. Existing directories are accepted only with `exist_ok`; existing files are preserved. Recursive preflight allows at most 256 missing directories. Cancellation/deadline/filesystem failures retain actual creation counts; created parents remain and the operation is not a filesystem transaction. Synchronous OS calls are not forcibly preempted. Existing directory links follow platform behavior; normalization is lexical.
- Windows `eng/test.cmd`: PASS, exit 0, **527 full checks**, including **22** native directory checks, **137** real MCP checks, **28** presentation checks and the existing Git/rg/PowerShell gates. Ubuntu `eng/test-linux.sh`: PASS, exit 0, **421 full checks**, including **22** native directory checks, **140** real MCP checks and **17** Git adapter checks. Pilot checks are excluded. Both MCP gates independently read back 25 titled tools and run 12 new directory checks, including subsequent `resolve_path`/`create_file` use and owned fixture cleanup. Native Linux rg is absent on this PATH and remains NOT_RUN; no tool was installed for this change.
- Windows `/analyze /W4 /WX` passes for the changed platform backend and protocol dispatcher. The broader attempt also reports **C6001 at the unchanged `filesystem.c:8`**; compiling the original HEAD file under the same flags reproduces exactly that warning. Its failed log and baseline proof are retained without suppression or unrelated source edits. Windows AddressSanitizer passes all 22 directory checks. Linux ASan/UBSan/leak detection passes all 22 checks on a real ext4 `/tmp` fixture, which is removed on exit.
- The first Linux gate failed on two test-fixture portability details (a final label without a statement and an unchecked `fread` result). Both are repaired; the first failed log is retained and the complete final gate passes. No runtime mutation was retried after an unknown result.
- The rebuilt Windows CLI ran the original ensure-directory request against the user's existing `tolnsd-center-query-20261104` path and returned `status=ok`, `created=false`, count 0 and the absolute path. This confirms the original workflow without changing that existing directory. Evidence is under ignored `build/directory-create-20261104/`; final logs, original request and `receipt.json` are retained. Temporary validation runners, baseline source and sanitizer scratch outputs are removed after verification; native fixtures and owned process cleanup pass.

README (both languages), ROADMAP, CHANGELOG and quality-gate notes describe the next-release contract. Remote CI completion, portable package validation, next-version publication and fresh installed-client adoption remain separate gates; published v0.1.0 remains unchanged.

## Formal 0.1.0 release (2026-11-04)

Publication complete: [GitHub](https://github.com/IoTSharp/Cordonix/releases/tag/v0.1.0) and [Gitee](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.1.0). The immutable annotated tag object is `5f186eded3150f5665ea84102603a661fed8cd95`, resolving to clean source `6bf1e14f7c730770799a7ea619f373d86981bf73` on both hosts. Tagged workflow [41766188584](https://github.com/IoTSharp/Cordonix/actions/runs/41766188584) passes every job and step, including both platform gates, signing and dual publication. GitHub latest returns v0.1.0 with draft/prerelease both false.

- All 12 uploaded assets were independently downloaded from each public host and have identical SHA-256. Gitee also lists its two automatic source archives; those are separate from the 12 uploaded release assets. Both archives match their checksum, all 34 payload hashes and clean embedded/package source metadata.
- Exact-tag OIDC policy verification passes for all four host/platform archive copies; all four single-byte tampered copies are rejected. Temporary tamper files and verifier process trees are cleaned. Windows archive SHA-256: `d79e7a6ced8b649adf469ff99d325b45aff4e02996ac916d4cf07c9559738e1d`; Linux archive: `91b20c9099d8f00a0b952d98da52dbd3e285b6fd207ae9bb06e0507b15b6ed5a`.
- Downloaded Windows and Ubuntu binaries both report 0.1.0, C11, source `6bf1e14`, clean build, all 24 MCP tools and a successful actual disk read. The public Windows executable passes HTTP 26, network 38, SSH 27, SSH-proxy 6 and SFTP 11 real protocol checks; all fixture cleanup reports pass.
- WinGet workflow [41766665860](https://github.com/IoTSharp/Cordonix/actions/runs/41766665860) succeeds and submits [microsoft/winget-pkgs#470229](https://github.com/microsoft/winget-pkgs/pull/470229). PR/manifest/URL/domain/policy/catalog/scanner checks pass; installation validation is in progress and final community merge/indexing remains pending. This is separate from the completed GitHub/Gitee release.
- Full local receipt: `build/release-010-20261104-receipt.json`; original public downloads and their receipt are in `build/release-010-20261104-public-v2/`; signature/tamper proof is `build/release-010-20261104-attestation.json`. The first public readback incorrectly counted Gitee's automatic source archives as uploads; its failed receipt is retained and the corrected read-only acceptance passes. No release mutation was repeated.

The user explicitly authorized the formal v0.1.0 release after the main integration was pushed and exact-source CI [41763704826](https://github.com/IoTSharp/Cordonix/actions/runs/41763704826) passed every Windows/Linux step. This release freezes the existing implementation, dates the changelog and corrects package inventory guidance; no new runtime behavior is added in this preparation commit.

The existing tagged workflow builds clean version 0.1.0 binaries, validates native/MCP/package/SPDX/reproducibility/install gates, issues GitHub OIDC provenance bundles and publishes identical original assets to GitHub/Gitee. Public downloads, digest comparison, exact-tag signature verification and tamper rejection are checked after the workflow. These gates do not establish Windows Authenticode, physical serial, deployed-bastion compatibility or fresh installed-client adoption. WinGet submission runs separately and community acceptance remains external.

## Main integration and release assessment (2026-11-04)

The user authorized committing and pushing the current work, and asked whether a new release is warranted. The local presentation commit and native communication work are integrated with GitHub main `494f609`, including the released phone/PowerShell behavior and WinGet follow-up. Earlier no-commit/no-push notes below describe their original batches.

- The combined MCP surface has 24 tools. The published v0.0.5 `query_processes` schema (`name`, `command_contains`, `max_entries`) is preserved; the separate native C query library and its 19 real checks are retained. MCP checks independently compare the original command line and exact JSON creation-time integer with Windows.
- Windows `eng/test.cmd`: PASS, exit 0, 492 full checks including 125 MCP, 98 phone/session, 19 native C query, 26 Git/rg and 12 PowerShell checks. Ubuntu `eng/test-linux.sh`: PASS, exit 0, 386 full checks including 128 MCP and 17 Git adapter checks; native Linux rg is NOT_RUN on this PATH and remains required in remote CI. Pilot checks are excluded from these totals.
- Real native protocol fixtures: HTTP 26/26, TCP/Telnet/MQTT 38/38, SSH 27/27, SSH via proxies 6/6 and SFTP 11/11, with cleanup reported complete. Both portable package gates pass at `0.1.0-dev`, with 34 payload and 36 SPDX file records; Windows repeat-package SHA and Linux 202 package checks pass. These local packages are unsigned development artifacts.
- Latest public release verified during this task: v0.0.5. Recommend v0.1.0 for the five added communication tools, default local proxy evaluation and per-call summaries. Tagged signing/publication and installed-client adoption are separate gates; no release tag or published package is created by this commit/push assessment. Physical serial and deployed bastion/broker acceptance remain NOT_RUN; new communication backends remain Windows only.
- Local receipt: `build/delivery-20261104-acceptance.json`. The first combined Windows run exposed a test executable-name collision; the native C query test now has its own filename, preserving its literal process-name fixture and the released protocol suite. The earlier failed log is retained. Task-owned fixture processes, temporary credentials and mappings are cleaned by their owners; build receipts/packages stay ignored.

## Default local proxy evaluation (2026-11-04)

The user explicitly requested automatic evaluation of localhost 7890 and 1080 when network connectivity fails across built-in connection types. The shared C/Winsock transport tries direct first, probes both candidates, verifies HTTP CONNECT/SOCKS5 and returns one socket before business dispatch. SSH/SFTP first hops and TCP/Telnet/MQTT use it directly; WinHTTP uses a bounded one-client native bridge for CONNECT/SOCKS routes. No dependency, external client, daemon, global route cache, system proxy/environment/trust change, commit, publication or installed-runtime switch was introduced.

- Default/empty proxy is auto; direct opts out; explicit local proxy selects a protocol/endpoint. All attempts share the original absolute deadline and cancellation. Connected transport/protocol errors, HTTP statuses and target TLS/host-key/authentication failures do not trigger application replay. HTTP also checks final native send/connection/TLS snapshots before fallback. Native candidate port overrides exist only for library fixtures, not MCP; default MCP ports are fixed 7890/1080.
- WinHTTP intrinsically bypasses proxies for loopback destination URLs. Auto keeps those targets local/direct; explicit proxy returns NOT_SUPPORTED before tunnel creation. Proxy endpoints themselves remain localhost. Serial COM is local and unchanged. Linux network/proxy backends remain NOT_SUPPORTED.
- Final Windows eng/test.cmd: PASS, 365 (115 MCP). Final Ubuntu eng/test-linux.sh: PASS, 309 in Git-only adapter scope (118 MCP); rg NOT_RUN. Parent actual MCP: HTTP 26, network 38, SSH-proxy 6; SFTP 11 and existing SSH 27 regressions PASS. Shared proxy native/ASan 23; HTTP native/ASan 29; network native/ASan 38; parent ASan SSH-proxy 6 + SFTP 11 PASS. All changed protocol cores pass /analyze, with external SDK headers excluded.
- Positive trusted HTTPS over SOCKS 7890 to example.com: HTTP 200, 577 bytes, bridge used, original hostname/system trust, cleanup true. Parent default-auto public read also returns HTTP 200, 577 bytes; direct was healthy, so trace correctly contains no candidate probes. No untrusted certificate was installed or ignored.
- Workers owned disjoint proxy/HTTP/network files; parent owned SSH/SFTP, central wiring and final gates. Independent HTTP bridge review found no demonstrated lifetime/replay/TLS defect; its trusted-HTTPS acceptance gap was closed. Original in-progress compile and WinHTTP loopback reproduction receipts are retained under build/proxy-{transport,http,network,supervisor}-20261104. Preserve all earlier process-query, SSH, communication and presentation dirty state.

## Native communication layer and protocol assessment (2026-11-04)

The user explicitly requested multiple subagents to evaluate/implement built-in protocols and reduce external installation. Three disjoint workers implemented HTTP/HTTPS (WinHTTP), serial (Windows APIs) and TCP/Telnet/MQTT (Winsock); the parent integrated them and added SFTP using existing approved static libssh2. No new runtime dependency was introduced. Scope/deferred FTP decision: `docs/communication-protocols.md`. New MCP/CLI tools: `http`, `serial`, `network`, `sftp` (23 development tools total).

- Final Windows `eng/test.cmd`: PASS, 361 checks including 16 native serial and 111 MCP checks. Final Ubuntu `eng/test-linux.sh`: PASS, 305 in Git-only adapter scope including 114 MCP checks; rg NOT_RUN. New backends remain Windows only; Linux returns NOT_SUPPORTED.
- Parent repeated integrated MCP HTTP 19/19, network 24/24, SFTP 11/11 and SSH 27/27. Worker ASan repeats HTTP 19, network 24, serial 16; parent ASan client repeats all 11 SFTP checks. All communication core/protocol modules pass MSVC /analyze (external SDK headers excluded). Existing Paramiko/crypto/Git Bash are test fixtures only; none was installed or added to runtime dependencies.
- Independent SFTP review found transport loss after exclusive OPEN misreported as known rejection, and cancellation after open leaving local handles. Both are fixed. Fault fixtures prove that a created file with a lost reply remains UNKNOWN; timeout/cancel after open leaves zero per-call session allocations. Original failure and fixture-subsystem cleanup evidence are retained.
- Serial fixtures use task-owned DOS mappings to regular files, preserve zero transmitted bytes and remove the mappings. Physical UART/configuration/modem behavior and deployed server/broker acceptance remain NOT_RUN. MQTT is CONNECT/QoS0 only: no TLS/auth/subscriptions/QoS1/2; sent is not broker/application acceptance.
- System curl is 8.22.0/Schannel and supports FTP/FTPS/MQTT/Telnet but not SFTP. The first integration grew the Windows binary from 458752 to 520704 bytes (61952 bytes); this is one build comparison.
- Preserve existing process-query, SSH and concurrent presentation changes. No commit/push, installation switch, production access or physical-device write is part of this batch. Worker receipts are isolated under build/protocol-{http,serial,network}-20261104; parent receipts/cleanup are under build/protocol-supervisor-20261104.

## Call summaries without an extra model request (2026-11-04)

- Added shared C11 presentation formatting for Windows/Linux MCP. Each tool result carries `_meta["cordonix/summary"]`; a caller-provided `_meta.progressToken` also receives one standard `notifications/progress` message before the operation. String and numeric tokens retain their exact identity. No tool input schema, model-visible business content, CLI `--request` result or execution semantics changed.
- Summaries use existing program/argv/cwd/path/range fields. Known Git/.NET/compiler/search/path-query commands get specific action labels; scripts identify their interpreter and filename, unknown programs retain their executable name, and document-ID-only calls display that ID. Formatting uses fixed buffers and bounded loops, preserves UTF-8 boundaries and does no file inspection, process discovery or model invocation.
- Validation of the isolated staged source tree `c8cbcefabad6b95d6d7ce2c66ba51b271e642fe8`: Windows `eng/test.cmd` passes 316 checks including 27 formatter and 101 MCP checks; Linux `eng/test-linux.sh` passes 296 checks including 27 formatter and 105 MCP checks in Git-only adapter scope (native Linux rg NOT_RUN on this PATH). Receipt: `build/commit-presentation-acceptance-20261104.json`. Earlier combined-worktree gates were 341/301 and remain in `build/presentation-acceptance-20261104.json`. MSVC /analyze and 27 AddressSanitizer formatter checks pass. Three actual disk/directory/path MCP calls return matching progress/result summaries; the disk-read business content is byte-identical to the connected 0.0.5 response. Additional model API requests: zero. Actual Codex collapsed-row rendering and installed-runtime adoption remain NOT_RUN.
- Ownership: presentation header/source/tests, the two CLI wrappers, their build/test wiring, bilingual READMEs, ROADMAP/HANDOFF/CHANGELOG and `docs/call-summaries.md`. Preserve concurrent native process-query/SSH/libssh2 work and the connected 0.0.5 runtime. Only these owned changes are authorized for a local commit; no push or installation is included.

## Native SSH client (2026-11-04)

The user requested a pure C client to replace skill-based connection mechanics and approved static libssh2 as the only new runtime source dependency. New `ssh` MCP/CLI wiring supports direct IP, SSH direct-tcpip jump and configurable interactive PTY target selection. Windows uses CNG and native Generic Credentials; no external SSH, PowerShell, .NET or product helper is launched. Linux explicitly returns `not_supported`. Details and examples are in `docs/native-ssh.md`.

The checkout began on main at `5fe8203` with existing uncommitted process-query sources, protocol/build and bilingual documentation changes. Those changes are preserved. This batch does not migrate product credential vaults, change installed MCP configuration, commit, push, publish or connect to a deployed bastion. Local SSH protocol and full regression results are recorded below after the final gate; no remote or installed-client acceptance is inferred.

- Final Windows `eng/test.cmd`: PASS, exit 0, 339 checks including the concurrent presentation suite and 107 real MCP checks. Final Ubuntu `eng/test-linux.sh`: PASS, exit 0, 299 checks in Git-only adapter scope including 110 MCP checks; Linux rg remains NOT_RUN in this invocation's environment. Linux SSH returns NOT_SUPPORTED.
- The independent loopback SSH fixture passes 27/27 on the ordinary binary and 27/27 on a build with the project's C code instrumented by MSVC AddressSanitizer. The unchanged static libssh2 archive is not sanitizer-instrumented. SSH core/protocol MSVC /analyze passes with external SDK headers excluded; the original SDK C6101 warning is retained.
- ASan reproduced a sequential MCP busy race after the previous response had already been emitted. Both dispatch loops now collect the worker's final response and emit it only after joining the worker; progress notifications and cancellation remain covered by the full gates. No external mutation retry was introduced.
- Windows portable-package verification passes: 24 manifest payloads, 26 SPDX files, matching repeat-package SHA and Unicode extraction/CLI readback. The local package is `0.1.0-dev`, unsigned and unpublished. BSD-3-Clause attribution and license accompany the binary.
- Concurrent presentation sources and tests were added by another chat during this task and remain preserved. One Windows link attempt hit the shared `build/bin/cdx.exe` while the other gate was using it; after that gate exited, the normal gate passed. No foreign process was stopped. Original link and test-fixture cleanup failures remain in `build/ssh-native-20261104/` alongside final receipts.
- Final SSH fixtures report all their processes and threads stopped and remove their temporary Generic Credentials and keys. Build products, package and verification receipts stay ignored. Deployed-bastion compatibility, Ed25519/MFA/agent support, Linux SSH and fresh Codex-client adoption are not claimed.

## Skip/First read guidance (2026-11-04)

- The connected native 0.0.5 runtime (`build_revision=37edb4c13e374b1f4e0bc91e726ccff32d07f08c`, clean release build) already reads all three reported TOLNSD ranges through `read_file`: `start_line=1991,line_count=67`, `61/30` and `291/27`. Each result matches the actual PowerShell 7 `Get-Content | Select-Object -Skip/-First` lines, returns `truncated=false`, and retains the source SHA-256 and mixed line endings.
- Added the explicit `start_line=Skip+1`, `line_count=First` mapping to both MCP read-tool descriptions, their parameter descriptions and bilingual examples. This changes usage guidance; the existing native reader and public fields are unchanged.
- This task owns only these guidance edits in `src/cdx-protocol/tools.c`, both READMEs, ROADMAP, HANDOFF and CHANGELOG. Intake was `main` at `5fe8203b29d0ee773b91fb4555c9c52b7dc0b175` with unrelated process-query/build/test changes already present. Preserve those changes and the existing installed 0.0.5 connection; only these owned changes are included in the local commit; no push, installation or release is included.
- Validation and cleanup receipt: `build/skip-first-acceptance-20261104.json`. The earlier combined-worktree Windows `eng/test.cmd` exited 0 with 307 checks, including 100 real MCP checks, while parallel process-query changes were present. The new build also matched all three source slices through CLI `--request`; fresh MCP `tools/list` returned both updated read-tool descriptions and parameter guidance. Task-owned scripts/request files were removed after verification. The isolated commit gates are recorded above; installed 0.0.5 reads were independently verified.

## Execution compatibility investigation (2026-11-02)

The user reported failed execution in the chat “安装 RAG 反编译 MCP” (`01a195b2-f84d-7441-a9fd-ad63c78c4d83`) and Microsoft Store PowerShell failures. The connected server is 0.0.5 at clean release revision `37edb4c13e374b1f4e0bc91e726ccff32d07f08c`. A read-only saved script was run with the same request through retained installed 0.0.4 and 0.0.5 binaries: the former returns `validation_error`, `win32_error=5`, `pid=0`; the latter completes with exit 0 and verified cleanup. All three local Store paths (package executable and two execution aliases) work through the current connection, preserving Chinese and a literal `$()` string. The old source explicitly checks the MSI path; this is not a package ACL diagnosis.

The historical Ghidra request asked for 600000 ms, but its tool call failed after 300008 ms. The existing release observation records `tool_timeout_sec=300`; the core permits up to 1800000 ms. The source chat checked original processes before switching to a persistent terminal. No analysis workload was rerun during this investigation. Windows PowerShell 5.1 and inline command strings are separate intentional policy rejections.

This follow-up adds execution schema guidance, failure triage and tests for every discovered PowerShell application path (bounded to eight), including script exit failure and timeout cleanup. Windows `eng\test.cmd` exits 0: process 40/40, workspace 36/36, create-file 20/20 (plus 3/3 pilot), JSON 46/46, edge cases 25/25, real MCP 106/106, phone 66/66, phone session 32/32, PowerShell 16/16 and process query 2/2. The build environment omitted rg from PATH, so the adapter step initially covered Git only; rerunning the existing adapter script through Cordonix with the inherited installed rg path passed 26/26 Git/rg checks (plus 2/2 pilot). A separate initialize/tools-list probe of the newly built binary confirms the updated execution description, child-timeout guidance and 30000 ms default. Eight changed files pass strict UTF-8 round-trip verification and `git diff --check` is clean. PowerShell receipts: ignored `build/pwsh-76ae0ac5c3eb480ba55cb6464eb642dc/`. These are local source changes; installed 0.0.5 already contains the path fix, and existing MCP processes/tool descriptions are not hot-replaced. No new release or Linux run was performed.

## 0.0.5 release and natural update observation (2026-11-02)

The user authorized publishing the current checkout as a new version and waiting for automatic publication and the existing local updater. Target: v0.0.5, including the existing process-query, PowerShell path fix and experimental phone work. Preserve historical hardware evidence and do not repeat SMS, calls or pairing operations during release validation.

Baseline at 02:49 Asia/Shanghai: GitHub latest and the default installation are v0.0.4. The enabled existing task `CordonixUpdate-29FA7BB6C683` last completed with result 0 at 02:26:37 and is next scheduled for 03:26:36 on 2026-11-02, repeating hourly with `-Source auto`. Observe its natural invocation without manually running the updater. Existing MCP processes run the versioned 0.0.4 executable; a successful installation switch does not replace already-running processes. Local receipts are ignored under `build/release-v0.0.5-*`.

Prepublication Windows `eng\\test.cmd` exits 0 with `CDX_VERSION=0.0.5`, including 66/66 phone, 32/32 phone-session, 8/8 real PowerShell checks and 2/2 process-query checks. Its nested adapter step lost the external rg path, so the same adapter implementation was additionally run with the installed absolute rg path and passed all 26/26 Git/ripgrep checks. Strict UTF-8 round-trip checks pass for all five release documents, and `git diff --check` is clean. Remote Linux/package/provenance/install gates and natural installed-update results remain pending observation.

Release result: exact-source CI `41339014953` and tagged release `41339245686` passed every Windows/Linux, package, SPDX, reproducibility, installer, provenance and publication job. GitHub published v0.0.5 at 03:01:15 Asia/Shanghai; Gitee readback reports the same source commit and all twelve release assets (plus its two automatic source archives). The Windows archive SHA-256 is `c9c3a693d049b0646ccd71096448524da2cb9d0fddf99650c5f3555d6ee34df6`. The natural local updater and fresh MCP observation now pass as recorded below.

Natural update PASS, observed at 03:32 Asia/Shanghai on 2026-11-02: the existing task last ran at 03:26:37, returned 0 and remains enabled with its unchanged hourly trigger; its next invocation is 04:26:36. `current.json` records version/tag 0.0.5/v0.0.5, source `gitee`, the exact published ZIP SHA-256 above and installation time 03:27:03.3869215. The stable launcher and MCP configuration remain unchanged. Neither the updater nor the task was manually invoked for this observation.

Fresh MCP PASS: `build/release-mcp-probe.ps1` starts the existing configured PowerShell/launch.ps1 path and performs real initialize, tools/list and tools/call(tool_info) requests. It returns 19 tools including `query_processes` and `phone`, version 0.0.5, source `37edb4c13e374b1f4e0bc91e726ccff32d07f08c`, `build_dirty=false` and clean EOF/process exit. The older running 0.0.4 sessions are preserved. Receipts are ignored `build/release-v0.0.5-after.json` and `build/release-v0.0.5-fresh-mcp.json`. This establishes natural installation and fresh MCP activation; live process replacement and a new native Codex model-backed workflow were not performed.

The user additionally requested synchronized WinGet releases. No existing `IoTSharp.Cordonix` catalog entry or PR was found. A user-owned fork `maikebing/winget-pkgs` was created, and source templates now generate the published 0.0.5 manifest. The installed WinGet 1.29.380 validates all three generated manifests with exit 0. `Scope` was omitted because the real validator warns that it is unsupported for portable installers. The follow-up workflow uses the existing PowerShell/GitHub CLI tools and preserves release assets and the natural updater experiment.

Initial WinGet PR: [microsoft/winget-pkgs#468155](https://github.com/microsoft/winget-pkgs/pull/468155), created from the actual published ZIP. At 03:17 Asia/Shanghai the PR, schema, URL, domain, policy, catalog and CLA checks pass; scan/install checks and upstream review remain pending. The user explicitly approved saving the existing authenticated GitHub credential as the repository's encrypted `WINGET_TOKEN` Actions secret. Configuration completed at 03:16:49, without plaintext files or token command arguments. The existing fork remains user-owned.

WinGet integration commit `2c8eee9` passes both complete CI jobs in run `41340713065`. Manifest-only workflow `41340787109` passes. After secret configuration, workflow `41340981155` passes with `SUBMIT_ENABLED=true`, verifies the actual release ZIP and reports `submitted=true` for the existing PR #468155 without creating a duplicate. The uploaded artifact contains the three generated manifests and receipt. The upstream installer scan, installation validation, installer metadata validation and final validation all now report success; the ten numbered checks and `license/cla` are complete. At the latest readback (2026-11-02 04:16 Asia/Shanghai), PR #468155 remains open with `REVIEW_REQUIRED` and `mergeStateStatus=BLOCKED` while review is pending; it has not merged. The quiet five-minute follow-up now tracks only the remaining upstream PR and WinGet source indexing; local natural installation and fresh MCP activation are complete.

Verified delivery closure (2026-10-30): v0.0.4 source `34115ba52cf15c465a92516e9cc9aa284840c65a`, signed release CI [41002515571](https://github.com/IoTSharp/Cordonix/actions/runs/41002515571), all jobs/steps PASS. Twelve assets match across GitHub/Gitee; four originals pass independent signature policy and four tampered copies fail. Windows/Linux actual upgrades preserve old 0.0.3 connections/binaries, and fresh native Codex clients pass 12/12 workflows calling all 17 released tools. Both natural hourly tasks and task cleanup PASS. Preserve the other chat's 18-tool `native-20261030` default configuration and uncommitted process-query changes; this delivery installs the signed release alongside it. See [the complete ledger](docs/successor-acceptance.md).


## Native process-query and local-tool consolidation (2026-10-30)

- Added pure C11 Windows `query_processes` to the public C API, static core library, CLI and asynchronous MCP worker. It uses Toolhelp and limited-query process handles, keeps the original Win32 command line, strict UTF-8 conversion and exact creation time, and preserves partial/timeout/cancellation/output-limit states. Linux explicitly returns `not_supported`; no interpreter fallback was added.
- The new native suite passes 19/19 checks, including a real static-library consumer. Final Windows `eng/test.cmd` passes 307 checks (19 query + 35 execution + 36 documents + 20 creation + 46 JSON + 25 edges + 100 MCP + 26 adapters). Final local Ubuntu `eng/test-linux.sh` passes 266 checks in Git-only adapter scope; native rg was not available on that invocation's PATH, so Linux rg remains NOT_RUN for this batch. MSVC /analyze and AddressSanitizer both pass; the sanitizer repeats the 19 query checks.
- A real JSON precision defect was reproduced: creation ticks `134377999092644556` became `134377999092644560` as a JavaScript number. The JSON field is now a decimal string, independently checked against the original OS value through MCP; the C API retains uint64_t. Original build/analysis/link-command failures remain in the local receipt.
- Installed a side-by-side local development binary at `C:\Users\mysti\AppData\Local\Cordonix\native-20261030\cdx.exe`; SHA-256 `0f432cfaa07e71cf3cd12ea3d25b75dc66c8d81127ce4f45bf1f7b66e3287439` matches the tested build. The installed binary passes 100/100 actual MCP checks and direct read/search/Git/query readbacks. This is not a published release.
- Updated the user's Cordonix configuration to that binary with all 18 tools; Codex's own `mcp get` confirms the new configuration and that `native_tools` is no longer registered. Consolidated the old adapter skill into `cordonix`, removed the old skill entry and the two Python/psutil query files, moved executable-path data to `cordonix/references/tool-paths.json`, and updated caller references. Existing chats can retain their earlier tool schema; fresh desktop-client adoption/UI rendering is NOT_RUN. The native CLI request route remains available within an older chat.
- Old shared Python MCP source/environment and historical receipts were retained for already-connected sessions. No shared MCP process was stopped, no package was uninstalled, and no business publisher/browser lifecycle was rewritten. Other concurrent release/signing edits remain outside this batch. No commit, push, tag or publication was performed by this chat.
- Evidence: `build/native-process-migration-20261030.json` and the retained native request files. Temporary build/analysis entry scripts are removed after verification; only task-owned processes/files are cleaned. Next: load the configured 18-tool surface in a fresh client before claiming desktop adoption, and retire the old service's remaining files only after its existing users have disconnected.

Date: 2026-10-30 Asia/Shanghai

Date: 2026-10-31 Asia/Shanghai

## Native phone follow-up (2026-11-01)

The user authorized retrying failed links up to five times. ANCS initial uncached service discovery now makes one attempt plus at most five retries for `ERROR_DEVICE_NOT_CONNECTED` / `GattCommunicationStatus_Unreachable`, spaced by a cancellable 500 ms wait under the same request deadline. Permission/protocol/missing-service errors stop; subscription/attribute failures are not replayed. Results expose `connection_attempts`, `connection_retries`, `max_connection_retries=5`, `connection_retry_exhausted`, and actual `auto_retry`. The GUI displays the counts and uses a 60-second notification-request deadline. HFP retention and the earlier SMS/call authorization remain separate.

Live retry acceptance at 12:55 Asia/Shanghai: discovery succeeded on attempt 2 after one retry; both ANCS subscriptions succeeded and three existing Apple Phone notifications were read. No new WeChat event arrived in this run; no notification bodies are retained. `eng\test.cmd` PASS includes 66/66 phone, 32/32 session (nine new retry checks) and 106/106 MCP checks. MSVC `/analyze /W4 /WX` passed the ANCS and GUI sources; Windows ASan passed 66/66 phone and 32/32 session checks. Evidence is in ignored `build/phone-followup-20261101/`; check `tray-owner.json` for the new snapshot owner rather than relying on historical PIDs.

The preceding build opened a bounded Windows Runtime `GattSession` and requested `MaintainConnection` before ANCS service discovery. Focused validation passed 66/66 phone checks and 23/23 session/notification checks. Its live read returned `connection_failed`, HRESULT `0x8007048F`, at `ancs_service_discovery`, with `ble_paired=true` and `ble_connected_at_lookup=false`. This was Windows BLE/ANCS link evidence and must not be presented as a phone permission denial. The earlier tray owner has been superseded; do not repeat the completed SMS or call actions.

## PowerShell executable-path fix (2026-10-31)

Reproduced installed v0.0.4 rejecting this machine's Microsoft Store PowerShell 7 before spawn with `validation_error`, PID 0 and Win32 error 5. The process core compared `pwsh.exe` against one MSI install path. Removed only that comparison; absolute executable/script paths, the pre-`-File` option list and forbidden shell/command forms remain. No new executable identity or discovery mechanism was added.

Added five native rejection checks and `eng\test-pwsh-windows.ps1` for real CLI/MCP execution using the host/package path and available command path, Unicode/spaces, literal arguments and cleanup. The new gate first reproduced the installed v0.0.4 failure, then passed 8/8 against the corrected build, including both Store paths and command/encoded-command/missing-file/relative-file rejection.

`eng\test.cmd` exits 0: 40/40 process checks, 101/101 existing MCP checks and the new 8/8 PowerShell gate pass. MSVC `/analyze /W4 /WX` on the process core and an AddressSanitizer process run (40/40) also pass; receipts/fixtures are under `build/pwsh-8566c9c90d464bc4b728de1576b9dc7f/` and `build/pwsh-validation/`. The optional ripgrep adapter scope was `NOT_RUN` because rg was absent from that gate's environment; Git passed. Native Codex adoption of this corrected runtime and release publication remain separate gates. Existing sessions and the installed v0.0.4 release are unchanged. Concurrent process-query/phone work is preserved.

## Native phone work (2026-10-31, unreleased)

Latest notification follow-up: the user authorized removing/recreating the pairing, confirmed fresh pairing and enabled notification/contact sharing. This restored ANCS notification/data subscriptions and successful attribute retrieval for existing Apple Phone events (`com.apple.mobilephone`, `preexisting=true`). The earlier `0x8007048F` service failure and missing service interfaces are historical evidence, not the current GUI result. The corrected bounded source queue discarded 511 replayed events and reserved a result slot for a new event; a live GUI run captured a new WeChat event (`com.tencent.xin`, `preexisting=false`). Keep notification bodies out of receipts.

Fixed that demonstrated first-event exit and source-queue overflow: `app_notifications` now drains a bounded batch under one subscription/deadline, up to `max_entries`, discards the oldest replayed source events when necessary and reserves one result slot for a new event. `collection_status`, `notification_count`, `partial` and the array preserve successful events on a later failure, with drop counts reported. The GUI labels existing/new/updated/removed notifications, preserves partial content and states when listening ends; only new arrivals flash the taskbar. Eight Windows fixtures exercise the real queue/collector with removal events (no GATT attribute calls), including limit, timeout, cancellation, malformed/truncated later packets and overflow. They complement the six ANCS attribute protocol fixtures. Final `eng/test.cmd` PASS: 65/65 phone, 23/23 session/queue, 106/106 MCP; optional rg NOT_RUN, Git scope PASS. MSVC `/analyze /W4 /WX` PASS; Windows ASan PASS for both 65 phone and 23 session/queue checks. Linux was not rerun for this Windows-only follow-up.

The compiled batch receiver is `build/bin/cdx.exe`; the current GUI snapshot `build/phone-permissions-20261031-05/cdx.exe` contains it and is connected to the second iPhone. Its owner is recorded in ignored `build/phone-onboarding-20261031/preview-owner.json`; verify exact PID/path/start time before acting. A live GUI check captured a new WeChat event (`com.tencent.xin`, `preexisting=false`) after discarding 511 preexisting events. A later recheck with no new notification still reported the application-notification row as `可访问`; a transient contacts `output_limit` does not change that result. Do not repeat pairing or the completed SMS/call authorization. Prior read-only results: MAP 10 metadata rows, recent calls 20 rows, contacts transfer successful but current preview unsupported. No new SMS/call was sent. Updated sanitized evidence: `build/phone/ancs-acceptance-20261031.json`.

Latest addition: the phone window now separates device connection from actual per-feature access checks and provides iPhone-side authorization instructions. `call_history` requests PBAP `telecom/cch.vcf`; MAP/PBAP pages include bounded readable `items`, `preview_status` and the unchanged raw data/hash. Empty data is not complete synchronization. The GUI has native common-controls v6 (embedded manifest), system fonts, per-monitor DPI, theme/high-contrast handling, resizable layout, paged previews, a 30-second cancellable SMS wait and taskbar incoming-call hints while the owned connection is checked. `app_notifications` now uses the independent ANCS BLE/GATT channel for current-window application notifications; history sync, permanent subscriptions and audio remain outside the contract. Phone permission switches must be set by the user; a transport failure is not permission denial. The latest read-only check on the second iPhone returned call state, SMS, contacts and recent calls successfully, while ANCS returned `ancs_unavailable`; no new SMS/call was sent. Latest gates: Windows phone 59/59, sessions 15/15 and MCP 106/106; Linux phone 56/56 and MCP 109/109; MSVC analysis and ASan/UBSan/leaks PASS. Native light/dark rendering checked; live high-contrast and cross-monitor changes remain environment checks.

The user requested SMS notifications/send, telephone control, contacts and verification-code support, then explicitly selected pure C11 without the .NET phone bridge. The new `phone` tool has 21 typed actions backed by native Windows Bluetooth/Winsock, Windows Runtime C ABI for pairing/ANCS, portable OBEX/HFP/bMessage code and a POSIX `not_supported` implementation. It runs through the existing cancellable MCP worker. See [the phone contract](docs/phone-native.md) for parameters and exact boundaries.

Hardware acceptance reused an existing Windows iPhone pairing. The user authorized one test SMS and one short outgoing call followed by hangup, then confirmed receipt of both. Native send/dial/hangup returned accepted; separate call readback observed active and then idle. The native SMS response does not include a carrier delivery receipt. A later PBAP request returned one complete vCard with a telephone field (the earlier probe was denied); the latest MAP page returned five metadata entries after one post-call connection failure. No private SMS/code was read, incoming call answered or computer audio opened. Do not repeat the completed send/call authorization. Sanitized evidence is in ignored `build/phone-hardware-20261031-01/acceptance-sanitized.json`, supplementing the earlier acceptance record.

The user reported missing pairing/connection visibility and deletion. Added `adapters`, `discover`, `pair`, `unpair`, `connect`, `disconnect`, `connection_status` and the native Chinese `--phone-ui` window. Pairing uses a topmost explicit code confirmation; the user confirmed it appears in front and both devices were approved. Windows removal was independently read back successfully. The first callback implementation failed after approval: `BluetoothSendAuthenticationResponseEx` waited about 25 seconds and returned 31, while final authentication returned 1244. The user's Windows Settings pairing succeeded on the same hardware. Replaced direct authentication with `DeviceInformationCustomPairing.PairAsync` through Windows C ABI interfaces, preserving topmost explicit confirmation and using a deferral/Accept. This remains C11, linking only the additional system `runtimeobject.lib`; no .NET bridge. The next user-driven fresh pairing returned `Paired` (0), response success and independent Windows readback; the user confirmed success. HFP retention then succeeded, the GUI showed the lease and the user confirmed the computer displayed as connected on the iPhone. Diagnostics omit the code; do not repeat already completed SMS/call tests.

Each GUI or Windows MCP process owns one retained HFP socket with a default one-hour lease (maximum eight hours), idle health checks and cleanup on disconnect/expiry/transport failure/owner exit. Active operations honor caller cancellation/deadline and lease. The GUI itself is bounded to eight hours; there is no automatic reconnect or GUI/MCP cross-process sharing. MAP/PBAP still use bounded per-operation connections. One-shot CLI retention returns `session_required`. Synchronous discovery/pair/unpair execute in a short-lived same-executable helper with existing Job/deadline cleanup. Pair/unpair/connect/disconnect preview by default; the GUI asks before removal. If the phone still remembers the computer after Windows removal, it must be forgotten on the phone as well. Incoming events, answering, contact-selected actions, sensitive reads, audio, packaging and installed-client adoption remain separate gates.

The connected Cordonix v0.0.4 runtime was used for reads/searches/native execution and remains unchanged. It rejected cmd/WSL/PowerShell launch before spawning, so repository build scripts use the existing terminal fallback. Onboarding `eng/test.cmd` PASS includes 48/48 phone protocol checks, 15/15 real socket session lifecycle checks, 104/104 MCP checks and GUI smoke. WSL `eng/test-linux.sh` PASS includes 47/47 phone checks and 108/108 MCP checks. MSVC `/analyze` PASS; Linux ASan/UBSan/leak detection PASS on 47 phone checks. The follow-up pairing diagnostics also pass the Windows gate and static analysis. Both gates report the optional rg portion NOT_RUN and pass their Git scope. Logs and local requests remain ignored under `build/phone/`; sanitized onboarding evidence is `build/phone-onboarding-20261031/acceptance-sanitized.json`. The live GUI snapshot in `build/phone-onboarding-20261031-06/` owns the successful connection; do not replace it while connected. Final source additionally corrects measured response timing and the unmatched-name hint. The native phone source remains uncommitted and unreleased.

The first Windows full gate exposed an existing test assumption: the real process query reached its 262144-byte bound at 642 records and returned correct `output_limit`/`truncated=true`; the focused test accepted only ok/partial. Its assertion now accepts explicitly truncated results and checks the bounded entry shape while treating path, command-line and creation-time values as best-effort. No process-query implementation was changed. Preserve all pre-existing uncommitted process-query, build-harness and documentation changes.

## Unreleased process-query continuation (2026-10-31)

The local Codex audit covered 109 sessions and recorded 11,568 external command calls, 983 failure records, 192 explicit `.ps1` changes and 179 explicit `.py` changes. Repeated work centered on process/browser/task observation, JSON state readback, Git/ripgrep checks and bounded file batches. This evidence led to one bounded native capability, rather than a claim that Cordonix can replace browser DOM automation, vendor APIs, compilers, Git, ripgrep or scheduler APIs.

The current uncommitted source adds `query_processes` to the C API, CLI and MCP worker. Windows uses a bounded Toolhelp snapshot and native process metadata calls for PID, parent PID, executable path, best-effort original command line and creation `FILETIME`. Filters are literal ASCII case-insensitive comparisons. Protected or exited processes can yield `null` metadata and explicit `partial`/`inaccessible` results; cancellation, timeout, output and entry limits remain observable. The original command line uses Windows PEB layout details and is a diagnostic observation, not a security boundary. Linux returns `not_supported` without a shell or interpreter fallback.

Validation on this machine: `eng\test.cmd` passes, including 101/101 MCP stdio checks, 36/36 phone fixtures, 2/2 focused native process-query checks and the Git-only Windows adapter scope (ripgrep is not installed and is reported `NOT_RUN`). The WSL Linux gate passes 105/105 MCP checks, 37/37 phone fixtures, 2/2 process-query checks and the Git-only adapter scope; the ripgrep portion is `NOT_RUN` for the same missing dependency. The test harness now recognizes Visual Studio 18/2022 Professional, restores Git/system paths after `VsDevCmd`, finds the available PowerShell 7 executable and skips only the optional ripgrep portion when absent. No release, installed runtime, Codex/MCP configuration or external project was changed.

## Successor implementation and current evidence

The user additionally approved the reviewed GitHub OIDC signing flow. v0.0.4 uses the official attestation action pinned to `977bb373ede98d70efdf65b84cb5f73e068dcc2a`, one signed archive per platform, with separate bundles on both release hosts. Its actual issuance and independent positive/tamper-negative verification must be recorded after publication. This does not provide Authenticode. v0.0.3 was already published successfully; both Windows and Linux installed packages passed 12 actual native Codex app-server workflows covering all 17 tools.

Latest delivery update: implementation `8ee549a`, CI provisioning `ea91bb0` and fast-exit audit fix `35350ce` are pushed to GitHub/Gitee. Every step of exact-head CI [40998386056](https://github.com/IoTSharp/Cordonix/actions/runs/40998386056) passed, including both complete rg/Git gates, packaging, official SPDX, compiler reproducibility and installers. Linux full native total is **276**; Windows **284**.

Both real hourly schedulers are now PASS and removed. Windows actual interval was 3601 seconds. Linux naturally ran again at 11:17:49 Asia/Shanghai; its monotonic interval was 3641.826 seconds, with host suspend recorded separately from the longer wall-clock interval. Product disable and task/install cleanup passed. No default persistent update task was enabled.

The user explicitly approved pinned rg 15.2.0 in CI and WSL plus official Codex CLI 0.162.0 in an isolated WSL user prefix. Linux rg passes 29/29; native Codex starts successfully, but its login status is Not logged in. No credentials or HOME/CODEX_HOME were modified. Signing identity remains unavailable; title rendering and model-backed Linux Codex remain separate. Release 0.0.3 is being prepared from the verified source without changing earlier tags/assets.

- Intake was clean at `61eb8f2537332e4decb6104e4da2af469c11b6c1`; both remotes and every step of exact-commit CI run `40986467787` were independently confirmed PASS. This supersedes earlier remote NOT_RUN notes for that commit.
- Three new workers implemented environment overlays, structured external adapters and Linux acceptance, with disjoint sources/output directories. The supervisor integrated shared protocol/build/CI and independently reviewed results. The user additionally authorized integration of the concurrent execution-boundary feedback; that chat has been asked to stop writes.
- Final feature integration currently passes Windows **284** checks (35 process, 36 documents, 20 create, 46 JSON, 25 edges, 96 MCP, 26 adapters) and local Linux **264** (39, 42, 20, 46, 100 MCP, 17 Git adapters). Local Ubuntu has no native rg, so the additional Linux rg gate remains NOT_RUN locally and required in CI. MSVC /analyze and Linux ASan/UBSan/leak checks passed for environment and adapter code.
- Official Python MCP SDK 1.30.0 passes 12 current workflows. Independent Windows CLI/MCP adapter checks pass 12/12; Linux Git checks 9/9. Linux client acceptance passes 44/44 on ext4/tmpfs/9p, with 60 rounds over 600.004 seconds. SIGKILL before commit preserves disk bytes. These do not establish native Linux Codex adoption: its existing npm shim lacks `@openai/codex-linux-x64`.
- Isolated Linux and Windows hourly tasks have naturally completed initial invocations at 09:48:33 and 09:58:08 Asia/Shanghai, respectively. Windows hourly recurrence passed at 10:58:09 (3601 seconds) and its task/install/process cleanup passed; Linux recurrence and final cleanup remain pending. A host suspend advanced wall time without equivalent WSL monotonic time; the Linux gate records its bounded observation adjustment without changing the timer interval.
- Current official SPDX schema checks pass on both platform SBOMs. Build scripts embed revision/dirty state; packaging queries the actual binary, and clean release mode requires matching clean source. Compiler repeat-build hashes match within the same environment; Windows dirty-state acquisition was corrected after its first incorrect clean readback. Signing remains NOT_RUN because no configured signing key/certificate was found.
- Fixed benchmark: 128 KiB UTF-8, three alternating 100-call fresh/memory pairs with identical response SHA. Raw latency/CPU/logical/OS-I/O receipts are retained; physical disk IO and model tokens are NOT_MEASURED. No general speedup/savings claim is made.
- Evidence directories: `build/successor-20261030-supervisor/`, `-env/`, `-adapters/`, `-linux/`, `-performance/`, `-windows-scheduler/` and `-windows-scheduler-regression/`. Earlier failures and original receipts are retained. See `docs/successor-acceptance.md` for every remaining item.

## Execution-boundary feedback (2026-10-30)

- Investigated a real Playwright launcher failure. A flattened `pwsh -File ... -Arguments ... -File ...` call failed in PowerShell named-array binding; the same argv failed through .NET `ProcessStartInfo.ArgumentList`. Constructing the array inside a saved script preserved all five arguments. Strict CP936 decoding of the original retained Base64 recovered the diagnostic without repeating the browser operation.
- A browser launcher returned exit 0 before its remaining owned processes were cleaned up. Clarified this existing invocation lifetime in MCP descriptions, both READMEs and `docs/execution-boundaries.md`. Exposed the core's existing `active_processes_before_cleanup` / `active_processes_after_cleanup` observations without changing ownership or termination behavior. Counts can include the root and are observations, not a list of killed descendants.
- Validation: `eng/test.cmd` exit 0, including 96/96 real MCP checks; WSL Ubuntu `eng/test-linux.sh` exit 0, including 100/100 real MCP checks. The two new checks exercise parent-exit descendant cleanup; the encoding check also asserts independent process status/exit code. Linux ripgrep adapter checks remain NOT_RUN because no native `rg` is installed; its Git adapter scope passes 17/17. Local PowerShell binding reproduction, both skill validators and whitespace checks passed.
- Updated the local `cordonix` and `codex-local-workflow` skill guidance for array binding, output decoding and persistent-process routing. Existing publishing scripts/profile/state were read only. Local receipts are in `build/douyin-execution-review/`; the new result fields are verified against the locally built executable. The connected older MCP runtime is unchanged, so release publication and fresh-client adoption remain NOT_RUN. No commit, push or installation was performed; concurrent unrelated changes were preserved.

## Current state

- Project: Cordonix / cdx, Apache-2.0; default source build 0.1.0-dev; published v0.0.1 and v0.0.2.
- Repository: https://github.com/IoTSharp/Cordonix
- Canonical checkout: `D:\GitHub\Cordonix`.
- Branch: `main`; the previous implementation baseline was `bc988f8`. Read the current revision and working-tree state with `git log -1` and `git status`.
- The user authorized code/CI, both organization repositories, pushes and publication. GitHub origin and the Gitee remote both use `IoTSharp/Cordonix`; the public Gitee repository and GitHub `GITEE_TOKEN` Actions secret are configured. Do not print or persist the token.
- The checkout was clean at intake. The process, document and packaging agents used disjoint source ownership; the supervising agent integrated shared protocol, gates and documentation.

## Current supervised continuation (2026-10-30)

- Intake was clean at `1829a60` on `main`. Three workers covered Linux ext4 acceptance, remaining adapter gaps and actual Windows user scheduling; the supervisor owns protocol/build integration and documents. This batch is local and unreleased; no tag, release asset, installed runtime or Codex configuration was changed.
- CDX-09B1 adds `create_file(path, content, encoding)` with UTF-8 default and explicit UTF-8/BOM, UTF-16LE/BE and CP936/GBK. Empty files work; parents must exist; existing files/directories/links are not overwritten. Shared strict encoding, SHA and path validation run before a same-directory temporary file is published. Memory document counters/slots are unchanged.
- Creation returns separate `written_to_disk` and `cleanup_complete` flags. A publication followed by a cleanup/fsync failure can return `io_error` with `written_to_disk=true`; do not automatically retry. Linux new files use mode `0600`. Async MCP creation uses the existing worker and cancellation mechanism.
- Final native gates: Windows `eng\test.cmd` **225/225 PASS** (15 process + 36 document + 20 create + 46 JSON + 25 edges + 83 stdio); Linux `eng/test-linux.sh` **211/211 PASS** (16 + 42 + 20 + 46 + 87). Pilot results are separate. Receipts: `build/supervision-20261030/windows-1.json`, `linux-1.json` and their logs.
- Current `0.1.0-dev` portable packages also pass their existing gates: Windows deterministic ZIP/Unicode extraction/manifest/SPDX, Linux 115 checks. They are local development artifacts, not a new release. Combined invocation evidence: `build/supervision-20261030/package-receipts.json`; final main Linux binary also passes the ext4 gate (`ext4-final.json`).
- Create-file-specific MSVC `/analyze` and Linux ASan/UBSan/leak detection passed; 20 native checks per platform and eight shared MCP checks exercise real bytes and no-overwrite behavior. Receipts: `build/supervision-20261030-adapters/`. Independent core review found no additional confirmed issue. Two test-only compile errors (C surrogate escaping, cancellation handle type) were fixed before the passing gates; initial evidence is retained.
- CDX-07D: `eng/test-filesystem-linux.sh` passes 14 real MCP checks on actual ext4; existing document tests also pass all 42 checks on ext4. Invalid `0xff` names remain actual OS bytes and return `encoding_error`; owner/group/mode persist, mtime changes, external chmod causes `file_changed`. ACL/xattr are observed as **NOT_SUPPORTED**, not preservation PASS. The script has a pilot, finite request/read budgets, cancellation and cleanup; non-ext4 returns `NOT_RUN` / exit 77. It is wired into ordinary Linux CI; remote execution of this changed CI is NOT_RUN.
- CDX-08D: seven checks registered the isolated task `CordonixUpdate-85951619F241` against public Gitee v0.0.2, verified PS7/current-user/least-privilege/PT1H/PT3M, manually triggered it at 2026-10-30 00:26:22 +08:00 and observed `LastTaskResult=0`. Product disable removed the task; independent checks found zero matching processes and no installation root. Evidence: `build/supervision-20261030-scheduler/`. Natural one-hour firing, persistent default installation and Linux real scheduler registration remain NOT_RUN. An initial XML assertion mistook omitted default `LeastPrivilege` for failure; COM `Principal.RunLevel=0` confirmed the setting, with the initial FAIL retained.
- This Codex chat's connected MCP reports `0.1.0-dev` from the older installed tool surface. It does not establish new `create_file` adoption or v0.0.2 title rendering. Keep the predecessor adapters until the corresponding installed capability passes its own acceptance.
- All three workers completed and closed their document sessions. Final Windows and Linux snapshots found no matching build/test processes; the ext4 fixture and isolated Windows scheduled task/install root were absent. Temporary supervisor scripts were deleted, with logs, receipts, analysis reports and development packages retained under ignored `build/`. Final audit: `build/supervision-20261030/cleanup.json`. At implementation close, this batch was uncommitted on `main` at `1829a60`; the user subsequently requested its commit/push and a new supervising conversation. Use current Git refs and the successor's initial prompt for the delivered revision.

## Successor mandate (2026-10-30)

The user requested: commit and push the verified batch, then create a new conversation that supervises multiple agents to finish all remaining items one by one. Continue from the delivered `main` in the canonical checkout. The new supervisor owns shared protocol/build/docs, Git integration and final gates; workers receive disjoint file ownership and bounded tasks. Do not stop after dispatch or equate a worker report with acceptance.

1. Verify the handed-off commit, both remotes, working tree and exact-commit CI. Preserve all existing ignored receipts and unrelated state.
2. Finish CDX-09B: per-child environment overrides, then structured rg/Git adapters. Each capability needs native and real CLI/MCP evidence before installed-client migration or predecessor retirement.
3. Finish the remaining CDX-07D/CDX-08D acceptance: independent Linux/client use, declared metadata policy, wider bounded workloads, Linux user scheduler registration and natural recurring triggers. Preserve the distinction between ext4 PASS and ACL/xattr NOT_SUPPORTED, and between manually triggered execution and natural hourly firing.
4. Work through CDX-08C signing, independent signature verification, package/provenance/SPDX gaps, new-version adoption and readable Codex titles. Reuse existing authorized tools and identities; a missing external identity, environment or client observation stays explicitly blocked/NOT_RUN while independent work continues. Never move published v0.0.1/v0.0.2 tags or replace their assets.
5. Reconcile every remaining ROADMAP/GAP row with actual evidence. Deliberate limits such as lack of filesystem compare-and-swap or crash recovery must not be silently converted into speculative new designs. Keep local, remote CI, package, installed runtime and release completion separate; update bilingual docs and handoff as each supported item closes.

Every delegated prompt must repeat finite iteration/item limits plus wall-clock deadlines, cancellation/backoff, PID/creation-time/argv/parent ownership and task-only cleanup. Use PowerShell 7 and typed execution; no broad compiler discovery, guessed PCCT, Graphify or process-name termination. The preceding agents have finished; the successor must start and supervise its own workers.

## Previous release implementation (2026-10-29)

- CDX-07A: Linux literal-argv execution, process groups, bounded streams, timeout/cancellation, closed-stdin handling and cleanup observation; 16 real process checks.
- CDX-07B: shared document editing algorithm, Linux strict encoding/SHA implementation and explicit single-file commits; 42 real file checks, including sanitizer validation.
- CDX-07C: Linux CLI/MCP, shared JSON/stdio tests, platform build scripts, output backpressure/SIGTERM/EOF cleanup, and restoration of stdout flags.
- CDX-08A: Windows portable package and verification scripts; final package gate PASS.
- CDX-09C: `read_file` one-shot disk line ranges and `workspace_read` line mode. The actual TableStore.cs 951–1195 slice matches all 245 PowerShell reference lines without changing the source SHA.
- CDX-09D: native `tail_lines` and `raw` modes on both read tools. Actual Tail 55 on test_document_posix.c and Raw on process_posix.c match PowerShell and preserve source SHAs; complete-result output limits and mode conflicts are explicit.
- First N uses the existing native line range (`start_line=1`, `line_count=N`). This follow-up added a First 100 example and checked document_common.c Raw plus encoding_posix.c First 100 against PowerShell, with unchanged source SHAs; no C runtime behavior changed.
- CDX-09E: native `list_directory` and `resolve_path`, with literal absolute paths, explicit hidden/system handling, bounded nonrecursive listings and lexical path normalization. The requested LaneApp scratch directory was absent and both operations returned `not_found`; an existing Cordonix directory matched PowerShell's six immediate items and normalized path.
- CDX-09F: native `verify_encoding` with explicit encoding, expected count and lexical allowed-root preflight; no source contents are read until the complete path batch is valid. Seven distinct CP936 fixture files matched the posted .NET verification logic without writes. BOM mismatches, timeout, active cancellation and EOF are covered; real LaneApp verification was not requested for this turn.
- MCP tool definitions now include readable Chinese titles. The client decides how to display them; current Codex UI rendering is not established by a tools/list test.
- Roadmap now distinguishes completed local tasks, partial parent deliveries and unrun adoption/release gates with emoji.
- Tagged release preparation centralizes `CDX_VERSION`, builds Windows/Linux assets from `vMAJOR.MINOR.PATCH` tags, includes installation/update guidance, and provides a bounded GitHub-first/Gitee-fallback prompt.
- `.github/workflows/release.yml` builds and verifies both platform packages, creates the GitHub Release, mirrors `main`/tag to `IoTSharp/Cordonix`, and publishes the same assets to Gitee when `GITEE_TOKEN` is configured.
- v0.0.1 is published on both platforms at `586a2406f733ce53ddce965ace056d8d6f85ee86`, original annotated tag object `d164a733b1a6633e33b8c58024283660038866ea`. Ten original assets were downloaded from each source and compared SHA-for-SHA (`build/release-readback/v0.0.1/comparison.json`). Do not move or rebuild this published tag.
- The hosted Windows gate exposed a reserved `nul.txt` fixture name; renamed to `nul-data.txt` while retaining the NUL content assertion. Linux checksum readback was fixed to run from the archive directory. The mirror now fetches the original annotated tag into a task ref; it never pushes checkout's rewritten lightweight tag or overwrites a published tag.
- Windows/Linux installers implement bootstrap, SHA and native version checks, stable launch entries, preserved previous versions, no downgrade and optional hourly user scheduling. Windows uses Task Scheduler COM and PowerShell 7; Linux uses Python 3.9+ standard library, GNU timeout and a user systemd timer.
- v0.0.2 is published at `c41ab22295f0ffa6ee3b4365fe78ad09ebcecfb0`, annotated tag object `5c2d15affcb89d888f67ba5baeeeba3d9e6d77a3`. Both platforms expose identical original assets; do not move or rebuild either published tag.

## Previous release validation (2026-10-29)

- Final `eng\test.cmd`: PASS, exit 0, Windows 197/197 (15 process + 36 document + 46 JSON + 25 encoding/integration + 75 stdio).
- Final `sh eng/test-linux.sh`: PASS, exit 0, Linux 183/183 (16 process + 42 document + 46 JSON + 79 stdio), WSL Ubuntu 24.04 / GCC 13.3.0.
- Earlier Linux document ASan/UBSan/leak-detection run: 42/42 PASS. The current Linux production binary additionally passed all 79 real MCP checks under ASan/UBSan with leak detection.
- The independent review found and repaired real output-blocking and test-cleanup defects; the new fixtures are included in the final Linux gate.
- Current native receipts: `build/encoding-verify/windows.json` and `linux.json`; independent seven-file .NET comparison: `comparison.json`. Linux ASan/UBSan/leak-detection production-MCP receipt: `sanitized.json` (79/79). Pure normalization/scope fixtures: Windows 19 and POSIX 17 checks PASS, receipt `build/encoding-scope/results.json`. Earlier evidence remains in its existing task directories.
- Filesystem component checks: Windows 18 real NTFS checks PASS; Linux 19 isolated ASan/UBSan checks PASS. Invalid UTF-8 directory-entry testing is NOT_RUN because DrvFS converted the test name to replacement-character bytes; the original 18 PASS / 1 FAIL fixture evidence and explanation are retained in `build/filesystem-posix/verification.md`. A request-path encoding check does not substitute for that OS-entry gate.
- Local `CDX_VERSION=0.0.2`: Windows 197 and Linux 183 native checks PASS. Windows package reproducibility, 17-file manifest/19 SPDX files and Unicode extraction PASS; Linux package gate 115 checks PASS. Both packages now include the two installers and tool_info request.
- Installer isolation: Windows 12 and Linux 14 checks PASS (real HTTP/local processes, fallback, update/no downgrade, corruption handling, schedule definitions and cleanup). Windows additionally installed public Gitee v0.0.1 and updated to v0.0.2 in a disposable build directory; both stable-launcher initialize/list/tool_info/EOF lifecycles PASS. No actual user runtime/config or persistent scheduled task was modified.
- Linux published-package replay: 11 checks PASS (`build/published-linux-upgrade.json`). Publicly downloaded tar.gz/sidecars were served over WSL loopback: 0.0.1 install, 0.0.2 update, same-version no-op, old version retention, old MCP continues on 0.0.1 and new MCP reports 0.0.2. Seven owned processes exited cleanly and the HTTP/installation fixtures were removed. WSL direct Internet download remains NOT_RUN because networking was unavailable.
- Packaging first exposed multiple Git application paths being joined into one executable path. The script now selects the first resolved application and emits UTF-8 diagnostics; the successful rerun and original failure are both retained.
- Earlier baseline SDK/Codex receipts remain historical: 14 official-SDK workflows and a fresh Windows Codex open/read/search/close lifecycle. They do not validate the changed executable or UI titles.
- Remote v0.0.1 native gates and GitHub Release PASS, run `40886685168`; its historic combined run retains the Gitee tag failure. Recovery workflow `40889366373` PASS. v0.0.2 release run `40892674149` is entirely PASS, including Gitee source/tag/release; ordinary CI runs `40892674177` and `40892654143` also PASS. Each version's ten GitHub/Gitee assets were publicly downloaded and compared SHA-for-SHA (`build/release-readback/<tag>/comparison.json`). Official SPDX schema validation, signing, persistent user scheduler registration, fresh Linux Codex app acceptance and ext4/ACL/xattr behavior remain NOT_RUN.

## Next order

1. Published-release scope is complete. Preserve v0.0.1/v0.0.2 tags and assets; use a new SemVer tag for source/package changes.
2. Continue CDX-09B with per-child environment overrides and then parsed rg/Git evaluation. Package/release/adopt the new-file capability before retiring its predecessor adapter. Fresh Codex title rendering, Linux scheduler registration, natural periodic triggers, wider Linux workloads and signing remain separate.
3. Declare file encoding before editing. Known GBK uses explicit CP936; AUTO is BOM/strict UTF-8 interpretation, not GBK detection. Commit memory edits before external builds.

## Local integration changes and boundaries

Outside this public repository, the authorized skill migration retired `powershell7-safe-exec`, narrowed `codex-local-workflow` to collaboration/handoff, and made `cordonix` the preferred execution/read/edit path. The local skill inventory was regenerated and validated while preserving unrelated dirty files. No skill commit/push, runtime replacement, MCP configuration change or shared MCP-process termination occurred.

The inspected LaneApp CP936 editing script was read only. Its general hash-checked editing can migrate to cdx, but the 16-document session bound and explicit per-file commits remain; no multi-file atomicity or new-file creation is implied.

## Cleanup and ownership

All final Cordonix execution receipts report cleanup_complete=true. Tests remove their own disposable files and process fixtures. The final Windows/Linux audit found no active build executables (`build/encoding-verify/cleanup.json`); the sanitizer output directory contains only its test executable and no diagnostic reports (`sanitizer-log-check.json`). Build products, prior reproduction requests, receipts and the portable ZIP remain ignored under `build/`; disposable build/comparison/sanitizer scripts were removed. No real LaneApp source or posted task script was changed. Existing installed runtimes and unrelated services remain owned by their original sessions.
