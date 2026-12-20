# Git output checks and batch capture limits

Use an `execute_program` step to check a known Git result before starting a dependent command. For example, the following read-only batch lists the latest commit only if the current branch is `main`. Supply the installed Git executable and the repository's absolute path on your machine.

```json
{
  "steps": [
    {
      "program": "C:\\Program Files\\Git\\cmd\\git.exe",
      "cwd": "D:\\GitHub\\Cordonix",
      "purpose": "Check the current branch",
      "args": ["branch", "--show-current"],
      "expect_stdout_line": "main",
      "output_limit_bytes": 4096
    },
    {
      "program": "C:\\Program Files\\Git\\cmd\\git.exe",
      "cwd": "D:\\GitHub\\Cordonix",
      "purpose": "Read the latest commit",
      "template": {"kind": "git_log", "limit": 1}
    }
  ],
  "auto_output_budget": true,
  "timeout_ms": 8000
}
```

## Checking a single line

`expect_stdout_line` is an optional string on a single program or individual step. It works with literal `args` and Git templates. The executable basename must match `git` or `git.exe` under the template naming rules. This name check does not authenticate the executable. An invalid type, CR or LF in the expected value, or a different program fails validation before the first child starts.

The comparison uses the complete decoded stdout before summary projection. Cordonix removes at most one final LF or CRLF and compares the remaining text exactly, including case and whitespace. A bare CR, a second line ending, or an extra line fails. An empty expected string matches empty stdout or a single empty line. Stderr is decoded separately and never appended to stdout.

The normal process, accepted exit codes, cleanup, capture limits and decoding checks still apply. A truncated capture cannot pass. A shortened summary can pass when the captured stream is complete. A mismatch sets both `status` and `failure_kind` to `assertion_failed`, preserves the program's `process_status` and `exit_code`, and stops the batch. Remaining steps report `not_run`. Check the batch and step status even if Git exited with code zero.

Use the full previously observed object ID when checking `git rev-parse HEAD`. Keep comparisons against other steps' output in the caller. Each step runs a separate process. Another writer can change the repository between a check and a later command. Earlier effects remain in place on failure, including any writes performed by the command whose output was checked. Reconcile an uncertain write before taking further action.

## Sharing the output budget

`auto_output_budget` is an optional boolean at the batch root alongside `steps` and `timeout_ms`. A batch accepts one to eight steps and a total capture budget of 262144 bytes. Omission or `false` keeps the existing default of 32768 bytes per unspecified step.

With `true`, each explicit `output_limit_bytes` stays fixed. Unspecified steps split the remainder equally. Earlier unspecified steps get one extra byte each until the remainder is exhausted. Every step needs at least one byte. A batch that cannot fit fails preflight with `started: false`. Reduce explicit limits, omit some, or split the batch. If every limit is explicit, unused bytes stay unassigned.

After successful preflight the automatic mode returns `auto_output_budget: true` and each step's `effective_output_limit_bytes`, including skipped steps. The example allocates 4096 and 258048 bytes. Actual usage by earlier steps never changes later allocations. These limits bound captured child output. JSON escaping, metadata and the client's own delivery limits are separate.
