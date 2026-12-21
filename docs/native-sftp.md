# Native SFTP

Use `sftp` on Windows to copy a local file or directory to or from an
SSH server, or to check two existing paths without writing. The MCP `full`
profile advertises this tool. Check that its schema includes `local_path`
before using path transfers. The 0.8.0 schema exposes only `stat`, `read` and
`write`. Linux returns `not_supported`.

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

- Each side is limited to 256 MiB of file contents and 4,096 entries including
  the root. Directory traversal is limited to 32 levels. Use ordinary files,
  directories and Windows-compatible names. Links, reparse points and special
  entries are unsupported. Download rejects sibling names that differ only
  in case before creating the local tree. Comparison uses exact relative
  names, including case. Remote paths must fit in 4,096 UTF-8 bytes with
  all child components included.
- The whole request shares one deadline, including verification.
  `timeout_ms` defaults to 30,000 and accepts up to 300,000. An MCP client
  can cancel an active request.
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
server against a temporary loopback SFTP endpoint. The full run includes a
262,147-byte binary file, larger than the inline read and write limits.

```text
python -B tests/protocol/test_sftp.py build/bin/cdx.exe build/protocol/cdx-stdio-tests.exe --pilot
python -B tests/protocol/test_sftp.py build/bin/cdx.exe build/protocol/cdx-stdio-tests.exe
```
