# SSH clients

The `ssh` and `sftp` tools select one backend before opening a connection.
Check the live full-profile schema for `auto`, `profile` and the desired action.
Version 0.10.0 only offers explicit OpenSSH script execution. Older builds may
ignore unknown fields. Never replay an uncertain operation on a second client.

## Select a backend

`backend=auto` is the default in this source tree. The first applicable row wins.

| Input | Selected backend | Reason |
| --- | --- | --- |
| Explicit `native` or `openssh` | The requested client | `explicit` |
| Host-key probe | Native Windows | `host_key_probe` |
| Jump, interactive or GateShell route | Native Windows | `native_route` |
| `target.agent=true` | Native Windows | `native_agent` |
| Windows Generic credential or host-key pin | Native Windows | `credential_alias` or `pinned_host` |
| Dedicated known_hosts file | OpenSSH | `known_hosts` |
| Trusted alias or DNS name | OpenSSH | `host_alias` |
| Direct IP with a key file and no native pin | OpenSSH | `openssh_identity` |
| Other literal IP | Native Windows | `literal_ip` |

A bare IP never implicitly enables an agent. Use `target.agent=true` for
the native Windows client or `backend=openssh` for system client defaults. A pinned identity always
requires native support. A probe never becomes an OpenSSH login. Unsupported
combinations and unavailable platforms fail without changing trust models.
Check `backend_requested`, `backend` and `backend_reason`. Neither client
retries with alternate trust settings or a different backend after failure.

## Reuse server profiles across projects

Use the same trusted UTF-8 JSON file across working directories. The default
is `%USERPROFILE%\.cordonix\ssh-profiles.json` on Windows and
`$HOME/.cordonix/ssh-profiles.json` on Linux. An explicit absolute
`profiles_path` selects a different file. No project directory is searched.
Keep the file private to its owner. Cordonix reads it on each call and
does not create, update or enumerate it.

```json
{
  "lab": {
    "target": { "host": "trusted-lab-alias" },
    "proxy": "direct"
  },
  "station": {
    "target": {
      "host": "192.0.2.10",
      "credential": "lab-operator",
      "host_key_sha256": "REPLACE_WITH_VERIFIED_64_HEX_DIGEST"
    }
  }
}
```

For example, send `{"profile":"lab","action":"execute","script":"hostname\n"}`
to `ssh`. To inspect a remote file send
`{"profile":"lab","action":"stat","path":"/srv/report"}` to `sftp`.
Profile names use 1–80 ASCII letters, digits, dots, underscores or hyphens.
The file is limited to 256 KiB. A selected entry accepts only `target`,
`bastion`, `route`, `backend`, `proxy`, `interaction` and `known_hosts_path`.
Do not combine these fields with a profile in the request. Keep passwords,
private key material, scripts, deadlines and write permissions out of the file.
Each call supplies its own operation and consent. Trust all local paths and
the referenced OpenSSH configuration before using a profile.

## Reuse a verified connection

On Windows MCP, include `reuse_ms` on **each** native `ssh` execute or
`sftp` call that may use or retain a connection. Set the idle lifetime
after the call to 1000–300000 milliseconds. Keep this field outside
the profile. Omitting it runs an independent operation. Use a direct
target or a jump with both keys pinned. Probes, interactive routes,
tunnels, standalone CLI calls and system OpenSSH cannot opt in.

Send these two `ssh` argument objects separately on one MCP connection
using the pinned `station` profile above.

```json
{"action":"execute","profile":"station","reuse_ms":30000,"script":"hostname\n"}
```

```json
{"action":"execute","profile":"station","reuse_ms":30000,"script":"id -u\n"}
```

The session owns at most one idle transport in addition to its listeners.
Each request opens a new exec channel or SFTP subsystem. Shell state, output
limits, write permission and cancellation belong to the individual request.
Each call reloads the profile and authentication material. The lookup includes
the route and proxy policy, both endpoints' addresses, ports, pins, users,
credential names and vault revisions, or key paths and key contents.
Equivalent resolved settings can share a connection. A changed identity,
pin or route cannot borrow the previous login. A first hop that used a
fallback proxy is never retained.

| Result | Interpretation |
| --- | --- |
| `connection_reused=true` | This request used an earlier verified transport. Authentication and verification flags describe that transport. `handshake_calls` and `handshake_ms` are zero and `proxy.status` is `reused`. |
| `connection_retained=true` | The request released its channel and returned the transport to the session. The next call checks eligibility and expiry. |
| `cleanup_complete=true` | Request-owned resources were released. Deliberately retained session resources are excluded from `session_allocations_remaining`. |

The session checks for expiry or a closed socket on its idle tick and
checks the deadline again before reuse. A busy worker can delay physical
cleanup. Expired connections cannot be reused. Cancellation, a timeout,
an unconfirmed channel result or a transport failure discards the active
connection. MCP shutdown releases the idle connection. If a disconnect
happens during dispatch the result can be `unknown`. Check the remote
effect independently. Cordonix never reconnects to replay the request.

## Forward a local port in one Windows MCP session

Both backends provide local forwarding on Windows. A pinned native endpoint
accepts a credential or key, directly or via a pinned jump. OpenSSH accepts
a trusted alias, agent or key file with strict known_hosts. The SSH peer opens
a TCP connection to `remote_host:remote_port` for each accepted client.
This example targets the SSH server's loopback service through `station`.

```json
{
  "action": "tunnel_create",
  "profile": "station",
  "remote_host": "127.0.0.1",
  "remote_port": 8080,
  "ttl_ms": 60000
}
```

To use the OpenSSH profile shown above, replace `station` with `lab`. With
an inline endpoint, the equivalent request looks like this.

```json
{
  "action": "tunnel_create",
  "backend": "openssh",
  "target": { "host": "trusted-lab-alias" },
  "remote_host": "127.0.0.1",
  "remote_port": 8080,
  "ttl_ms": 60000
}
```

OpenSSH first checks effective configuration with `ssh -G`. Use a trusted,
stable configuration without extra local, dynamic or remote forwarding rules.
Cordonix runs the client in the foreground with `-N -L`, no connection sharing
and `ExitOnForwardFailure=yes`. A Windows Job Object owns the client and its
descendants. Creation checks that the child's PID owns the requested loopback
listener. No test traffic is sent to the destination.

Read `tunnel_id` and `local_port` from the result. The listener binds only
`127.0.0.1`. Omit `local_port` to allocate one or request a port from 1 to
65535. Local users with access to this loopback port can use the forward.
Limit its lifetime and close it promptly.

| Action | Other fields | Result |
| --- | --- | --- |
| `tunnel_list` | None | Session-owned endpoints and IDs |
| `tunnel_get` | `tunnel_id` | State, endpoints, remaining time and counters |
| `tunnel_check` | `tunnel_id` | `completed` while active, `inactive` after expiry or worker exit |
| `tunnel_close` | `tunnel_id` | Stops the listener and current relay. Check `cleanup_complete` |

The session permits four listeners. Native SSH multiplexes up to eight
concurrent clients on one authenticated session. OpenSSH manages its own
channel limits. Check `backend` and `active_connections` on get, list or
check. Native counts open SSH channels. OpenSSH counts established loopback
connections owned by the client PID. An unavailable socket snapshot gives a
null count. Only native tracks cumulative `connections` and `failures`.
OpenSSH returns null for both. Verify application traffic separately.

`ttl_ms` defaults to 300000 and accepts 1000–1800000. `timeout_ms` bounds
setup. Expired IDs can be reclaimed by a later create. Close, expiry and MCP
shutdown stop the listener and all its streams. Separate CLI calls, Linux
and interactive bastions cannot own these tunnels.

## Execute through system OpenSSH

To check an already configured alias, use these MCP arguments. Replace the
example alias with a trusted entry. A successful `hostname` readback lets
you compare the returned name with the expected asset.

```json
{
  "backend": "openssh",
  "action": "execute",
  "target": { "host": "example-gpu" },
  "script": "hostname\nid -u\n",
  "timeout_ms": 15000
}
```

This backend launches the system OpenSSH executable directly through the
bounded process core. Windows uses the system directory's `OpenSSH\ssh.exe`.
Linux uses `/usr/bin/ssh`. Supply `target.host` as a plain alias, DNS name
or IP. Omitted `target.user` and `target.port` inherit client settings.
An optional existing absolute `target.private_key_path` adds an identity
with `-i` and `IdentitiesOnly=yes`. Other configured IdentityFile entries can
still apply. Omit it to retain normal agent and key selection.

Pre-register the host key through a trusted channel. The client forces
`StrictHostKeyChecking=yes`, `UpdateHostKeys=no` and `BatchMode=yes`.
To select a dedicated trust file, supply an absolute existing
`known_hosts_path` at the top level. In this mode global host files and
KnownHostsCommand are disabled. Supply literal paths without substitutions.
The typed native fields `credential`, `host_key_sha256`, `bastion` and
`interaction` are rejected. There is no password input or probe action. For file operations see [OpenSSH SFTP](native-sftp.md).

Use only trusted OpenSSH configuration. Its rules, including matching,
identity providers and configured proxy helpers, run under the local user.
Only `route=direct` is accepted. The default `proxy=auto` leaves route
selection to OpenSSH, while `proxy=direct` sets `ProxyCommand=none`.
Neither uses Cordonix HTTP/SOCKS discovery. The native `proxy` result stays
`not_run`. Cordonix disables PTY, connection sharing, forwarding, background
mode and LocalCommand for this call. No persistent listener is created.
The only remote command is `bash -s`. Send LF script bytes on stdin.
`require_root` prepends a UID guard. The process deadline, cancellation,
combined output limit and strict stream decoding apply to the entire call.
Client diagnostics share stderr with remote errors.

OpenSSH exit codes 0–254 report the command's exit status. A nonzero remote
exit can still confirm successful authentication. Exit 255 is ambiguous,
even when it follows output. In that case `client_exit_code` is 255,
`status` is `openssh_error`, `remote_outcome` is `unknown` and
`exit_code` is null. After interruption, unconfirmed dispatch and trust
flags are null. Never infer rollback from client cleanup. OpenSSH verifies
the server itself and does not expose the negotiated key in this result.

## Native backend

The native `ssh` MCP and CLI operations use C11 and statically linked libssh2
1.11.1. The Windows build keeps CNG for its existing RSA, ECDSA, KEX and
packet cryptography and adds a statically linked OpenSSL provider for Ed25519
when the project-local OpenSSL libraries are installed. They open sockets and SSH channels in the Cordonix
process. They do not start OpenSSH, PowerShell, .NET, a skill script or a
vendor client. The upstream BSD-3-Clause license is included in packages.
The initial implementation is Windows only; Linux returns `not_supported`.

## Choose a route

| `route` | Connection | Host identity |
|---|---|---|
| `direct` | TCP to `target`, followed by SSH handshake/authentication | Verified pin or known_hosts |
| `jump` | SSH to `bastion`, SSH direct-tcpip channel to `target`, second SSH handshake/authentication inside that channel | Both keys verified independently |
| `interactive` | SSH to `bastion`, PTY shell, explicit target selection and optional `su - root` | Bastion key verified, asset trust managed by the bastion |
| `gateshell` | Named profile, direct first hop, numbered USM menu, DPAPI and mandatory UID check | Bastion pin or known_hosts plus matching menu row |

Endpoints accept literal IPv4 or IPv6 addresses, ports 1–65535, a user and an
authentication source. DNS lookup is outside this initial bounded interface.
There is one bastion per call. By default, probes, script execution and file
transfers release the transport before returning. Opt in to
[connection reuse](#reuse-a-verified-connection) for repeated calls.
Only `tunnel_create` retains a listener.

`proxy` defaults to `auto`. The first outbound TCP connection (target for
direct SSH, bastion for jump/interactive SSH) uses [local proxy fallback](local-proxy.md)
after a direct connect failure. A connected SSH handshake, host-key or
authentication failure does not start another route. Proxying the first hop
does not change the selected bastion or bypass its audited asset selection.

`action=probe` observes a SHA-256 host-key digest as 64 hexadecimal characters.
Verify that digest through an independent trusted source before using it as
`host_key_sha256` with `action=execute`. A probe is an observation, not trust
establishment. Compare the corresponding `host_key_type` and digest for the
same endpoint. A server can offer several different host keys. For a jump
the outer key type is `bastion_host_key_type`. The `target_authenticated`
and `bastion_authenticated` flags report completed SSH user authentication
separately from server identity. A jump probe needs the bastion's pinned key and authentication
to reach the target. An interactive probe observes only the bastion key.

## Supply authentication

Use `credential` to name a Windows **Generic Credential**. Its `UserName` is
the SSH user, unless the endpoint supplies `user`. Its secret blob must be
UTF-16LE, optionally ending with one NUL, as used by Windows Credential
Manager. The native client reads the entry through `CredReadW`, converts it
strictly and clears secret memory after use. Missing aliases fail explicitly.
The MCP request rejects plaintext `password` fields. No credential is written
or migrated from another product's vault by this operation.

Alternatively supply `user` and an absolute `private_key_path`. The key is
read with UTF-16 Windows file APIs, kept in memory and limited to 64 KiB.
Unencrypted RSA PEM authentication is covered by the native protocol tests.
WinCNG supports RSA and configured ECDSA algorithms. The native agent
path can also sign with an Ed25519 user key on a server with a supported
host key. The hybrid build uses OpenSSL for Ed25519 host-key verification
and unencrypted Ed25519 private-key parsing while retaining WinCNG for the
existing paths. MFA requires operator intervention.

## Diagnose a route and bootstrap a passwordless key

Use `action=diagnose` before changing a target. It makes one bounded native direct connection and runs a fixed read-only command. The result separates TCP connection, SSH handshake, host-key verification, user authentication and remote command completion through `stage`, `error_kind`, `target_ssh_verified`, `target_authenticated` and `remote_outcome`. It does not run a caller script.

Use `action=bootstrap_key` for a one-time password-to-key migration. Supply a Windows Generic Credential alias, an existing private-key path and an existing OpenSSH public-key file. The target may contain both `credential` and `private_key_path` for this action only. Cordonix reads the credential once, installs the exact public-key line into the remote user's `~/.ssh/authorized_keys`, applies the usual private permissions and opens a second SSH connection using the private key. It reports `key_installed` and `key_auth_verified` separately.

The operation never accepts a plaintext password and never writes the local profile or credential vault. It requires native host trust. Use a verified `host_key_sha256` or an existing `known_hosts_path`.

```json
{
  "action": "bootstrap_key",
  "backend": "native",
  "target": {
    "host": "192.0.2.7",
    "port": 22,
    "user": "operator",
    "credential": "station-operator-password",
    "private_key_path": "C:\\Users\\operator\\.ssh\\station_ed25519",
    "host_key_sha256": "REPLACE_WITH_VERIFIED_64_HEX_CHARACTERS"
  },
  "public_key_path": "C:\\Users\\operator\\.ssh\\station_ed25519.pub",
  "timeout_ms": 30000
}
```

If `key_installed=true` and `key_auth_verified=false`, the remote mutation is known and the second authentication still needs investigation. Reconcile that result before repeating the bootstrap. After a successful migration, use the same target with only `private_key_path` for normal `execute` calls. Keep the host key pin or trust file in the named profile used by later calls.

## Use existing Xshell sessions

Existing `ssh` actions remain available, including `probe`, `execute`, `diagnose`, `bootstrap_key`, the `tunnel_*` actions, profiles, known_hosts, agent identities, jumps and interactive bastions. Xshell compatibility adds two actions on Windows without changing those routes.

Use `action=xshell_scan` to inspect bounded Xshell `.xsh` session files. The result contains the session path, name, Xshell version, protocol, host, port, user, authentication method, password storage status and private-key path. Password contents and other secret material are never returned. Set `xshell_root_path` to one absolute session directory when the standard locations do not apply. `xshell_max_entries` accepts 1 through 10,000. When the root is omitted, the scan checks the standard NetSarang Computer and NetSarang locations under the current user profile and `%APPDATA%`, covering Xshell versions 4 through 9.

```json
{
  "operation": "ssh",
  "arguments": {
    "action": "xshell_scan",
    "xshell_root_path": "C:\\Users\\operator\\Documents\\NetSarang Computer\\8\\Xshell\\Sessions",
    "xshell_max_entries": 10000
  }
}
```

Use `action=xshell_connect` with one `xshell_session_path` returned by the scan. Cordonix reads the session natively, decodes a password when the current Windows identity can use the Xshell format, or uses the configured private-key path. It then performs a native SSH login and a fixed read-only marker command. Xshell is not started. Password material stays in process memory, is never returned, and is cleared after the operation.

The action requires either `xshell_host_key_sha256` with an independently verified 64-hex host-key digest or `xshell_known_hosts_path`. These trust fields cannot be combined. `xshell_wait_ms` is the native SSH login deadline and accepts 1 through 300,000 milliseconds. `remote_outcome` describes the native SSH marker command. `target_authenticated` and `target_ssh_verified` remain separate observations.

```json
{
  "operation": "ssh",
  "arguments": {
    "action": "xshell_connect",
    "xshell_session_path": "C:\\Users\\operator\\Documents\\NetSarang Computer\\8\\Xshell\\Sessions\\station.xsh",
    "xshell_host_key_sha256": "REPLACE_WITH_VERIFIED_64_HEX_CHARACTERS",
    "xshell_wait_ms": 30000
  }
}
```

Sessions protected by an Xshell master password need that password to be supplied through a separate protected integration before Cordonix can use the saved password. The current native path reports `credential_error` and keeps the encrypted value out of the result. Private-key sessions can continue when their configured key file is readable. Xshell actions return `not_supported` on POSIX. They do not modify session files, Xshell credential storage or Cordonix profiles.

## Native Windows identity and host trust

### Build the Windows release with Ed25519

From the repository root, run PowerShell 7 with Visual Studio vcpkg
on PATH. The working directory selects the pinned `eng/vcpkg.json`.
The installation stays under the ignored build directory.

```powershell
$root = Join-Path (Get-Location) 'build/ssh-deps'
New-Item -ItemType Directory -Force -Path $root | Out-Null
Push-Location eng
try {
    vcpkg install --triplet=x64-windows-static "--x-install-root=$root/installed" "--x-buildtrees-root=$root/buildtrees" "--x-packages-root=$root/packages" "--downloads-root=$root/downloads"
    if ($LASTEXITCODE) { throw 'OpenSSL installation failed' }
} finally {
    Pop-Location
}
$env:CDX_SSH_CRYPTO = 'hybrid'
.\eng\test.cmd
```

The default build selects `hybrid` when project-local libcrypto is available.
Set `CDX_SSH_CRYPTO=wincng` to build with WinCNG alone. Release builds
require `hybrid`. Verify `native_ssh_crypto` in Windows `tool_info`.

### Select the trust file and user identity

Set `backend=native` explicitly for a key file with an existing
`known_hosts_path`. For an unpinned native key file or agent, the default
is `%USERPROFILE%\.ssh\known_hosts`. Literal and hashed names are matched
against the exact IP for port 22 or `[ip]:port` otherwise. A changed key,
revocation, wrong port or unsupported host algorithm stops before user
authentication. The file is read only. Keep host aliases, certificate
authorities and SSH config expansion on the OpenSSH backend.
Use one trust source per request. Explicit files cannot override a pin.
Native reuse requires pinned, non-agent endpoints.

For agent authentication use `user` and `agent=true` on the endpoint.
The native client contacts the local Windows OpenSSH agent pipe, honoring
a local `SSH_AUTH_SOCK`. It selects a single identity. With multiple keys
provide `agent_key_sha256`, the 64-hex SHA-256 of the public key blob.
It never cycles through identities or switches to a different backend.
The agent and host digests identify different keys. For example,

```json
{"operation":"ssh","arguments":{"action":"execute","backend":"native","proxy":"direct",
 "target":{"host":"192.0.2.7","user":"operator","agent":true},"script":"id -u\n"}}
```

## USM GateShell with the existing DPAPI vault

For Windows automated commands, bind the route in the default user profile
file only. The fixture addresses in [the example](../examples/ssh-gateshell-profile.json)
are placeholders. Supply the actual authorized asset number, host, user and
bastion. Keep the existing vault at
`%USERPROFILE%\.codex\secrets\usm-gateshell-ssh\credentials.json`.
The native client reads the existing CurrentUser entries, including UTF-8 BOM,
for the bastion alias, `asset-<ip>` and `root-<ip>`. It does not create or
modify credentials. The asset must be an IPv4 SSH endpoint on port 22.
The profile fixes the direct proxy policy and the audited first hop.
GateShell rejects arbitrary profile paths, connection overrides, SFTP,
tunnels and connection reuse.

Send this JSON via stdin to `cdx.exe --request -`, or pass just
`arguments` to an MCP `ssh` tool that advertises `gateshell`.

```json
{"operation":"ssh","arguments":{"profile":"lab-usm","action":"execute","require_root":true,
 "timeout_ms":45000,"script":"test \"$(id -u)\" -eq 0 || exit 77\nid -un\nhostname\n"}}
```

The client waits for the numbered menu, selects the row, checks the address,
port, protocol and account, then confirms the selection. It checks the
asset challenge before sending the corresponding secret. An explicit refusal
or host verification prompt stops the exchange. After `su - root` it verifies
the UID using a random marker before sending the script. The script also
gets a UID guard. Read `asset_selected`, `root_verified`, `remote_outcome`
and `exit_code` in the JSON response. The CLI exit describes request
processing. The selected asset remains under the bastion's host trust,
so `target_ssh_verified` is false. Do not replay an unknown command.

## Select an asset through an interactive bastion

Supply literal `ready_prompt`, `password_prompt` and `shell_prompt` values
matching the actual terminal. The single-line `selection` template must
contain `{host}` and can also contain `{port}` and `{user}`. For example,
`connect {user}@{host}:{port}` selects the requested IP rather than a changing
menu index. `selection_prefix` can enter the menu's command mode first.
Prompt matching removes terminal control sequences for login only. Match
the current prompt suffix, including any required trailing space. A prompt
mentioned earlier in a banner does not trigger a response.

Optional `su_credential`, `su_password_prompt` and `root_prompt` perform the
separate `su - root` exchange. Set `require_root=true` to check `id -u` equals
zero before the user script; failure exits 77. Prompt appearance does not
establish UID. Each password prompt receives at most one response. Unknown
target-host-key confirmation is returned to the caller without answering
`yes`. Supply the prompts and selection syntax for the specific bastion;
there is no built-in product name, asset index, IP mapping or route discovery.

Use the following fields to diagnose a Windows interactive run. Login text
stays out of the command streams.

| Observation | Meaning |
| --- | --- |
| `stage=interactive_menu` | Waiting for the bastion menu or opening its terminal |
| `stage=interactive_login` | Selecting the asset and waiting for its shell |
| `stage=elevation` | Waiting for the requested elevated shell |
| `stage=interactive_ready` | Waiting for the random readiness line before dispatch |
| `status=access_denied`, `error_kind=bastion_access_denied` | The terminal reported `SSO_PERMISSION_DENIED`. Stop on this route. |
| `error_kind=prompt_repeated` | The terminal repeated a challenge after one response. No second response is sent. |
| `prompt_timeout`, `prompt_timeout_after_response` or `prompt_channel_closed` | A deadline expired or the prompt channel ended. These alone do not identify a bad credential. |
| `stage=execute`, `error_kind=completion_missing` | The channel ended or timed out without a complete numeric exit line. Reconcile the unknown result before any retry. |

Other audited menus may require a dedicated helper with its own credential store.
Keep that path and its trust checks. When using `execute_program` for such
a helper, emit only the command result and a checked completion marker.
Login transcripts can expose the asset inventory, and log redaction can
hide the rest of a serialized result after a challenge. A local exit alone
cannot establish remote completion.

Scripts use LF Bash text, up to 64 KiB. Interactive lines have a 2048-byte
limit for the remote terminal. A random heredoc and completion token isolate
the script and its exit status from terminal echo. The remote host needs
`bash`, and interactive execution also uses `stty` and shell `printf`.
PTY output combines stdout and stderr; ordinary/jump exec keeps them separate.
Interactive targets use the bastion's asset login; a local target private-key
file or target SSH-key pin is rejected rather than silently ignored. Pin the
bastion key and configure its target trust through that system's own controls.

## Interpret the result

Inspect `stage` to distinguish bastion and target failures. `error_kind`
can identify banner exchange, key exchange, unsupported algorithms, identity
loading, expired passwords and authentication rejection. Native handshake
and authentication failures include the numeric `libssh2_error` where
available. `handshake_ms` and `handshake_calls` cover the most recent native
handshake in the request. Calls count nonblocking steps within one handshake.
`kex_method` and `host_key_method` report negotiated methods when available.
Code -8 means the key exchange failed after method selection. It does not
identify a credential failure. Direct sockets wait for readiness after each
nonblocking step. OpenSSH diagnostic categories come from recognizable English
stderr and may be null. They remain hints because remote stderr can contain
the same text. A hint cannot resolve an ambiguous exit or authorize replay.

Native failures also include \`libssh2_message\` and a compact
\`libssh2_negotiation\` summary. The Windows CNG adapter reports \`cng_api\` and
\`cng_status\` when a CNG operation fails. These fields help separate method
negotiation, host-signature verification and cryptographic provider errors.
The current adapter normalizes fixed-width ECDH secrets before SSH mpint
encoding so leading zero bytes do not change the exchange hash.

`status` distinguishes connection, credential, authentication and host-key
failures from `timed_out`, `cancelled`, `output_limit` and `encoding_error`.
`transport_status` retains the SSH/process result independently of decoding.
`exit_code`, `remote_command_started`, `remote_outcome` and the two
`*_ssh_verified` flags describe separate observations. In particular,
`target_ssh_verified=false` for an interactive asset even after successful
execution, because the SSH peer of this client is the bastion.

`remote_outcome=not_run` means command dispatch was not attempted. `unknown`
means dispatch began but no final result was confirmed. Never retry a
potential mutation solely because of timeout, cancellation or output limits.
`cleanup_complete` concerns local SSH sessions/sockets; it does not prove
termination or rollback of remote processes. UTF-8 is strict by default;
explicit CP936/GBK decoding is supported. Decoding failures retain Base64
bytes and the independent remote result.

Default timeout is 30 seconds, maximum five minutes. Default combined output
budget is 64 KiB, maximum 8 MiB for SSH execution. Inline SFTP reads remain
bounded at 256 KiB. Nonblocking protocol loops check a shared
deadline, cancellation and a 60000-step limit, with 10 ms backoff. Local
cleanup has an additional two-second bound. Authentication transcripts and
secret material are not included in results.

## Build and validate

`eng/build.cmd` statically compiles the pinned source in `third_party/libssh2`
using `eng/build-ssh.cmd`. The C adapter in `src/cdx-core/ssh_wincng.c`
checks PEM markers, pairs in-memory PEM allocation and release across
the WinCNG boundary, and normalizes the fixed-width ECDH shared secret before
mpint construction. The vendored sources remain unchanged. The source
archive hash and regeneration command are recorded beside the dependency.
`eng/test.cmd` is the normal C11 regression gate, including the MCP schema
and input-validation checks. Linux's existing gate tests the explicit platform
boundary without linking a different crypto backend.

The separate loopback protocol gate uses an already-installed Python Paramiko
test server and Git Bash to execute real received scripts. This test fixture
is not part of the runtime or a new automatically installed CI dependency:

```text
python tests/protocol/test_ssh.py build/bin/cdx.exe --pilot
python tests/protocol/test_ssh.py build/bin/cdx.exe
python -B tests/protocol/test_ssh.py build/bin/cdx.exe --openssh-driver build/protocol/cdx-stdio-tests.exe --pilot
python -B tests/protocol/test_ssh.py build/bin/cdx.exe --openssh-driver build/protocol/cdx-stdio-tests.exe
```

Set the following environment variables only on the test process to select
the corresponding suites. They use ephemeral keys and isolated local files.

| Environment | Coverage |
| --- | --- |
| `CDX_GATE_FIXTURE=1` | A temporary CurrentUser vault, menu identity, SSO denial, repeated prompt and UID check |
| `CDX_IDENTITY_FIXTURE=1` | Native RSA key, exact and hashed host entries, revoked host, wrong port and an isolated agent pipe |
| Add `CDX_ED_AGENT=1` | Ed25519 agent signature with an RSA server key |
| Add `CDX_ED_FIXTURE=1` | Ed25519 server and key-file compatibility check, requires a capable crypto backend |

The optional Windows C11 driver uses the existing Paramiko fixture, an
ephemeral Ed25519 identity, and separate trust files under `build/`.
It checks host refusal, literal stdin, stdout/stderr, exit 255, long output,
limits, cancellation and timeout with the system OpenSSH client. Both
tunnel backends exchange binary payloads over two live connections and
close with a client still attached. For native connection reuse the server
supplies its authentication event and SSH channel number to each test
command. The driver checks direct and jump sessions, host pins, user and
key changes, credential rotation, expiry, interruption and shutdown. A
server-side append followed by a lost reply tests the no-replay rule.
Set `CDX_SSH_PROBE_SAMPLES=1` on the
full driver invocation to collect 64 independent native key probes against
the temporary local server with a 20-second sampling deadline.

It exercises real SSH handshakes, key/password authentication, nested SSH,
generic PTY selection/elevation, script bytes, output/encoding, host-key
rejection, timeout and MCP cancellation. Temporary keys, Generic Credentials,
sockets, threads and fixture processes are cleaned up. These local checks
do not establish compatibility with a particular deployed bastion or adoption
by an already-running Codex client.

See the CLI request examples: [probe](../examples/ssh-probe.json),
[jump](../examples/ssh-jump.json), [interactive](../examples/ssh-interactive.json).
The [Xshell scan example](../examples/ssh-xshell.json) is also available.\nThe documentation addresses and credential aliases are placeholders.
