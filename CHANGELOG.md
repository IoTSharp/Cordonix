# Cordonix Changelog

## Unreleased

- Changed `git_status` to return Git's raw status stream and process outcome. Cordonix no longer parses worktree status, branch metadata or rename records.
- Added default `HTTP_PROXY` and `HTTPS_PROXY` injection for `gh` child commands when no caller or parent proxy is configured. GitHub CLI failures now distinguish `network_unavailable`, `authentication_required` and `gh_error`.

- Added Windows Xshell session compatibility through bounded `xshell_scan` metadata discovery up to 10,000 entries and native `xshell_connect` login from a selected saved session. Cordonix reads compatible saved passwords or private-key paths without starting Xshell, keeps password material in process memory, and requires an independent host-key pin or known_hosts file.
- Preserved the existing SSH, SFTP, profile, known_hosts, agent, jump and interactive routes while adding the Xshell actions to the existing `ssh` tool.

- Added Windows native SSH `diagnose` and `bootstrap_key` actions. `diagnose` performs one bounded read-only connection check. `bootstrap_key` installs a public key with a protected credential alias and verifies a second private-key login without accepting plaintext passwords.
- Added separate `key_installed` and `key_auth_verified` results so a known remote mutation is kept distinct from a later authentication failure.

## 0.11.5 - 2026-12-28

- Corrected Windows and Linux package payload lists and acceptance checks for
  the cross-session experience extraction document.

- Added the read-only `git_snapshot` MCP tool. It combines Git status, current
  HEAD, optional local/remote ref SHA comparison, expected-SHA comparison and
  associated worktrees without performing Git mutations.
- Added the cross-session experience extraction and four reusable Codex skills
  covering evidence closure, Git delivery readback, field timelines and
  deployment health readback.

## 0.11.2 - 2026-12-28

- Raised the streamed SFTP path-transfer ceiling to 1 GiB per file or tree on
  Windows native and OpenSSH backends. The transfer remains block-streamed and
  verified, so the larger ceiling does not turn the MCP response into a file
  buffer.

## 0.11.1 - 2026-12-28

- Increased the single-program capture ceiling and native SSH combined capture
  ceiling to 8 MiB for verbose build and remote-service diagnostics. Ordered
  execution batches retain their 256 KiB aggregate budget, and inline SFTP
  reads retain their 256 KiB cap.

## 0.11.0 - 2026-12-28

- Native Windows SSH and SFTP can use an existing known_hosts file or an
  explicit local OpenSSH agent identity. The GateShell command route uses
  an existing CurrentUser DPAPI vault and requires a verified menu row and UID.
- Windows `--request -` accepts one operation envelope from stdin.
- The Windows native build keeps WinCNG and adds a project-local static
  OpenSSL provider for Ed25519 host keys and unencrypted Ed25519 key files.
  `CDX_SSH_CRYPTO=wincng` remains available for a CNG-only build.
  Windows `tool_info` reports the linked provider in `native_ssh_crypto`.
- Windows interactive SSH distinguishes explicit SSO denial, a repeated
  challenge and a prompt timeout. It ignores stale prompts in banners and
  requires a complete numeric exit line before reporting a known outcome.
- SSH and SFTP choose a backend before connecting and report the selection,
  authentication stage and diagnostic category. A named profile can supply
  the connection independently of the calling project.
- Native Windows SSH gives private first hops more direct TCP time, reserves
  time after automatic proxy negotiation and keeps loopback direct.
- Windows MCP sessions can create, list, get, check and close up to four
  loopback forwards through native SSH or system OpenSSH. Both accept
  concurrent connections. OpenSSH startup checks the listener's owner.
- Windows MCP `ssh` execution and `sftp` accept `reuse_ms` for a single
  idle native direct or jump connection. Each operation opens its own
  channel. The result reports `connection_reused` and `connection_retained`.
- WinCNG in-memory PEM handling checks for complete markers and returns
  decoded buffers to the session allocator during key authentication.
- OpenSSH SFTP streams files and recursive trees up to 64 MiB using 32 KiB
  blocks. Uploads use exclusive creation and readback. Downloads verify
  the flushed temporary file against a second read before publication.
- Native SSH reports handshake duration, nonblocking call count and negotiated
  methods. Direct handshakes use socket readiness under the request deadline.
- Fixed intermittent Windows native ECDH host-signature failures. The WinCNG
  adapter now trims leading zero bytes from the fixed-width shared secret
  before libssh2 creates the SSH mpint exchange value. The local fixture
  completed 512 independent native handshakes after the fix.

## 0.10.0 - 2026-12-26

- Added opt-in `ssh` execution through the installed OpenSSH client on Windows
  and Linux with strict host verification, inherited aliases and bounded stdin.
  Native SSH reports the host key type and separates authentication from a probe.
- Improved the Windows native SSH output reader and added 128 KiB loopback coverage.
- Kept OpenSSH client exit 255 and interrupted requests with uncertain dispatch
  separate from confirmed remote exit codes.

- Updated WinGet manifests to schema 1.28.0, linked the [privacy policy](https://github.com/IoTSharp/Cordonix/blob/main/PRIVACY.md) and based submission titles on the upstream package directory.

## 0.9.1 - 2026-12-21

- Fixed a Windows build failure with Visual Studio 2022. The v0.9.0 tag did not produce a published package.
- Added Windows SFTP `upload`, `download` and read-only `compare` for files and directory trees. Transfers stream directly between `local_path` and remote `path`, create a new destination and verify the contents. A mismatch identifies the first differing path and reason.

## 0.8.0 - 2026-12-20

- Added opt-in `preserve_mixed_eol` for exact LF/CRLF edits with the original single-file commit checks.
- Added `batch_read` for up to 16 heterogeneous local reads and `read_metadata` for ZIP32 directories and managed PE assemblies. The full, local-code and codex profiles now advertise 41, 33 and 32 tools.
- Added `expect_stdout_line` on Git invocations and `auto_output_budget` on ordered execution batches. Both are opt-in.
- Added `tool_profile` and `advertised_tools` to MCP `tool_info` on Windows and Linux.
- Shared tool registration and startup guidance across both platforms. Exposed read limits, execution batch budgets and search path checks in top-level tool descriptions for clients that simplify nested schemas.

## 0.7.6 - 2026-12-20

- Removed the presentation-only `call_summary` property from expanded `execute_program` results and ordered batch step results.
- Kept `purpose` as the caller-visible reason used by progress messages and result metadata summaries.

## 0.7.5 - 2026-12-20

- Added the `codex` MCP tool profile for ordinary local coding sessions. It advertises 30 typed file, search, Git, process, execution and diagnostic tools while keeping `local-code`, `full` and direct-call validation compatible.
- Fixed the Windows test wrapper's repeated Visual Studio environment setup and Git lookup so a long inherited PATH no longer causes the batch gate to stop before running tests.

## 0.7.4 - 2026-12-15

- The v0.7.3 tag stopped at Linux packaging. Both archives now include the first-call reliability guide.
- Validate batch fields, executable and working directory before the first launch. Preserve the CLI exit status for successful commands with NUL-separated output.

- Added eight native command templates for external Git, dotnet, Docker and GitHub CLI programs. Native C11 first-attempt tests exercise a private Git fixture.
- Added strict single-encoding output decoding for UTF-8, CP936 and the `gbk` alias, independent stream status, primary failure classification and a native `--summarize-receipts` command. UTF-8 and CP936 mixed decoding is rejected.
- Added bounded ordered `execute_program` batches with full pre-validation, shared deadline, per-step results and `not_run` entries after the first failure.

- Added `cdx --run arguments.json` and `cdx --run -` for one `execute_program` arguments object. A short action and outcome go to stderr. Stdout carries the original operation JSON.
- Pointed execution and batch-read validation errors at the offending field or zero-based item. Execution validation failures identify an unstarted child.
- Added Docker and Compose action labels, filled ten missing tool summaries and corrected workspace read modes. MCP guidance asks for a visible report after each program.
- Added line-boundary paging to `diagnostic_view` and direct UTF-8 or CP936 stream readback from existing CDX-CAPTURE-1 logs. Diagnostic text fields keep complete UTF-8 characters.

## 0.7.2 - 2026-12-01

- Accept the single-release response from the GitHub endpoint saved by existing Windows installers, and verify that migration keeps that endpoint usable.

## 0.7.1 - 2026-12-01

- Added a native Windows installer and stable launch entry with GitHub/Gitee fallback, exact release checksum and runtime identity checks, and bounded two-phase automatic updates.
- Updated Codex registration examples, installation prompts and Windows workflow guidance. Added a hosted gate that exercises native installation, fallback, digest rejection, and a pending upgrade followed by a real MCP handshake.
- Verified the Windows migration guide in both archive manifests. This correction supersedes the v0.7.0 tag, whose package gate stopped publication.

## 0.6.3 - 2026-12-01

- Added GitHub CLI and HTTP request labels to `execute_program`, plus an optional caller `purpose`. MCP execution results show `call_summary` before status and process output, including when the client supplies no progress token.

## 0.6.2 - 2026-11-20

- Extended `read_files` with an optional per-item `name` that is copied into the
  ordered result. This preserves labels when replacing a bounded PowerShell
  `Get-Content | Select-Object -Skip/-First` loop without starting a shell.
- Added root-level `ssh-wrapper.cmd` and `scp-wrapper.cmd` compatibility
  launchers. They validate the selected OpenSSH/key paths, forward arguments
  unchanged, apply a bounded 10-second connection timeout by default and
  disable unattended authentication prompts while preserving the client exit
  code; the wrappers are documented as external helpers separate from native
  Cordonix SSH/SFTP.
- Added the read-only native `current_time` operation. It returns seven-digit ISO 8601 fractional seconds at a requested fixed UTC offset (default `+08:00`) and UTC, replacing the PowerShell `DateTimeOffset.Now.ToOffset(...)` pattern without launching a shell or script. Windows and POSIX use their native realtime clocks.
- Added deterministic model-free `project_facts`, `failure_loop` and `diagnostic_view`
  MCP/CLI operations. They keep evidence, contradiction, replay-blocking and unparsed
  diagnostics explicit without model calls or new dependencies.
- Expanded the development MCP surface to 39 tools (31 in `local-code`) and added bounded
  Windows/Linux focused tests for the new host-side context helpers.
- Fixed Windows and Linux package inventories and gate counts so the SSH/SCP compatibility
  wrappers and their documentation are included in published archives.

## 0.6.0 - 2026-11-15

- Published clean `ea8b86d` to GitHub and Gitee. Source/tag CI and all six release jobs pass; all 12 public asset pairs match and exact-tag provenance accepts four originals while rejecting four tampered copies. This computer upgraded from 0.5.0 with unchanged updater settings; a fresh stable-launcher MCP process verifies 0.6.0 and actual batch editing. Locked retired-directory cleanup and existing-client reconnection remain explicit in HANDOFF.

- Added `workspace_edit.edits` for 1..32 ordered literal edits using one initial memory SHA. The batch previews by default, commits all memory changes together or rolls them all back, and leaves disk writes to `workspace_commit`. A bounded UTF-8 changed-span preview, candidate SHA, per-edit counts, timeout and cancellation make the result reviewable. Existing single-edit calls remain compatible; strict CP936, BOM and EOL rules are reused.
- Fixed MCP error classification for failed anchors, rejected EOL and oversized edits. Native and real stdio regressions cover sequential dependencies, rollback of clean/dirty documents, preview truncation, exact encoded bytes and stale disk conflicts.
- Repaired pending-update archive-hash receipts, concurrent launcher log ownership and bounded Windows apply-process cleanup. Installer fixtures also exercise tampered pending packages and offline installation.
- Included both the context-efficiency plan and batch-edit contract in portable packages and corrected their stale manifest/SPDX count assertions.

- Changed automatic updates to a two-phase daily-startup flow: the hidden first-launch worker checks metadata and downloads a verified package into a pending area; the next stable-launch invocation validates and installs it, removes the replaced version directory when available, and reports the version change to the current agent on stderr. Windows and Linux installer fixtures cover the download, next-call installation and notification receipts.
- Added explicit MCP startup profiles: `full` remains the 35-tool default and `local-code` advertises 27 local coding tools using the same schemas. Unknown profiles fail clearly; direct calls retain the complete tool and argument validation contract.
- Added opt-in `execute_program` `result_mode=full|summary`, bounded Base64 tails, captured-byte counts and SHA-256 values, and caller-selected new binary capture logs using native no-replace publication. Summary omission and process truncation remain separate. Log failure returns full captured output in the same response with independent log state, without executing the command again.
- Added fixed-corpus context-efficiency measurements, unknown/failed sample accounting, exact optional tokenizer batching, and real profile/execution stdio regressions to Windows/Linux CI and release gates. Local native gates, five-round baseline, static analysis and Linux address/undefined-behavior sanitizer checks pass. Small-result median bytes increase while large-output P95 bytes decrease; tokens, billing and real agent task success remain NOT_MEASURED. Publication and installed-client adoption are separate.
- Preserved the 2026-11-12 authorized roadmap and implementation plan, and recorded the 2026-11-13 local evidence in HANDOFF. CDX-14D/E/F remain follow-up work; this version implements CDX-14G.

## 0.5.0 - 2026-11-10

- Published clean source `00e07a0` on GitHub and Gitee after source/tag CI and signing/package gates. All 12 mirrored public asset pairs match; exact-tag attestation accepts four originals and rejects four modified copies. This computer upgraded from 0.4.1 through the existing Gitee fallback and retains updater settings. Installed Windows MCP 198/198, VNC 54/54 and downloaded Linux MCP 198/198 pass; a fresh stable-launcher process exposes all 35 tools. Existing chat processes retain their previous runtime until reconnection.

- Fixed same-connection MCP overlap returning `-32001` for valid directory listings and version reads while another tool was running. Integrated the earlier unmerged bounded FIFO into both current dispatchers, preserving validation, asynchronous tools, phone sessions and result envelopes. Queued cancellation, overflow/expiry/shutdown diagnostics and actual directory/batch-read regressions retain explicit unstarted outcomes.

- Added Windows native `vnc_screenshot` to CLI/MCP: remote IPv4/IPv6, port 5900 by default, None/classic VNC authentication, complete framebuffer PNG capture and no overwrite. Reuses current-user Windows credentials or asks through a masked native dialog; supplied/prompted passwords are saved only after successful authentication. Dialog/network cancellation, limits, cleanup and credential/image outcomes remain explicit. Shared PNG encoding/publication, real RFB/MCP pixel/credential fixtures and optional native dialog tests; Linux returns `not_supported`.

## 0.4.1 - 2026-11-08

- Published clean source `d8a67cf` on GitHub and Gitee after Windows/Linux CI and tagged signing/package gates. All 12 mirrored asset pairs and four archive checksums pass public-download readback; exact-tag verification accepts four originals and rejects four tampered copies. Downloaded runtimes report the expected version/source and update command. WinGet PR #474302 has its own catalog acceptance gate; installed-client adoption remains separate.
- Reviewed all 34 MCP tools and documented every input property, including nested headers, batch items and SSH/SFTP endpoints. Clarified session-local document IDs, current-memory hashes, conditional action fields, defaults and mutation outcomes. Added real `tools/list` coverage checks for descriptions and required field names.
- Included the maintained release notes in both Windows/Linux package lists. The v0.4.0 tag is retained as a failed packaging checkpoint without published release assets; 0.4.1 carries the corrected packages.
- Clarified `create_file` tool and property descriptions: the required body is `content`, not `text`. Split path, content and encoding validation diagnostics, including an explicit rename hint for the observed `text` typo. Real MCP regressions check each failure before file creation and retain successful encoding, empty-file and no-overwrite checks.
- Added native `cdx --checkupgrade [--install-root absolute-directory]` and `tool_info.update_command` on Windows/Linux. Stable launchers start a separate background instance on the first launch of each local calendar day, retain the main process and preserve explicit opt-out. The updated launcher uses this native command with 0.4.1; older 0.3.1 binaries retain the updater-script compatibility path.
- Made daily startup checks the default without requiring a scheduler; legacy explicit enable flags can additionally register daily backup tasks. Added shared updater ownership, persisted source/proxy settings, worker identity and last-attempt receipts. GitHub remains preferred with a reserved Gitee request budget. Confirmed Windows directory-publication access/sharing failures receive a bounded retry only while the source remains and the destination is absent.
- Adopt newer updater generations from verified release packages. Documented one-time migration for existing installations, portable/package-manager boundaries and current-session versus next-start adoption. Extended real installer/launcher fixtures on both platforms.
- Require Windows/Linux portable packages to advertise and execute the native update command with real process cleanup. Linux generates its Python updater from the shell installer source, retaining the process core's shell prohibition.

## 0.3.1 - 2026-11-06

- Published from clean source `0c50aab` on GitHub and Gitee after Windows/Linux CI and tagged gates. All 12 uploaded assets match across hosts; four original archives pass exact-tag OIDC verification and four altered copies are rejected. Downloaded binaries pass 165 Windows / 166 Linux MCP checks and real patch regressions. Published 0.3.0/0.2.0 tags and GitHub asset metadata remain unchanged. Automatic WinGet submission #472267 remains a separate upstream validation and review gate.
- Fixed explicit executable candidates being skipped when inherited PATH is absent on Windows/Linux.
- Preserved POSIX executable launch spelling so Python virtual environments keep their identity; symlinks and dot segments retain actual filesystem traversal.
- Fixed POSIX stat returning a path for a different entry after intermediate symlink/`..` traversal. The returned absolute spelling now identifies the entry queried, while final links remain links.
- Corrected POSIX directory hidden-name metadata for trailing separators and terminal dot segments without changing the returned traversal path.
- Restored representable pre-1970 Windows FILETIME values as signed Unix nanoseconds.
- Excluded legacy DOS/16-bit formats from Windows native executable discovery. Propagated normalization failures and rechecked cancellation/deadlines after the last unsuccessful probe.
- Added native boundary regressions and real interpreter-launch acceptance to Windows/Linux CI and tagged gates. WinGet's separate Defender installation failure for immutable 0.3.0 is documented in `docs/winget.md`; upstream acceptance is not implied by local manifest validation.

## 0.3.0 - 2026-11-06

- Published from clean source `5b43630` on GitHub and Gitee after Windows/Linux CI. All 12 uploaded assets match across hosts; four original archives pass exact-tag OIDC verification and four tampered copies fail. Downloaded binaries expose all 34 tools and pass 165 Windows / 166 Linux real MCP checks; v0.2.0 assets remain unchanged.
- Added read-only native `stat` for absolute file metadata on Windows and POSIX. Results preserve normalized paths, distinguish files/directories/links/other, expose size/mode/hidden/system flags and timestamp precision, and keep missing, timeout and cancellation states explicit.
- Added `find_program` for bounded executable discovery. Explicit absolute candidates are checked before absolute PATH entries; Windows validates native `.exe` files, POSIX validates regular executable files, and discovery never executes a result or invokes a shell.
- Wired both tools through CLI, asynchronous MCP dispatch, documented schemas, titles, summaries and Windows/Linux build/package gates. Real MCP fixtures cover metadata, executable selection and asynchronous discovery cancellation; extracted-package checks exercise both tools under Unicode paths.
- Fixed data-query group initialization/cleanup so MSVC `/analyze /W4 /WX` passes without warning suppression. Added explicit POSIX timestamp range handling and preserved actual filesystem traversal during program discovery, with reproducing behavior tests.
- Fixed missing newlines in both capability-gap test scripts. Current Windows/Linux native, real-rg, MCP, static-analysis and sanitizer evidence is recorded in HANDOFF.md; installed-client adoption remains separate.


## 0.2.0 - 2026-11-06

- Completed selection-focused MCP descriptions and every input-property description for the five new tools, with schema coverage checks, minimal examples, client upgrade/discovery guidance and a packaged tool-selection guide. Removed the stale fixed tool allow-list from the Codex configuration example so new tools can be discovered. A fresh Codex CLI successfully invoked the query, hash and discovery tools; client completion and installed desktop adoption remain separate. MSVC static analysis C6001 in data-query group cleanup remains unresolved; normal warnings-as-errors builds and sanitizer evidence are recorded separately.
- Added five evidence-selected Windows/Linux tools: native `data_query` for JSON/JSONL/CSV projection, filtering, counting and grouping; external-rg `find_files` with complete-scan sorting and bounded offset pages; streaming `hash_file`, no-replace `copy_file` and same-filesystem `move_file`. Development now has 32 tools. Original numeric tokens, strict decoding, partial results, cancellation and output budgets remain explicit. Linux copy publication requires hard links; atomic no-replace move requires filesystem support for `renameat2`. No new core dependency is introduced. Contracts, platform limits and validation are recorded in the capability-gap batch document.

- Implemented the CDX-11E minimum MCP result mapping on Windows/POSIX stdio: malformed or unknown `tools/call` requests return JSON-RPC `-32602`, and deterministic domain failures add outer `isError: true` while preserving the inner status JSON. Partial, preview, no-match, unsupported-platform and unknown-outcome results remain text results. Added real stdio coverage for the envelope and error mapping; modern client compatibility remains open.
- Added Windows native `screenshot` capture and bounded window discovery to CLI/MCP, bringing the development surface to 27 tools. Desktop/region/window/foreground targets use explicit visible-pixel or `PrintWindow` semantics, Unicode new-file PNG output, bounded owned-child execution, cancellation and independent write/cleanup results. Uses system GDI/WIC without PowerShell or .NET; Linux returns `not_supported`. Added native pixel/PNG/process fixtures, real MCP checks and packaged documentation/example; installed-client adoption remains separate.

- Added optional HTTP `representation=both|text|base64`; the existing default, decoding status and outcome fields remain. Text mode omits duplicate Base64 only after strict decoding succeeds; binary/invalid text retains raw bytes without replay.
- Added Windows/Linux `read_files` with 1–32 validated inputs, common deadline/cancellation, independent returned-text and escaped-output budgets, preserved per-item results and explicit `not_run`. Reuses strict single-file readers and both asynchronous MCP dispatchers; opens validated original paths to preserve POSIX symlink/`..` traversal. Development now has 26 tools.
- Added independent three-round CLI/MCP acceptance, literal/encoding/hash comparisons, failure and maximum-budget counterexamples, real deadline/cancellation, POSIX path traversal and raw-response archives. Byte/call measurements remain separate from unmeasured tokens, provider cost, peak RSS and physical IO.
- Packaged the missing linked user/project documentation and batch example on both platforms; package gates now check relative Markdown targets. Audited official MCP specifications while retaining the existing legacy handshake; error mapping and modern-client compatibility remain open.
- Documented the authorized three-stage implementation program, evidence-based selection rules, parallel ownership and separate closure gates. Background jobs and design/office extensions remain planned.

- Added native Windows/POSIX `create_directory` to the C API, CLI and cancellable MCP worker. Explicit `parents`/`exist_ok` options replace ensure-directory plus absolute-path readback; results retain leaf creation and total created counts on failure. Existing files are preserved, recursive creation has a 256-directory preflight bound, and deadline/cancellation states remain explicit.
- Normalized Windows parent candidates before probing their directory entries, preserving drive roots. This fixes the file-ancestor classification exposed by the first Windows Server 2022 CI run; native fixture failures now include the status, native error and created count.
- Added native filesystem and real MCP regression coverage, including Unicode/spaces, existing directories, missing parents, file collisions, lexical normalization, invalid inputs, pre-cancellation and fixture cleanup. The development surface has 25 tools; publication and installed-client adoption are deferred to the next release.

## 0.1.0 - 2026-11-04

- Published signed Windows/Linux archives on GitHub and Gitee from clean source `6bf1e14`. All tagged gates pass; 12 uploaded assets match across hosts, four independent signature checks and four tamper rejections pass, and downloaded binaries expose 24 MCP tools. The public Windows executable passes 108 protocol checks. WinGet update PR #470229 is submitted; community acceptance remains separate.

- Integrated the v0.0.5 phone, PowerShell and process-query contract with the new communication tools and call summaries: 24 tools in total. Kept the separate native C process-query library and its checks, and retained exact original command-line/creation-time protocol regressions without changing the released MCP fields.

- Made `proxy=auto` the default for built-in HTTP/HTTPS, SSH/SFTP and TCP/Telnet/MQTT connections. Direct network connection failures trigger bounded local 7890/1080 probes and actual HTTP CONNECT/SOCKS5 negotiation; explicit direct/proxy selection remains available.
- Added native per-call HTTP bridging for SOCKS5/CONNECT tunnels while preserving original TLS hostname/system trust. WinHTTP loopback destination URLs remain direct in auto and reject explicit proxying as unsupported. Serial access stays local.
- Added shared route traces, absolute-deadline/cancellation handling and pre-send HTTP phase checks. HTTP statuses, target trust/authentication failures and uncertain dispatched operations do not trigger replay or machine proxy changes.

- Added native `http`, `network`, `serial` and `sftp` MCP/CLI tools. HTTP(S) uses WinHTTP; TCP/Telnet and MQTT CONNECT/QoS0 use Winsock; serial uses Windows COM APIs; SFTP reuses the approved static libssh2. No additional runtime package is required.
- Added real HTTP/proxy/TLS, TCP/Telnet/MQTT, native serial API and SFTP fixtures with independent mutation/outcome/cleanup states. New backends return `not_supported` on Linux; physical serial acceptance is separate.
- Fixed demonstrated SFTP interrupted-open result classification and handle cleanup. Lost mutation replies remain UNKNOWN; per-call libssh2 allocation accounting verifies local cleanup, including cancellation after open.
- Documented protocol decisions, focused limits and deferred FTP/FTPS, and packaged typed request examples.

- Added deterministic C11 per-call summaries in MCP result `_meta["cordonix/summary"]` and opt-in standard progress messages. Existing program/argv/path/range fields describe program purpose and operation targets without extra model calls, input fields or summary text in model-visible content. Client rendering remains a separate gate.
- Added a native C `ssh` MCP/CLI client using statically linked libssh2 1.11.1 and Windows CNG: direct IP, direct-tcpip SSH jump and configurable PTY bastion target selection, with no external SSH/product helper process.
- Added Windows Generic Credential and supported in-memory private-key authentication, independent host-key pins, optional interactive root elevation/UID guard, bounded cancellation/output and explicit remote UNKNOWN outcomes. Linux returns `not_supported`.
- Added a real loopback SSH protocol acceptance fixture, request examples, native SSH guidance and packaged BSD-3-Clause notices. Release, installed-client adoption and deployed-bastion acceptance remain separate.
- Fixed a reproduced MCP worker race where a sequential request arriving after the prior response could still receive busy. The dispatch loop now joins the completed worker before emitting its final response, preserving progress notifications and cancellation.

- Clarified the existing native `Get-Content -LiteralPath | Select-Object -Skip M -First N` equivalent in MCP read-tool descriptions, parameter guidance and bilingual examples: `start_line=M+1`, `line_count=N`.
- Clarified Windows executable/script routing and child-versus-client deadlines in the MCP execution schema and bilingual guidance. Expanded the PowerShell gate to all discovered application paths (at most eight), including both Store aliases, with real script-failure and timeout-cleanup checks. The existing 0.0.5 path fix remains unchanged.

- Added WinGet manifest templates for `IoTSharp.Cordonix`, generation from verified published Windows archives, and a follow-up workflow that submits community repository update PRs when `WINGET_TOKEN` is configured. Microsoft validation, review and source indexing remain separate from GitHub/Gitee release publication.

## 0.0.5 - 2026-11-02

- Published signed Windows/Linux archives on GitHub/Gitee after all tagged gates passed. This machine's existing hourly task naturally upgraded 0.0.4 to 0.0.5 from Gitee at 03:27:03 Asia/Shanghai, with exit 0 and matching release SHA-256. A fresh MCP connection through the unchanged stable launcher returns all 19 tools and the clean release revision; existing connections keep their earlier processes.

- Added user-requested bounded ANCS link retries: initial uncached service discovery retries an unreachable connection at most five times after the first attempt, with a cancellable 500 ms interval and the original request deadline. Results report attempt/retry counts and exhaustion; the GUI displays them and permits 60 seconds for a notification request.
- Live retry acceptance on 2026-11-01 succeeded on attempt 2 after one retry: both ANCS subscriptions opened and three existing Apple Phone notifications were read. No new WeChat event was observed during that request.
- Added a bounded native Windows `GattSession` keep-alive before ANCS service discovery. The 2026-11-01 live check still reports `connection_failed`/`0x8007048F` at `ancs_service_discovery` for the current paired iPhone, so the result remains a BLE link diagnostic rather than a permission verdict; no automatic reconnect was added.
- Fixed ANCS collection stopping after the first existing notification: one subscription now receives up to `max_entries` events under the original deadline, with `collection_status`, `notification_count` and explicit partial results on failure. The native GUI preserves partial content, distinguishes new/updated/existing/removed events and flashes only for new arrivals. Eight Windows FIFO/collection regression checks cover batching, bounds, timeout, cancellation and partial failures.
- Fixed ANCS source-queue overflow when a phone replays many existing notifications during subscription. The bounded source queue now drops the oldest preexisting events, keeps data-attribute overflow explicit and reserves one result slot for a new event; the result reports `source_events_dropped` and `preexisting_events_discarded`. A live GUI run captured a new WeChat event (`com.tencent.xin`, `preexisting=false`) after discarding 511 existing events.
- Fixed ANCS lookup when a phone's classic and LE addresses differ by resolving Windows device-container membership. Corrected ANCS attribute request lengths, fragmented UTF-8 response parsing, callback buffering and cancellation/deadline handling. GUI diagnostics include the failing stage. Fresh user-confirmed pairing resolved the earlier `0x8007048F` service failure; subscription and content retrieval passed for existing Apple Phone and new WeChat notifications.

- Added `call_history` PBAP combined-call pages and bounded display `items`/`preview_status` alongside original hashed vCard/MAP data. Reworked the native phone window with embedded common-controls v6, system fonts, per-monitor DPI, light/dark and high-contrast handling, per-feature access checks, iPhone permission guidance, paged previews and cancellable SMS waiting. Pairing/connection is never reported as blanket authorization; added a separate ANCS BLE/GATT `app_notifications` action for current-window application notifications such as WeChat; notification history, permanent subscriptions and audio remain outside the contract.
- Added experimental `phone` CLI/MCP operations in pure C11: Windows native RFCOMM, MAP SMS and bounded inbox-change waits, PBAP contact pages, HFP call control/incoming-call waits and snapshot-checked SMS/verification-code reads. No .NET bridge or new third-party runtime is required. Mutations preview by default; uncertain submission outcomes remain `unknown` without automatic retry.
- Real iPhone tests reused an existing Windows pairing: one authorized SMS and short outgoing call were confirmed received by the user, with active/idle state readback around hangup. A later PBAP page returned one contact with a telephone field and MAP returned five metadata entries. Incoming events, answering, private message/code reads and audio are not claimed as accepted. Linux device operations return `not_supported`; phone support remains experimental.
- Added native Windows adapter discovery, `pair`/`unpair` and a Chinese `--phone-ui` window. Human code confirmation is topmost and defaults to No; pairing deletion asks for the selected phone and independently reads back Windows state. Discovery/removal and foreground confirmation passed hardware checks. Fixed post-confirmation authentication failure by using the Windows device-pairing C ABI; the second iPhone now freshly pairs and retains an HFP connection, with the connected display confirmed on both sides. Response-stage diagnostics omit pairing codes.
- Added owner-scoped HFP `connect`/`disconnect`/`connection_status`, a bounded connection lease, health checks and cleanup on expiry/disconnect/exit. GUI and MCP sessions own separate sockets; MAP/PBAP remain per-operation. Real socket lifecycle checks cover cancellation/deadlines, remote close and ownership cleanup; native GUI smoke joins the Windows final gate. No automatic reconnect, installed helper service or computer audio is introduced.
- Included phone protocol fixtures in both native gates and added three real MCP preview/validation checks. Corrected the existing process-query test to accept a documented byte-capped result only when `truncated=true`; path, command-line and creation-time fields remain best-effort and may be `null` for inaccessible processes.

- Removed the Windows `pwsh.exe` MSI-path restriction so saved PowerShell 7 scripts can use Microsoft Store or portable installations. Existing `-File`, absolute script-path and forbidden-shell/command checks remain; real CLI/MCP PowerShell regression checks join `eng\test.cmd`.
- Added native read-only Windows `query_processes` to the C API, CLI and asynchronous MCP worker, preserving original command lines and exact creation times with explicit partial/timeout/cancellation/output-limit states. Linux returns `not_supported` without an interpreter fallback.
- Added focused native and MCP checks for the new operation: 2/2 native checks and 2/2 MCP checks on each platform. Windows and Linux full gates keep the POSIX `not_supported` boundary explicit; release packaging and installed-client adoption remain open.
- Made the Windows test harness locate Visual Studio Professional installations, preserve Git/system tools after `VsDevCmd`, fall back to the available PowerShell 7 executable and report a missing ripgrep installation as `NOT_RUN` while still running the Git adapter checks.

## 0.0.4 - 2026-10-30

- Added GitHub Actions OIDC artifact provenance for both release archives through the official, commit-pinned attestation action. Sigstore bundles accompany the immutable archive assets on GitHub and Gitee.
- Independent verification binds the artifact digest, repository, workflow, source commit and release tag. This is artifact provenance signing, not Windows Authenticode.

## 0.0.3 - 2026-10-30

- Added per-child environment overrides, including deletion and empty values, without mutating the parent. Real process checks cover Unicode, platform name matching and simultaneous child isolation.
- Added parsed external ripgrep JSON and Git porcelain v2 NUL adapters, with raw byte preservation, rename paths and distinct no-match/failure/limit states.
- Added independent Linux client acceptance across ext4/tmpfs/9p, a 60-round/600-second finite soak, and explicit crash-before-commit disk readback.
- Added actual Windows/Linux natural scheduler acceptance scripts and failure/cleanup regressions; first natural invocations have passed while hourly recurrence is recorded separately.
- Added embedded build revision/dirty readback, clean-release provenance checks, official SPDX 2.3 schema validation and same-environment compiler reproducibility gates.
- Added a fixed 128 KiB fresh-versus-memory read benchmark. OS I/O counters include pipes; physical disk I/O and model token counts remain unmeasured.

- Clarified flat argv versus PowerShell named array binding, call-scoped cleanup for persistent browser launchers, and output decoding versus process status in MCP tool descriptions and bilingual usage guidance.
- Exposed existing active-process observations before and after cleanup through `execute_program`; retained process ownership and exit-status behavior. Added real MCP coverage for successful-root descendant cleanup and independent encoding/process results.

- Added native `create_file` to CLI/MCP and the public C API: strict declared encoding, same-directory temporary writes, no replacement of existing paths, cancellation and explicit write/cleanup results.
- Added 20 native create-file checks on each platform and eight shared real MCP checks; the original create-file batch passed 225 Windows and 211 Linux checks.
- Added a separate real ext4 MCP gate and CI step for invalid UTF-8 directory entries, owner/group/mode and external permission changes. ACL/xattr non-preservation remains explicit.
- Verified real Windows Task Scheduler registration, one manually triggered hourly-update action, completion and removal in an isolated public-v0.0.2 installation (seven checks). Natural periodic firing and Linux scheduler registration remain separate.

## 0.0.2 - 2026-10-29

- Published Windows x64 ZIP and Linux x64 tar.gz on GitHub and Gitee from `c41ab22` through a fully passing tagged workflow.
- Added verified bootstrap installation, hourly user update support and a copyable AI setup prompt; both platforms passed real 0.0.1-to-0.0.2 package upgrade checks.
- Fixed original annotated-tag mirroring, Linux checksum paths/SPDX metadata and the reserved Windows encoding fixture filename.

## 0.0.1 - 2026-10-29

Initial native runtime release, published on both platforms from `586a240`. The detailed implementation and follow-up additions are listed below; the install/update and mirror fixes are included in 0.0.2.

### Added

- Windows and Linux bootstrap installers with exact release-asset selection, SHA-256 and native runtime verification, bounded GitHub/Gitee fallback, preserved previous versions and stable MCP launch paths.
- Optional hourly user updates through PowerShell 7 / Task Scheduler on Windows and systemd user service/timer on Linux; isolated HTTP, rollback and scheduler-definition gates.
- A recovery workflow to mirror an existing GitHub release to Gitee without rebuilding or overwriting published assets.

- Initial Cordonix product charter, short form `cdx`, roadmap identifiers and eight agent rules.
- Native C11 CLI JSON request mode and persistent MCP stdio mode.
- Windows process ownership, literal argv, bounded output, cancellation and whole-Job cleanup.
- Session documents with exact SHA/count edits, repeated memory reads/search and explicit single-file commits.
- Strict UTF-8/BOM, UTF-16LE/BE BOM and explicit CP936/GBK preservation and lossless transcoding.
- Linux backend with literal UTF-8 argv, process-group ownership, nonblocking pipes, timeout/cancellation and bounded cleanup observation.
- Linux regular-file document commits using same-directory temporary files, fsync, rename, identity/SHA checks and readback; owner/group/mode preservation.
- Linux C11 build and native process/document/JSON/stdio gates, including output backpressure and SIGTERM cases.
- Human-readable Chinese MCP tool titles that distinguish memory edits from disk commits, while retaining tool identifiers.
- Deterministic Windows portable ZIP, SHA-256 manifest and sidecar, packaging-checkout provenance, SPDX 2.3 file inventory, and extraction/CLI validation.
- Versioned builds through the `CDX_VERSION` compile contract, with tagged `vMAJOR.MINOR.PATCH` Windows/Linux release packaging and checksum assets.
- GitHub `IoTSharp/Cordonix` release workflow with optional Gitee source mirroring and dual-platform asset publication through a protected `GITEE_TOKEN` secret.
- Installation and update guidance with a copyable AI prompt, exact asset selection, SHA-256 verification, bounded GitHub-to-Gitee fallback and rollback-aware Codex configuration switching.
- Apache-2.0 license, contributor/security guidance and bilingual README.

- One-shot `read_file` with explicit encoding and 1-based line ranges, also available through CLI `--request`.
- Line-range mode for `workspace_read`, with whole-line byte limits, EOF/next-line metadata and disk/memory source distinction.

- Tail (`tail_lines`) and complete decoded-text (`raw`) modes for disk and memory reads, with explicit output-limit errors instead of partial complete-read results.
- Portable ZIP includes the first-lines, line-range, tail and raw request examples referenced by the README.

- Native `list_directory` and `resolve_path` tools for bounded, nonrecursive hidden-aware directory queries and normalization of existing absolute filesystem paths, with explicit missing/permission/encoding states.

- Native `verify_encoding` batches with explicit encoding, expected path count, lexical root preflight, per-file metadata and conservative failure/NOT_RUN reporting.
- Pure path normalization and containment helpers shared by filesystem queries and batch preflight, without filesystem access during validation.

### Changed

- Shared document edit, conversion, encoding/EOL metadata and cleanup logic between Windows and Linux; kept file and encoding APIs in platform sources.
- Portable public path and cancellation types preserve the Windows C types; Linux execution results use `posix_error`.
- Shared native JSON and MCP behavior tests run on both platforms.
- GitHub Actions now defines Windows portable-package and Linux native gates.
- Tagged release CI now builds and verifies Windows x64 ZIP and Linux x64 tar.gz assets, publishes the GitHub release, mirrors the tag to Gitee and uploads the same assets when the Gitee repository and secret are configured.
- Canonical repository links use `IoTSharp/Cordonix`; the former `maikebing/Cordonix` URL remains only as a redirect target.
- MCP encoding verification reuses the active worker for notification/EOF cancellation; busy messages describe an active operation.
- Roadmap progress uses emoji markers with separate PASS/FAIL/UNKNOWN/NOT_RUN evidence.

### Fixed

- Gitee source mirroring preserves the original annotated tag object instead of the lightweight event tag produced by Actions checkout.
- Linux package checksums resolve relative filenames from the package directory; SPDX verification codes, package relationships and checkout provenance now carry actual content evidence.
- Windows encoding fixtures avoid the reserved `nul.txt` device name, so the hosted Windows gate exercises a real NUL-containing file.

- Linux UTF-8 validation rejects historic iconv sequences above U+10FFFF.
- Linux execution preserves the calling process when a child closes stdin, accepts root cwd, and keeps cleanup bounded after the root exits or closes its streams.
- Linux MCP stops dispatching buffered requests after output failure or interruption, cancels active work on EOF, and restores inherited stdout flags.
- Windows packaging resolves one Git executable when multiple installations are available and emits UTF-8 subprocess diagnostics.
- Encoding verification rejects a BOM-selected decoder that conflicts with the declared encoding instead of reporting a false declared-encoding pass.
