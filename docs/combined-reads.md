# Combine independent local reads

Use `batch_read` to request different kinds of local information in one call.
Use [`read_files`](batch-read.md) for multiple text slices of up to 32 files.
The new interface accepts 1–16 entries in `operations`, in order. Each entry
has an `operation`, its usual `arguments` object and an optional `name` of
up to 64 UTF-8 bytes. Indexes start at zero.

```json
{
  "operations": [
    {"name":"rules","operation":"read_file","arguments":{"path":"D:\\GitHub\\Cordonix\\AGENTS.md","line_count":3}},
    {"name":"size","operation":"stat","arguments":{"path":"D:\\GitHub\\Cordonix\\README.md"}},
    {"name":"tree","operation":"git_status","arguments":{"cwd":"D:\\GitHub\\Cordonix","program":"C:\\Program Files\\Git\\cmd\\git.exe"}}
  ],
  "timeout_ms": 6000,
  "max_output_bytes": 65536
}
```

## Supported readers

| Need | Operations |
| --- | --- |
| File contents and identity | `read_file`, `stat`, `verify_encoding`, `hash_file`, `read_metadata` |
| Paths and programs | `resolve_path`, `list_directory`, `find_program` |
| Structured data and time | `data_query`, `current_time` |
| Fixed native adapters | `git_status`, `find_files`, `search_text` |

Use the standalone argument contract for each reader. Supply a trusted,
installed Git or ripgrep executable for the corresponding adapter. The adapter
controls its arguments. Checking the executable name does not authenticate it.
There is no general program invocation, network action, write, workspace
mutation, substitution or nested batch. A batch is a sequence of independent
observations. Files may change between items.

## Completion

Operation names, envelope fields, labels, adapter names and numeric timeout
bounds are checked before dispatch. Each reader validates its own remaining
arguments when reached. A local error such as `not_found` is retained in
`results[index].status` and `result`. Later independent items still run.
The overall status is `partial` if any such item failed. `no_match` is a
completed search. Inspect the nested `truncated`, `scan_complete`, paging
and cleanup fields before using the data.

- `timeout_ms` defaults to 10000 and accepts 1–60000. Readers with a
  timeout receive the smaller of their own and the remaining deadline.
  Synchronous I/O can overrun it. A timeout or cancellation stops later reads.
- `max_output_bytes` defaults to 262144 and accepts 1024–1048576. It limits
  the inner JSON result before MCP escaping. The server reserves space for
  labels, status and skipped items. Reduce the item count or label lengths
  if even that metadata would exceed the requested budget.
- If a complete child result cannot fit the remaining response budget or
  parser limits, it becomes `output_limit` with a null result. Earlier
  results remain available. Later entries have `not_run` and null results.
  The server does not cut JSON in the middle of a value.
- `completed` includes reads that returned errors. `failed` counts those
  errors. The sum of `completed` and `not_run` equals `count`.
