# 让 AI 一次传对命令，让人看懂每次执行

2026-12-15 · Windows 与 WSL Ubuntu 本地开发版

## 使用顺序

1. 读取文件、查目录、查 Git 状态、搜索文本时，直接传对应工具的字段。连续看几个文件用 `read_files`。这类任务无须先生成 PowerShell。
2. 调现成程序时，给 `execute_program` 传绝对路径、工作目录、逐项参数和一句用途。参数数组直接交给接口。用序列化器生成 JSON，避免手写转义。命令行调用方可把同一个对象交给 `cdx --run arguments.json` 或通过 stdin 交给 `cdx --run -`。已有 MCP 连接直接调用即可。
3. Cordonix 自身的功能、命令行和新增验收代码统一用 C11 实现。只有确有必要的部分才考虑 C++。外部程序按已知的参数契约启动，现有业务脚本和专用远程传输仍由各自的工作流管理。
4. 每次运行后在对话中给用户一句可见回执，说明程序、业务目的和实际结果。发布、部署等有外部影响的操作还要提前说明目标。不要在用途里放口令、正文或完整命令。超时或无法判断外部效果时报告未知，先查原始状态。

可见回执示例为「git.exe 检查 3 个文件的差异，退出码 0」。如果输入被拒绝，可写「git.exe 未启动。第 2 个参数是数字，args[1] 要求字符串」。先核对 `started:false`。退出码为 0 且输出解码失败时，同时报告进程状态和解码问题。

## 八个命令模板

0.7.3 把高频操作的选项和分隔符放到 C11 实现中。AI 选择动作、提供目标和用途即可。先检查连接的 `execute_program` 是否提供 `template` 字段。模板和 `args` 只能选一个，模板调用时省略整个 `args` 字段。批量调用使用有界的 `steps` 数组。

| 工作 | 模板名 | 填写内容 |
|---|---|---|
| 查看差异或提交记录 | `git_diff`、`git_log` | `files` 按字面量处理。差异可选 `stat` 和 `staged`，历史可选 `limit` |
| 构建和测试 | `dotnet_build`、`dotnet_test` | 项目或解决方案的绝对路径 `project`，可选 `configuration` 和 `no_restore` |
| 查看容器和日志 | `docker_ps`、`docker_logs` | 列表可选 `all`，日志指定 `container` 及可选的 `tail` |
| 查看 GitHub PR 或 Issue | `gh_pr_view`、`gh_issue_view` | 传 `repo` 和整数 `number` |

以下请求只看一个文件的差异。文件名中的方括号不会匹配其他文件。

```json
{
  "program": "C:/Program Files/Git/cmd/git.exe",
  "cwd": "D:/repo",
  "purpose": "核对指定文件",
  "template": {"kind": "git_diff", "files": ["-中文, A[1].txt"]}
}
```

## 单一编码与执行结果

每条输出流必须完整采用一种编码。默认是严格 UTF-8，也可以显式选择 CP936 或 `gbk`（CP936 别名）。UTF-8 与 CP936 交替出现的混合流没有合法模式，工具会拒绝这种请求并保留原始捕获字节。

- `output_encoding` 只接受 `utf-8`、`cp936` 和 `gbk`。工具不会猜测编码，也不会按行回退。
- `stdout_decode`、`stderr_decode` 独立报告状态。进程非预期退出并伴随坏字节时，`failure_kind=exit_code`。若程序完成且只有输出解码失败，`failure_kind=output_decoding`。查看 `process_status`、`exit_code` 和清理结果，禁止因解码失败自动重跑。
- 原生 `cdx --summarize-receipts FILE...` 可一次汇总 1 至 16 份执行投影验收回执。每份解析预算 1 MiB，输入路径须为绝对路径。已有日志里的转义 NUL 只在解析副本中保留为文本，输出记录数量。缺少逐任务数据时首次成功率为 `UNKNOWN`。

对已经保存的日志，`diagnostic_view` 同样支持三种单一编码。指定 `capture_log_path`、`stream` 和 `output_encoding` 即可直接回查。工具先校验完整选定流，再按原始字节分页，避免转码改变游标。哈希和偏移始终对应原始捕获字节。

## 首次调用验收

[原生 C 测试](https://github.com/IoTSharp/Cordonix/blob/main/tests/protocol/test_stdio.c) 在独立测试仓库里通过 MCP 验证读取特殊文件名、Git 状态、精确差异和提交历史。启动脚本传入 `CDX_GIT` 绝对路径。建仓、暂存和提交属于准备工作，另计参数拒绝。首个任务异常时停止该组，输出实际尝试次数、通过次数与零重试记录。

这是固定输入的本地功能验收。真实会话需要另行测量用户任务成功率和模型用量。Docker、GitHub CLI 和 .NET 项目构建及测试的选项由本地回显程序验证。此项没有连接 Docker 或 GitHub，也没有构建业务项目。

## 近期会话反映的缺口

以北京时间 2026-12-01 00:00 至本次任务开始 12-14 17:46:24 为轮次起始时间窗口，枚举本机 Codex 历史和归档。排除本会话后，197 个近期更新的会话中，195 个包含窗口内的轮次。逐页读取 634 轮，按会话内的记录 ID 去重。只在这里保留汇总数据。两个读取批次遇到仍在增长的轮次，终端数取带输出片段的那次统计。工具参数和输出可能截断，结果不能覆盖未对该接口公开的操作，也不能还原每次错误后的重试链。

| 观察 | 解释与优先动作 |
|---|---|
| 21,188 条终端记录，2,129 条非零退出 | 非零可能来自业务、测试或搜索没有匹配，不能直接归因于 PowerShell |
| 68 个会话中有 142 条非零退出同时命中命令中的 PowerShell 或 pwsh 和输出中的 ParserError | 统计检查每项最多 1,200 字符的可见片段。嵌套命令及工具输出可能影响归因。优先去掉动态脚本拼接 |
| 71 个会话出现 Cordonix，共 6,940 次，其中 4,241 次为 execute_program | MCP 记录的完成状态不能代替程序退出码。先让既有工具更容易被选中 |
| 可识别的程序包括 Git 1,332 次、dotnet 649 次、gh 481 次、pwsh 453 次和 Docker 240 次 | 优先固定这些程序的调用方式和动作摘要。脚本用于必要的控制逻辑 |
| 2,385 次能看到 purpose，146 次能看到 capture_log_path，未观察到 diagnostic_view | 强化每次回执，补上已有日志回查。缺失字段可能因参数预览截断 |
| read_file 840 次，read_files 137 次，search_text 247 次 | 批次校验应指明具体文件和字段，避免用户或模型重新猜测 |

## GitHub 上哪些做法值得借鉴

按能否直接减少当前的调用错误、接入成本和可验证性排序。下表是设计比较，尚未在相同工作负载上对各项目做性能排名。

| 优先级 | 参考 | 采用的做法或取舍 |
|---|---|---|
| P0 | [CliWrap](https://github.com/Tyrrrz/CliWrap/blob/master/Readme.md#L148-L211) 与 [.NET ArgumentList](https://github.com/dotnet/runtime/blob/main/src/libraries/System.Diagnostics.Process/src/System/Diagnostics/ProcessStartInfo.cs#L416-L456) | 将每项参数作为数据传递，复用 Cordonix 的原生启动和进程回收。无需新增运行依赖 |
| P0 | [System.CommandLine](https://github.com/dotnet/command-line-api/blob/main/src/System.CommandLine/ParseResult.cs#L88-L108) | 先解析和报告位置，再启动。正常调用只有一次往返。校验范围限于已知契约，第三方程序仍自行解释业务参数 |
| P0 | [PowerShell 的数组限制](https://github.com/MicrosoftDocs/PowerShell-Docs/blob/main/reference/7.6/Microsoft.PowerShell.Core/About/about_Pwsh.md#L82-L104) | 使用原生参数数组。已有脚本需要命名数组时，遵循其既有数据文件接口 |
| P1 | [RTK](https://github.com/rtk-ai/rtk) 与 [Context Mode](https://github.com/mksglu/context-mode) | 保留一次执行的原文，让模型按需查看诊断。当前只需读指定捕获文件，无需常驻索引 |
| P2 | [Desktop Commander](https://github.com/wonderwhy-er/DesktopCommanderMCP) 与 [MCP Filesystem](https://github.com/modelcontextprotocol/servers/tree/main/src/filesystem) | 观察宽搜索续页需求和编辑失败次数。再决定是否为匹配结果和差异增加上下文 |
| P2 | [Serena](https://github.com/oraios/serena) | 跨语言符号和引用导航有额外后端成本。先用真实跨文件任务证明收益 |

## 已经能证明什么

原生进程测试覆盖引号、空格、空参数、反斜杠和换行。真实 Git 用例同时放入相似文件名，核对带方括号的路径只匹配指定文件。日志分页按原始字节定位。实际模型 token 和账单保留未测状态。

[MCP 的 CallToolResult](https://github.com/modelcontextprotocol/modelcontextprotocol/blob/main/schema/2025-11-25/schema.ts#L1104-L1146) 没有要求客户端用自定义元数据替换折叠行标题。此前用户截图显示固定标题。当前服务器把程序摘要放在展开 JSON 第一项，通过初始化说明要求代理逐次回报。是否遵循说明、是否把每一条显示在桌面折叠行，都要独立观察。命令行的标准错误流提供直接可见的回执。

## 下一轮怎么判断收益

- 在相同读取、Git、构建和测试任务上，分别记录首次输入能否被接受、参数能否原样到达、业务结果是否符合预期。预期失败的测试也可以验证正确传参。
- 记录每项任务因语法或类型错误发生的修正次数、请求与响应总字节、实际模型用量。令牌和计费没有实测时保留未测状态。
- 新连接逐次核对程序、用途与实际结果是否出现在用户可见的消息里。单独记录桌面端折叠行表现。没有真实观察时保持未验收。
- 优先迁移重复的本地读取、搜索和 Git 操作。以真实样例评估新增 C11 能力的价值，保留业务脚本的审批、身份与结果核查。
