# 本机 Codex 与 Cordonix 优化记录

日期：2026-12-20，Asia/Shanghai

本记录把本机 Codex 配置审查、技能静态盘点和 Cordonix 源码改动放在同一份证据中。它不把安装目录存在、旧会话统计或局部测试当作新 MCP 客户端已经采用。

## 官方依据

本次按 GPT-6.3 Astra 官方指南核对了迁移和提示词章节。

- [GPT-6.3 Astra migration and prompting](https://developers.openai.com/api/docs/guides/latest-model/gpt-6.3-astra.md) 要求保留已证明需要的工具和输出格式，逐项移除宽泛规则，并使用相同代表任务与推理设置做比较。Astra API 不支持 Pro 或 Ultrafast，Persistent reasoning 是单独的 beta 能力。
- [Build skills](https://developers.openai.com/codex/skills.md) 要求技能保持单一工作、使用渐进披露、让描述能够区分触发条件，并用 `agents/openai.yaml` 表达界面元数据和依赖。
- Codex 的 command-backed provider auth 使用外部凭据助手输出 token，并且不能和 `experimental_bearer_token`、`env_key` 或 `requires_openai_auth` 同时配置。

## 会话与技能证据

本机有 10,968 个线程，其中 4,406 个不是 subagent，9,088 个已归档。按标题和有界命令执行样本统计，常见工作集中在 LaneApp、TOLNSD、SonnetDB、XJETC、IoTSharp、RustSharp、PlateSight 和 Cordonix。前 5,000 条命令执行样本中，2,174 次有 224 次失败，约 10.3%。失败较多的类别包括 Docker、SSH、dotnet、测试和 ripgrep。该样本不是全量成功率，也不能证明模型质量或成本变化。

本机 `.codex/skills` 的 175 个技能入口和 `.agents/skills` 的 20 个入口均通过 `quick_validate.py`。76 个 `agents/openai.yaml`、关键 Python 脚本和 PowerShell 脚本通过静态解析。`.codex/skills` 仍有另一会话留下的 106 个已暂存路径，提交时应保留并分组，不把它们误归入 Cordonix 源码改动。

## 本机配置改动

- 默认推理强度从 `ultra` 调整为 `high`，自动压缩阈值从 900,000 调整为 800,000，低于 Astra 的 872,000 上下文设置。没有做同任务 A/B，因此不宣称质量、延迟或费用已经改善。
- Cordonix 稳定入口默认使用 `--tool-profile codex`。需要 `data_query` 时选择 `local-code`，需要网络、设备或视觉工具时选择 `full`。
- memory、sequential-thinking 和 time 三个与当前内置能力重叠的 MCP server 在全局配置中停用，context7、fetch、REA、发布器、TeamWorkbench 和 Cordonix 保留。停用不会删除配置或缓存。
- `memory`、`sequential-thinking`、`time` 和 `context7` 的 npx 启动改为明确的 Node.js 和 `npx-cli.js` 路径，避免 `cmd /c` 包装。
- Impeccable hooks 改为直接调用唯一的 `.codex` 技能入口 `hook.mjs`，不再调用 `.agents` 的旧批处理入口。
- Sonnet.VIP provider 的明文 bearer token 从有效配置移除，改用 `Invoke-SonnetOpenAI.ps1 -PrintToken` 通过 Windows Credential Manager 提供 command-backed auth。当前凭据是否存在和新客户端是否能完成 provider 请求仍需在重启后的客户端中单独回读。历史备份和 SQLite 仍可能保留旧敏感数据，必须在服务端撤销和轮换后按凭据保留策略清理。

## Cordonix 源码改动

- 新增 `codex` MCP 工具档案，固定广告 30 个本地编码工具，省去 `local-code` 中较少使用的 `data_query`。复合文件操作 schema 仍同时提供 `copy_file` 和 `move_file`。广告选择只改变发现面，不改变 `tools/call` 的完整验证集合。
- `eng/msvc-env.cmd` 在已有 VS 环境时先退出，避免重复展开长 PATH。`eng/test.cmd` 优先使用已核实的 Git 路径，缺失时再用 `where.exe`，消除批处理路径展开导致的 “The input line is too long”。
- README、安装指南、MCP 工具指南、路线图和变更记录同步了新档案及验收边界。

## 验收状态

| 门禁 | 状态 | 证据 |
| --- | --- | --- |
| Windows build | PASS | `CDX_VERSION=0.7.5`，`eng\build.cmd`，MSVC 14.52.37025 |
| Windows final gate | PASS | `CDX_VERSION=0.7.5`，`eng\test.cmd`，所有现有 C11、MCP、批编辑和清理检查通过 |
| New profile C11 checks | PASS | `cdx-tool-profile-tests` included in `eng\test.cmd`，30 个成员和一个省略项均通过 |
| Real stdio profile regression | PASS on Linux, NOT_RUN on Windows | WSL Ubuntu fixture passed 13 checks including the 30-member profile. Windows direct Python-to-cdx launch was blocked by the current execution policy. |
| Linux build/test | PASS | `CDX_VERSION=0.7.5`，`sh eng/test-linux.sh`，native Linux ripgrep remains `NOT_RUN` because it is absent. |
| Package/release | PASS | v0.7.5 workflow `50586181438` passed Windows/Linux, GitHub publication and Gitee source mirroring. Gitee assets were completed by an idempotent repair after an initial upload timeout. Both public releases now have 14 assets. |
| Fresh Codex client adoption | PASS for fresh runtime, UNKNOWN for current connection | Installed pointer now reports v0.7.5 and a fresh `cdx.exe --mcp --tool-profile codex` session returned v0.7.5 with the compact schema. The already-open connection still reports v0.7.4 until reconnect. |
| Provider credential readback | BLOCKED | 当前执行策略不允许在此会话直接运行 token helper |

这份记录不声明模型成本下降。v0.7.5 已从干净提交发布，稳定安装指针和新进程 schema 已回读。现有打开的 MCP 连接仍需重连才能采用新 runtime。
