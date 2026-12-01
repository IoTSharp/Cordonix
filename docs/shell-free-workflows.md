# Windows 工作流迁移

使用连接中的 `tool_info` 和实际工具 schema 核对能力。已安装的 Windows 原生路径见[安装说明](install-update.md)。

| 原有工作 | 调用方式 |
| --- | --- |
| `Get-Content -LiteralPath`、`Select-Object -Skip/-First/-Last` | `read_file` 的行号、行数或尾部参数，批量用 `read_files`。已知 GBK 明确指定 CP936。 |
| `Get-Command`、`Get-Item`、`Get-FileHash` | `find_program`、`stat` 和 `hash_file`。 |
| 给 Git、gh、Docker 或 .NET 设置临时环境再执行 | `execute_program`，给出绝对程序路径、字面 argv、cwd、子进程 env、预期退出码和时限。相关步骤由调用方逐项检查再继续。 |
| JSON、CSV 和 JSONL 筛选 | `data_query` 支持投影、计数与分组。GitHub CLI 的 JSON 字段投影用它的 `--json` 和 `--jq`。 |
| `Get-CimInstance Win32_Process` | `query_processes` 读取 PID、父 PID、创建时间和命令行。部分或失败的快照需要保留其状态。 |
| 本地包装 Bash 后交给 SSH | 已按实际路线验收的连接用 `ssh`，把脚本放在 `script`，凭据引用和独立验证的主机密钥放在 endpoint。参照已有的 [direct probe](../examples/ssh-probe.json)、[jump](../examples/ssh-jump.json) 和 [interactive](../examples/ssh-interactive.json) 请求。 |

迁移 SSH 路线时，用明确授权的只读请求核对退出码和输出，再验证任务的超时和回读。需要沿用 OpenSSH 配置、agent 或跳板时，遵循当前机器的 OpenSSH 包装与主机密钥规则。`execute_program.stdin` 可传字面 UTF-8，已有测试覆盖中文、引号和 shell 元字符。采用原生 SSH 或 SFTP 前，分别核对所用认证、目标身份以及传输边界。

交互式 MCP 测试需要在同一个进程连接中读写消息，可复用仓库现有的 stdio 测试客户端。长期服务由原生命周期所有者管理。业务脚本的输入、输出、所用 SDK 和重试行为都要从实际用法核对。仍需运行的历史 `.ps1` 走核实过的 PowerShell 7 与保存脚本。Cordonix 的 Windows CI 当前继续覆盖历史 PowerShell 执行兼容性，并保有独立的原生安装更新测试。
