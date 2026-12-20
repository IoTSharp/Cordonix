# Per-call summaries

Cordonix derives one short Chinese summary from a tool call's existing arguments. A client can show which program runs, the action recognized from its arguments, and the file, directory, repository or line range involved.

| Existing request | Example summary |
|---|---|
| `git_diff` with `staged` and a file | `git：查看已暂存差异 · src/a,b.c` |
| `gh_pr_view` with a repository and number | `gh：查看 PR · org/repo #17` |
| `docker.exe exec` with a stated purpose | `docker.exe：在容器内执行命令 · laneapp · 用途：核对容器进程` |
| `read_files` with two items | `批量读取 2 项 · src/a.c` |
| `diagnostic_view` with a capture and `stream=stderr` | `解析执行日志 · stderr` |
| `execute_program` with `git.exe status` in Cordonix | `git.exe：查看仓库修改状态 · Cordonix` |
| `execute_program` with `git diff` | `git：查看代码差异 · Cordonix` |
| `execute_program` with `gh.exe issue comment 2101 -R Xabaril/AspNetCore.Diagnostics.HealthChecks` | `gh.exe：发布 Issue 评论 · Xabaril/AspNetCore.Diagnostics.HealthChecks #2101 · HealthChecks` |
| `execute_program` with `gh.exe api repos/org/project/pulls/2471/files` | `gh.exe：查询 GitHub REST API（GET） · org/project · pulls #2471` |
| `execute_program` with `where.exe $PATH:git.exe $PATH:rg.exe` | `where.exe：查找程序路径 · git.exe、rg.exe · Cordonix` |
| `execute_program` with `dotnet test` | `dotnet：运行 .NET 测试 · Cordonix` |
| `execute_program` with PowerShell 7 `-File .../eng/test.ps1` | `pwsh.exe：运行 PowerShell 脚本 · eng/test.ps1 · Cordonix` |
| `read_file`, start 61, count 30 | `读取文件 · Services/DingTalkOptions.cs · 第 61～90 行` |
| `list_directory` for the eng directory | `列出目录 · Cordonix/eng` |
| `resolve_path` for the checkout | `确认路径是否存在 · GitHub/Cordonix` |

The summary describes the requested operation. The existing status, exit code and result fields determine whether it succeeded. Read ranges describe the requested page. The operation result carries the actual returned lines and EOF. Full paths remain available in the original arguments. Calls with only a document ID display that ID.

`execute_program` accepts an optional `purpose` for scripts, custom binaries and opaque API calls. Existing clients may omit it for compatibility, while new calls should provide a short, user-facing reason. For a single-program call, the reason is included in the progress message and result metadata summary when the request supplies the standard `params._meta.progressToken`. Sequential batches use their ordered program list for the progress message. For example, a GraphQL request can show `gh.exe：调用 GitHub GraphQL API · 用途：读取上游讨论`. The server displays this as a caller statement alongside the action it recognizes. It flattens line breaks, bounds the text and keeps it out of the child process inputs. The formatter uses selected arguments for recognized commands. GitHub summary extraction skips comment bodies, GraphQL payloads and URL query strings. For a batch that makes externally visible changes, the caller can state the action and target once before the batch so the user sees it while tool rows are collapsed.

## Result metadata

[Templates](mcp-tool-guide.md#command-templates) describe the requested action
before launch. The summary shows the first Git path and total for multiple paths,
the project or script, the container, or the repository and item number when supplied.
Log summaries include the requested commit or line count. The summary omits
raw argument values from the template. Check the response status before describing the outcome.

The MCP `tools/call` result includes presentation metadata.

```json
{
  "_meta": {
    "cordonix/summary": "git.exe：查看仓库修改状态 · Cordonix"
  }
}
```

The expanded `execute_program` result keeps the original status, exit code, cleanup and output fields without adding a presentation-only summary property. The summary remains available in result metadata and progress. CLI `--request` continues to return the operation JSON directly. The formatter uses a 512-byte buffer and truncates on UTF-8 code point boundaries. It derives its text locally from the request.

## Progress before execution

A client that wants the summary while a call runs supplies the standard progress token in `params._meta`:

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "tools/call",
  "params": {
    "name": "read_file",
    "arguments": {"path":"D:/project/Services/DingTalkOptions.cs","start_line":61,"line_count":30},
    "_meta": {"progressToken":"read-1"}
  }
}
```

Before the operation, the server sends:

```json
{
  "jsonrpc":"2.0",
  "method":"notifications/progress",
  "params":{
    "progressToken":"read-1",
    "progress":0,
    "message":"读取文件 · Services/DingTalkOptions.cs · 第 61～90 行"
  }
}
```

The final tool result carries the same summary. Tokens may be strings or numbers; numeric spelling is retained without conversion through floating point. Calls without a token receive no new notification. An unsupported token type is ignored for presentation and leaves operation validation unchanged.

## Client rendering and validation

For each program call the server asks the agent to give a short visible report
in the user's language. Include the executable, the specific reason and the
observed result. If a request was rejected, say it did not start when
`started=false` is present. If the process completed but decoding failed,
report both facts. Never infer a successful write from a purpose string.
The instruction is guidance for the agent. It cannot control the host's UI.

The optional [one-shot CLI](mcp-tool-guide.md#one-shot-execution) prints a
completion line to stderr even without a chat client. Its stdout stays JSON.
The existing `--request` interface keeps its original output.

A client can use the progress message while running and result `_meta["cordonix/summary"]` after completion, falling back to the fixed tool title. Grouped calls can list their individual summaries without asking the model to write another overview. Cordonix cannot force a host to replace its collapsed-row labels.

The formatter tests exercise command meaning, Unicode truncation and literal paths. Real MCP stdio checks cover metadata, progress ordering and exact tokens, execution summaries with and without a progress token, and the original status and output fields on success and validation failure. Desktop collapsed-row rendering and adoption by the installed runtime are separate acceptance checks.

OpenAI's [tool result reference](https://developers.openai.com/apps-sdk/reference/#tool-results) describes `_meta` as component-only metadata, distinct from model-visible `content` and `structuredContent`. That documented separation does not by itself establish that a particular Codex desktop version will render this custom summary key.
