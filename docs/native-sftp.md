# SFTP file transfers

The MCP `full` profile advertises `sftp`. Inspect the live schema before using
`backend`, `profile` or path transfers. For older builds the native backend
is Windows only. Use the [SSH selection and profile rules](native-ssh.md)
for both commands and file operations.

## OpenSSH files and directories

The system client on Windows and Linux uses `ssh -s` with the SFTP v3
subsystem. Strict known_hosts, aliases, optional identity files, cancellation
and the same no-replay rules apply. It supports `stat`, inline `read` and
exclusive `write`, plus `upload`, `download` and `compare` on individual
regular files up to 64 MiB. Supply a trusted alias or a named profile.
For a directory root set `recursive=true`. Both upload and download require
a new destination and `allow_write=true`. The same profile supports a
read-only comparison of existing trees.

```json
{
  "action": "compare",
  "profile": "lab",
  "path": "/srv/exports/result.bin",
  "local_path": "/home/operator/exports/result.bin"
}
```

For example, this Windows call downloads a new tree through a trusted alias.

```json
{
  "action": "download",
  "target": { "host": "trusted-lab-alias" },
  "path": "/srv/export",
  "local_path": "D:\\checks\\export-01",
  "recursive": true,
  "allow_write": true,
  "timeout_ms": 120000
}
```

One OpenSSH SFTP session handles the whole request. Limits are 64 MiB per
file or tree, 4096 entries including the root, 1000 immediate
children per directory, 32 levels and 255 UTF-8 bytes per child name. The
full remote path must fit in 4096 bytes. Directory listings and LSTAT data
are checked before a download creates the root. Links, special files and
unsafe names are rejected. Windows rejects colliding remote sibling names
before download. Empty files and directories are preserved.

The client sends one request at a time with at most 32 KiB of file data
per block. It reads uploads directly into the outgoing packet. The SFTP
stream state, including the receive frame and comparison block, is capped
at 300 KiB at compile time. Directory lists, paths, inline results, process
buffers and the system client have separate memory costs. Each operation
has a 65,536-request budget and one deadline covering both passes.

The client creates remote files exclusively and verifies uploads by
reopening them and comparing against the rewound local source through EOF.
Downloads stream to a new sibling temporary file, flush it, then compare
its bytes with a second remote read before create-only publication.
Interrupted or mismatched downloads discard the current temporary file.
Check `cleanup_complete`. A cancelled upload can leave acknowledged bytes
on the server. Keep the source stable throughout.
A server may omit the SSH exit status after acknowledging the final SFTP
packet. Inspect `client_exit_code` separately. An interrupted write without
a conclusive reply remains unknown. A local publication error may follow
a confirmed remote read. Publication is per file. Incomplete trees can remain
after interruption. Inspect both sides before another write. Use native
Windows SFTP for larger transfers or pinned jumps. The remaining sections
describe the native client and common fields.

## Choose an action

| `action` | `local_path` on Windows | Remote `path` | Write permission |
| --- | --- | --- | --- |
| `upload` | Existing source | New destination | `allow_write=true` |
| `download` | New destination | Existing source | `allow_write=true` |
| `compare` | Local item to check | Remote item to check | Read-only, omit `allow_write` |

Supply an absolute local path and the exact remote path. For a directory,
set `recursive=true` on all three actions. The default is false. The
destination names the new file or the root of the new tree. Its parent
must exist. Transfers never replace files, merge directories or delete
entries. Both directions stream binary data and verify the copied contents.
Uploads require permission to read the new remote files back and list any
new directories. A download reads each remote file twice. The client flushes
and verifies the local temporary file before publishing it in the destination
directory. Allow enough time for the second pass on slower connections.

## Upload a directory

Use this JSON as MCP `sftp` arguments. Substitute the server's IP, your
credential alias, the independently verified host-key fingerprint and both
paths. The example copies `D:\exports\reports\daily.csv` to
`/incoming/reports-01/daily.csv`, preserving empty directories too.

```json
{
  "action": "upload",
  "target": {
    "host": "192.0.2.10",
    "credential": "my-target",
    "host_key_sha256": "REPLACE_WITH_64_VERIFIED_HEX_CHARACTERS"
  },
  "local_path": "D:\\exports\\reports",
  "path": "/incoming/reports-01",
  "recursive": true,
  "allow_write": true,
  "timeout_ms": 120000
}
```

To compare the same directories later, change `action` to `compare`, remove
`allow_write` and keep both paths and `recursive` unchanged. To download the
tree, use `download`, set `allow_write=true` and choose an absent `local_path`.

## Download one file with the CLI

Save a request like this as UTF-8 and run `cdx --request D:\requests\download.json`.
The CLI wraps the MCP arguments in an operation object.

```json
{
  "operation": "sftp",
  "arguments": {
    "action": "download",
    "target": {
      "host": "192.0.2.10",
      "credential": "my-target",
      "host_key_sha256": "REPLACE_WITH_64_VERIFIED_HEX_CHARACTERS"
    },
    "path": "/incoming/reports-01/daily.csv",
    "local_path": "D:\\checks\\daily.csv",
    "allow_write": true
  }
}
```

## Read the verification result

Require `status=completed` and `matches=true` for a verified transfer or an
equal comparison. Verification checks the directory entries on both sides,
including empty directories, and compares file contents byte for byte.
It does not compare permissions, owners or timestamps. Keep both trees stable
during the operation because the reads span time.

| Result | Meaning |
| --- | --- |
| `files_verified`, `directories_verified`, `verified_bytes` | Counts for verification. A verified root directory counts as one directory. |
| `status=mismatch`, `matches=false` | The first difference is reported. No repair is attempted. |
| `difference_path` | Relative path of the first difference. A dot (`.`) denotes the root. |
| `difference` | `local_only`, `remote_only`, `type`, `size` or `content`. Equal sizes alone cannot establish equality. |
| `matches=null` | No comparison verdict is available. Inspect `status`, `stage`, `message` and any numeric `sftp_error`. |
| `transferred_bytes` | Bytes copied, excluding verification traffic. Zero for a read-only comparison. |

For example, a changed byte in a file of the same size produces
`{"status":"mismatch","matches":false,"difference":"content","difference_path":"reports/daily.csv"}`
among the result fields. A missing root on one side reports a difference at
`.`. If neither root exists, the comparison returns `not_found`.

An interruption can leave a partial file or tree. A verification failure can
also occur after data has already been written. Inspect both paths before
another write, especially if `remote_outcome=unknown`. Use `compare` for a
read-only check. There is no automatic retry, resume, atomic publication of
a remote file or tree, or guarantee of server-side durable storage.

## Limits and connection settings

- Windows native SFTP allows 256 MiB per side. OpenSSH allows 64 MiB.
  Both support 4,096 entries including
  the root. Directory traversal is limited to 32 levels. Use ordinary files,
  directories and Windows-compatible names. Links, reparse points and special
  entries are unsupported. Download rejects sibling names that differ only
  in case before creating the local tree. Comparison uses exact relative
  names, including case. Remote paths must fit in 4,096 UTF-8 bytes with
  all child components included.
- The whole request shares one deadline, including verification.
  `timeout_ms` defaults to 30,000 and accepts up to 300,000. An MCP client
  can cancel an active request.
- Windows MCP native SFTP can [reuse a verified transport](native-ssh.md#reuse-a-verified-connection)
  with `reuse_ms` on each call. Each operation creates its own subsystem.
  OpenSSH launches a separate client per operation.
- Use the same [SSH endpoints](native-ssh.md) and independent host-key pins
  for `direct` and `jump` routes. A jump requires `bastion`. SFTP uses the
  authenticated account's permissions and cannot use interactive bastion
  menus or `su`. The first hop follows [local proxy routing](local-proxy.md).
  The built-in libssh2 client needs no external SFTP program.

## Metadata and inline bytes

The default `stat` action queries size and permissions. Unavailable metadata
is null. `read` returns bounded binary `data_hex` with optional `offset` and
`read_bytes` up to `output_limit_bytes` (default 64 KiB, maximum 256 KiB).
`write` creates a new file from up to 64 KiB of bytes encoded as `data_hex`
and requires `allow_write=true`. It reports acknowledged `transferred_bytes`.
Omit `data_hex`, `offset` and `read_bytes` for path transfers and comparisons.

## Run the Windows loopback checks

After `eng\test.cmd`, run these commands from the repository root with the
existing Paramiko test dependency. The C11 driver exercises the built MCP
server against a temporary loopback SFTP endpoint. The native run includes
a 262,147-byte binary file and two requests on one authenticated transport.
The full OpenSSH run uses 12,582,915 bytes for individual and recursive
transfers, checks late corruption and cancellation, and rejects a file one
byte above 64 MiB. It measures peak per-process memory in the client's
Windows job around the successful upload, download and comparison. The
fixture generator runs outside that job. The growth threshold is 8 MiB.
The driver reports the later peak including interruption and error
fixtures separately.

```text
python -B tests/protocol/test_sftp.py build/bin/cdx.exe build/protocol/cdx-stdio-tests.exe --pilot
python -B tests/protocol/test_sftp.py build/bin/cdx.exe build/protocol/cdx-stdio-tests.exe
python -B tests/protocol/test_sftp.py build/bin/cdx.exe build/protocol/cdx-stdio-tests.exe --openssh --pilot
python -B tests/protocol/test_sftp.py build/bin/cdx.exe build/protocol/cdx-stdio-tests.exe --openssh
```
