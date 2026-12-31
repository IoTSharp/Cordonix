# Cordonix

当前开发版新增只读 `git_snapshot`，可一次回读 Git 状态、HEAD、可选本地/远端 ref SHA、期望 SHA 和关联 worktree。它不会提交、推送、清理、重置或检出文件。经验提取和技能清单见[跨会话经验提取](docs/experience-extraction-2026-12.zh-CN.md)与[MCP 工具指南](docs/mcp-tool-guide.md#git_snapshot)。

单程序捕获和原生 SSH 执行的组合输出上限已提高到 8 MiB，适合编译和软件运行日志。大型本地构建使用摘要模式和新的捕获路径。顺序批次和 SFTP 内联读取仍保持较小的回执上限。

**Cordonix 0.11.5** 支持 [SSH 自动选择后端、跨项目 Profile 和本地端口转发](docs/native-ssh.md)，并加入只读 Git 快照回读。
`ssh` 和 `sftp` 默认使用 `backend=auto`，连接前根据身份与路由选择一次。
已有主机别名、Ed25519 身份和 SSH Agent 可用系统 OpenSSH。Windows 原生后端负责指纹、凭据和跳板。两种后端均支持 Windows 会话内的并发回环转发。
在同一 Windows MCP 会话中，每次原生执行或 SFTP 请求都可用 [`reuse_ms`](docs/native-ssh.md#reuse-a-verified-connection) 复用已验证的直连或跳板连接，每次独立打开通道。默认不复用。使用前核对当前 MCP 连接声明的字段。
[交互式堡垒机](docs/native-ssh.md#select-an-asset-through-an-interactive-bastion) 可通过 `stage`、`error_kind` 和 `remote_outcome` 区分访问拒绝、提示符超时和命令结果未知。
Windows 原生 SSH 支持 [known_hosts 和本地 Agent](docs/native-ssh.md#native-windows-identity-and-host-trust)。
[USM/GateShell](docs/native-ssh.md#usm-gateshell-with-the-existing-dpapi-vault) 可用默认用户配置中的命名连接读取 DPAPI 凭据、核对菜单资产并验证提权。也可通过 `cdx.exe --request -` 从标准输入读取一次 JSON 请求。
连接现场先使用 `action=diagnose` 做一次有界只读检查。首次切换免密时使用 `action=bootstrap_key`，由受保护的凭据别名安装公钥并独立验证私钥登录。结果分别报告主机信任、认证和远端命令状态，不接受明文密码。
Windows 上还可以用 `action=xshell_scan` 扫描最多 10,000 条 Xshell 会话元数据，用 `action=xshell_connect` 由 Cordonix 原生 SSH 读取选中会话的身份、兼容的保存密码或私钥路径并完成登录。整个过程不会启动 Xshell，密码只在进程内存中使用，不返回、不写日志。连接仍需提供独立核验的主机指纹或 known_hosts。原有 SSH、SFTP、Profile、known_hosts、Agent、跳板和交互式堡垒机入口继续保留。\nWindows 正式包保留 WinCNG，并静态链接 OpenSSL 来验证 Ed25519 主机密钥和读取未加密的 Ed25519 私钥。通过 `tool_info` 核对 `native_ssh_crypto=hybrid`。自行构建时可用 `CDX_SSH_CRYPTO=wincng` 选择纯 WinCNG。

**Cordonix 0.9.1 的 Windows SFTP** 支持[上传、下载和校对文件或目录](docs/native-sftp.md)。用 `local_path` 指定本地绝对路径，用 `path` 指定远端路径，传目录时加 `recursive=true`。上传和下载都需要 `allow_write=true`，只创建新目标，传完自动逐字节校验。两边已有文件时，用 `compare` 只读校对。

**0.8.0** 新增[异构只读批次](docs/combined-reads.md)、[ZIP 和程序集元数据](docs/file-metadata.md)、[Git 输出断言与自动分配输出预算](docs/execution-assertions.md)及[混合换行原样编辑](docs/single-document-edit-batches.md)。使用前先核对当前连接的工具和参数。

**常用命令可以直接选模板。** Git 查差异、查历史，.NET 构建、测试，Docker 查容器、查日志，以及 GitHub 查 PR、查 Issue，共 8 种。使用 `execute_program` 或 `cdx --run`，在 `template` 和 `args` 中任选一种。见[中文示例与实测结果](docs/first-call-reliability.zh-CN.md#八个命令模板)和[完整字段表](docs/mcp-tool-guide.md#command-templates)。

项目功能和新增验收代码使用 C11。`cdx --summarize-receipts` 可直接汇总原始验收回执。每条输出流必须明确选择一种编码，支持严格 UTF-8、CP936 和 `gbk`（CP936 别名），同时检查进程状态和每路输出的解码结果。UTF-8 与 CP936 混合模式不受支持。

**0.7.4 发布版**支持把与 MCP 相同的参数对象交给 `cdx --run arguments.json` 或 `cdx --run -`。每个参数单独传递。执行完成后，标准错误流显示程序、用途和结果，标准输出保留 JSON。已有日志可以按流、按页回查。详见[使用分析与路线图](docs/first-call-reliability.zh-CN.md)和[调用示例](docs/mcp-tool-guide.md#one-shot-execution)。已经运行的 0.7.2 客户端会继续使用原进程，安装新包并重新建立连接后才会采用新能力。

0.7.1 提供原生 Windows 安装、稳定 MCP 启动和两阶段每日更新。安装及旧配置迁移见[安装说明](docs/install-update.md)，日常工具调用见[Windows 工作流迁移](docs/shell-free-workflows.md)。

0.6.2 提供[单文档顺序批量编辑](docs/single-document-edit-batches.md)、显式 MCP 工具配置、
可回读原始输出的执行摘要，以及分两阶段完成的每日启动更新。
`workspace_edit.edits` 用一次初始 SHA 校验执行 1..32 次顺序编辑，全部成功才更新内存；
任一步失败则整批回滚，默认只返回有界差异预览。旧单次编辑调用继续兼容，写盘仍需显式提交。
构建、发行与本机更新的当前证据见 [HANDOFF.md](HANDOFF.md)。

0.6.2 还包含带名称的 `read_files` 批量片段结果，以及 SSH/SCP 兼容入口。当前 MCP 共 41 个工具，`local-code` 提供 33 个工具，`codex` 提供 32 个常用本地编码工具。安装和使用状态详见 [HANDOFF](HANDOFF.md)。

已发布并验收：[GitHub v0.6.2](https://github.com/IoTSharp/Cordonix/releases/tag/v0.6.2) / [Gitee v0.6.2](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.6.2)，发行源码为干净的 `00317be`。Windows/Linux 源码及标签 CI、GitHub 正式发布和 12 个 GitHub 附件通过核验，Gitee 的 12 个正式附件在标签工作流留下部分发布后完成补传并公开回读。本机稳定入口和新 MCP 进程已验证 0.6.2 版本及带名称的批量读取 schema。完整回执见 [HANDOFF.md](HANDOFF.md)。

0.5.0 修复 MCP 重叠请求导致列目录报错的问题：同一连接的工具调用进入有界 FIFO，顺序执行，支持排队取消和明确的未执行诊断。详见[请求调度](docs/mcp-request-scheduling.md)。现有 0.4.1 连接在加载新版运行时之前，仍需逐个等待调用完成。

0.5.0 新增运维工具 `vnc_screenshot`：给出远程 IP 和 PNG 保存路径即可截图，端口默认 `5900`。未提供密码时先尝试无密码访问；服务端要求认证时，复用当前用户的已存凭据，或弹出密码输入框。用户提供的密码只在认证成功后保存到 Windows 当前用户凭据管理器。详见 [VNC 截图](docs/native-vnc.md)。0.5.0 当时提供 35 个 MCP 工具。

0.4.1 已提供每日首次启动时独立运行的 `cdx --checkupgrade` 后台实例，主程序继续运行；该实例只检查并下载校验后的包，下一次稳定入口调用时安装替换、删除旧版本目录，并通过 stderr 通知当前智能体。GitHub 优先、Gitee 回退，保留显式关闭的选择并记录结果。Windows/Linux 打包门禁实际验证检查、下载和下一次安装两个阶段。旧安装需要维护方迁移一次启动器，Linux 稳定入口为 `launch.sh`。详见[安装与自动更新](docs/install-update.md)。

0.3.0 新增 `stat` 和 `find_program`，接入既有数据查询、发现和文件操作能力，MCP 共 34 个工具。先看[工具选择与客户端发现指南](docs/mcp-tool-guide.md)，再看[缺口实施与验收](docs/capability-gaps-20261106.zh-CN.md)、[数据查询](docs/data-query.md)、[文件元数据](docs/file-stat.md)、[程序发现](docs/program-discovery.md)、[文件发现](docs/file-discovery.md)和[文件操作](docs/file-operations.md)。

Windows 原生 `screenshot` 提供桌面、区域、指定窗口和前台窗口 PNG 截图，以及有界窗口列表。参见[截图方法与结果边界](docs/native-screenshot.md)。已有安装版连接需要加载新运行时后才会显示新增工具。

已发布的 0.3.1 补丁修复未设置 PATH 时的显式候选、Windows 1970 年前时间、POSIX 符号链接/`..` 元数据路径、目录隐藏标志及虚拟环境解释器发现，同时保留程序发现的中断和错误状态，排除旧式 Windows 可执行格式。验证与发布状态分别记录于 [HANDOFF.md](HANDOFF.md)。

后续工作见[三阶段路线图](ROADMAP.md#active-three-stage-program-2026-11-05)和[实施与验收计划](docs/implementation-plan-2026-11-05.zh-CN.md)：依次改善上下文成本、编程与数据任务、设计与办公交付。每项以实际需求和验证结果决定取舍；计划不代表功能已经可用。

0.2.0 还包含 Windows/Linux 原生 `create_directory` 和有界顺序批量读取 `read_files`。HTTP 新增 `representation=both|text|base64`，默认仍为 `both`，text 解码失败保留原始 Base64。参见[批量读取边界](docs/batch-read.md)、[HTTP 表示](docs/native-http.md)和[MCP 兼容审计](docs/mcp-compatibility.md)。发布与安装版采用的实际证据单独记录在 HANDOFF.md。

当前 MCP 适配器还会在分发前拒绝格式错误或未知的 `tools/call`，返回 JSON-RPC `-32602`。确定性的操作失败会增加外层 `isError: true`，同时保留原始状态 JSON；partial、preview、no-match、不支持平台和未知结果仍保持文本结果。当前 34 工具已通过 Windows/Linux 真实 MCP 检查，包含程序发现的异步取消；实测计数见 HANDOFF.md，新客户端采用仍是独立门禁。

0.1.0 增加原生 SSH、HTTP、SFTP、TCP/Telnet/MQTT、串口、本机代理自动评估与调用概要，共 24 个工具，保留 v0.0.5 的全部 19 个工具及已发布字段。Windows/Linux 原生与 MCP 门禁、真实协议交互及便携包验证均已通过；正式标签签名、双站发布和公开回读记录见 [HANDOFF.md](HANDOFF.md)。

仓库根目录的 [`ssh-wrapper.cmd`](ssh-wrapper.cmd) 和
[`scp-wrapper.cmd`](scp-wrapper.cmd) 是供部署脚本使用的可选 Windows
OpenSSH 兼容入口，支持通过环境变量覆盖私钥路径，并与类型化的原生
`ssh`/`sftp` 工具分开。具体参数和边界见 [SSH/SCP 兼容入口](docs/ssh-scp-wrappers.md)。

0.0.5 增加 Windows 进程查询、实验性原生手机能力及 Microsoft Store/便携版 PowerShell 7 兼容修复。新版本发布与本地定时自动更新的结果单独记录在 HANDOFF.md；下方 v0.0.4 的完整验收是历史证据。

2026-11-02，本机原有每小时任务已通过 Gitee 自然完成 0.0.4 → 0.0.5 升级。稳定启动器建立的新 MCP 连接提供全部 19 个工具，回读的源码 revision 与干净发行构建一致；已有连接继续使用原来的程序。

WinGet 发行正在以 `IoTSharp.Cordonix` 提交收录；安装边界、入库状态和新版本自动提交 PR 的流程见 [WinGet 说明](docs/winget.md)。

已发布并验收：[GitHub v0.4.1](https://github.com/IoTSharp/Cordonix/releases/tag/v0.4.1) / [Gitee v0.4.1](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.4.1)，干净发行源码为 `d8a67cf`。本版增加每日后台更新检查、完善全部 MCP 工具说明，并准确指出 `create_file` 的错误参数。两站 12 个附件逐项哈希一致，原始压缩包验签通过、篡改副本均被拒绝。改动和升级方法见[发行说明](docs/release-notes.md)，验收回执见 [HANDOFF.md](HANDOFF.md)；下面保留 0.3.1 的上一版验收基线。

当前 41 个 MCP 工具及其命名参数均提供使用说明。[工具指南](docs/mcp-tool-guide.md)覆盖工具选择、默认值、条件参数和内存／磁盘边界；真实 MCP 测试在发布前检查说明是否完整。

已验收发行版：[GitHub v0.3.1](https://github.com/IoTSharp/Cordonix/releases/tag/v0.3.1) / [Gitee v0.3.1](https://gitee.com/IoTSharp/Cordonix/releases/tag/v0.3.1)，干净发行源码为 `0c50aab`。两端 12 个上传附件的 SHA-256 完全一致，四份原始压缩包通过精确标签 OIDC 验签，四份篡改副本均被拒绝。下载的 Windows/Linux 程序均提供全部 34 个 MCP 工具，分别通过 165/166 项真实协议检查及补丁回归。本次证据见 [HANDOFF.md](HANDOFF.md)；安装版客户端采用单独验收，v0.3.0/v0.2.0 附件保持不变。WinGet 收录仍需通过微软的独立验证和审核。


**面向 AI 编程代理的原生执行与内存工作区。**

[![Windows 检查](https://github.com/IoTSharp/Cordonix/actions/workflows/ci.yml/badge.svg)](https://github.com/IoTSharp/Cordonix/actions/workflows/ci.yml)

[English](README.md) · [路线图](ROADMAP.md) · [安装与更新](docs/install-update.md) · [参与贡献](CONTRIBUTING.md) · [安全说明](SECURITY.md) · [隐私政策](https://github.com/IoTSharp/Cordonix/blob/main/PRIVACY.md)

Cordonix，简称 **cdx**，为智能体提供直接调用本地程序和处理源文件的工具。程序参数保持原样，文本编码明确可控，多次读取和编辑可以留在内存中，直到显式提交。

通过[安装与更新说明](docs/install-update.md)或[可复制 AI 提示词](examples/cordonix-install-update-prompt.md)安装 Windows x64 ZIP 或 Linux x64 tar.gz。安装器检查 SHA-256 和实际程序版本，GitHub 不通时转向 Gitee；每日首次启动的独立后台实例先下载并保存校验后的包，下一次稳定入口调用时再安装替换、删除旧版本并通知当前智能体。旧安装需完成一次启动器迁移，已有 MCP 连接继续使用原程序。正式 tag 使用 `vMAJOR.MINOR.PATCH`；[GitHub Release](https://github.com/IoTSharp/Cordonix/releases) 和 [Gitee Release](https://gitee.com/IoTSharp/Cordonix/releases) 提供相同成果物。

当前实现是 **支持 Windows 和 Linux 的纯 C11 MVP**，可执行程序运行时不依赖 Python 或 PowerShell。Windows 构建使用 MSVC；Linux 使用 GCC、系统 libc/iconv 和 pthread。Cordonix 是独立开源项目，不属于 OpenAI 官方产品。

## 解决什么问题

AI 编程过程中，一些反复出现的失败来自工具边界：Shell 转义改变了参数，旧编码被替换成乱码，过期补丁覆盖了新内容，取消命令后仍留下子进程。

Cordonix 把这些边界变成明确的请求和结果：

- 通过 `program`、`args[]`、`cwd` 和超时启动原生程序，用 Windows Job Object 或 Linux 进程组管理本次创建的工作负载。
- 文件只需首次读入，后续读取、搜索和编辑使用内存中的版本，提交由调用方明确发起。
- 严格处理 UTF-8、UTF-16、BOM、换行符和显式指定的 CP936/GBK，不使用静默丢字节或替换字符。
- 编辑前检查预期 SHA-256 和匹配次数，提交前再次核对磁盘文件版本。
- 分别报告程序退出码、输入错误、编码错误、文件冲突和内存脏状态。

Git、ripgrep、编译器和 Codex 的 `apply_patch` 仍是配套工具。Cordonix 负责它们与智能体之间的执行、文档边界。

## 当前状态

项目处于开发 MVP 阶段。Windows 已有实际 Codex 使用证据；Linux 已在 WSL Ubuntu 24.04 完成本地原生测试和 MCP stdio 验证。

| 部分 | 当前证据 | 尚未覆盖的边界 |
|---|---|---|
| Windows 进程核心 | 本地 35 项检查通过，包含子进程环境隔离 | 更广泛应用和长时间负载仍需验证 |
| 编码与内存文档核心 | 36 项核心检查与 25 项编码/接线边界检查通过 | 外部工具读取磁盘，看不到未提交的内存修改 |
| CLI 与 MCP | 0.9.1 提供 41 个工具，`local-code` 提供 33 个，`codex` 提供 32 个；合并后的验证记录见 HANDOFF.md | Windows 进程查询和新增通信工具在 Linux 返回 not_supported；协议迁移、新客户端采用和界面显示另行验收 |
| 原生 SSH 客户端 | Windows 支持 WinCNG、Ed25519、本地 Agent 及堡垒机交互 | Linux 使用系统 OpenSSH。原生 GateShell 需要授权的命名连接。 |
| 新文本文件 | 两平台各 20 项原生检查，以及 8 项共享 MCP 检查 | 已有路径不覆盖，父目录必须存在 |
| Linux | 既有 CI 证据包含 276 项完整检查（含 Git/rg 适配器）；10 月 31 日 WSL 重跑通过 102 项 MCP、17/17 项 Git 适配器，因本机没有原生 rg 将 rg 标记为 `NOT_RUN` | Linux Codex 模型调用仍需认证。ACL/xattr 不支持，多发行版和更长时段仍单独验收 |
| Windows/Linux 便携包 | v0.3.1 ZIP/tar.gz、校验和、干净构建 revision、官方 SPDX 验证及独立验签的 OIDC provenance | Windows Authenticode 与更广目标环境另行验收；已发布标签和附件保持不可变 |

上述结果是本地验证，不是性能基准，也不代表不会发生错误。各项验收边界见[质量门禁](docs/quality-gates.md)。

## 本机 Codex 会话审计带来的改动

2026 年 10 月 31 日审计本机 Codex 历史，共得到 109 个会话。记录中有 11,568 次外部命令调用、983 条失败记录、192 次明确的 `.ps1` 文件变更和 179 次明确的 `.py` 文件变更。反复出现的工作主要是进程及浏览器/任务状态盘点、JSON 状态回读、Git/ripgrep 检查和有界文件批处理。这些数字用于确定重复点，不表示所有脚本都应被 C 实现替代。

当前吸收的第一个缺口是 `query_processes`。它是只读的 Windows C11 操作，返回有界进程快照，可按可执行文件名和命令行字面片段筛选，并报告 PID、父 PID、路径、尽力读取的原始命令行和精确创建 `FILETIME`。权限不足、取消、超时、输出上限和部分枚举都会保留为明确状态。Linux 返回 `not_supported`，不会退回 Shell、Python 或 PowerShell。这个操作包含在 v0.0.5 中；安装升级后加载新运行时即可使用对应 MCP 工具。

## 原生手机能力（实验中）

新增 `phone` 工具，使用 C11 和 Windows 系统蓝牙接口实现 MAP 短信、PBAP 联系人/最近通话分页、HFP 电话控制，以及实验性的 Apple Notification Center Service（ANCS）应用通知接收，不依赖原来的 .NET 桥接程序。接口包含短信列表/正文、验证码提取、联系人读取、发短信、拨号、接听、挂断，以及有时限的收件箱变化、来电和应用通知等待。发送和电话操作默认预览；Linux 的设备操作明确返回 `not_supported`。

2026 年 11 月 1 日的后续构建已在 ANCS 服务发现前打开有界原生 `GattSession` 并请求保持连接；当天较早检查返回 `connection_failed`（`0x8007048F`，阶段为 `ancs_service_discovery`）。这记录的是 Windows BLE 链路当时未建立，不能据此判断手机权限已关闭。下述重试验收已在保留配对的情况下恢复访问。此前重新配对后的真机运行仍成功读取过新的微信事件，日期和边界见[原生手机接口](docs/phone-native.md)。

ANCS 首次服务发现遇到链路不可达时，现会在首次尝试后最多重试 5 次，每次间隔 500 毫秒，支持取消并共用请求总时限。结果返回尝试次数、重试次数和是否耗尽重试次数。窗口中的应用通知请求总时限为 60 秒，并显示实际次数。

2026 年 11 月 1 日后续真机检查在重试 1 次后、第 2 次尝试成功，两个 ANCS 订阅均已建立，并读到 3 条已有的 Apple 电话通知。本次没有收到新的微信事件。

用户删除配对并重新配对后，ANCS 订阅和通知内容读取已成功，实际读到已有的 Apple 电话通知；之前的服务不可达（`0x8007048F`）在那次窗口检查中未再复现。现已改为在同一次订阅和总时限内接收最多 `max_entries` 条；已有通知过多时丢弃最旧的已有事件，为新事件保留返回槽位，中途失败也保留已完成的事件。后续真机窗口检查捕获到新的微信事件（`com.tencent.xin`、`preexisting=false`），并丢弃了 511 条已有事件。界面每次监听最多 60 秒或 20 条，区分已有、新增、更新和移除通知，并显示监听结束。

真机测试复用了 Windows 已有的 iPhone 配对。经用户授权发送了一条短信并拨打一次短电话后挂断，用户确认两者都已收到；电话状态回读为通话中、挂断后空闲。后续联系人请求返回一个含电话号码字段的完整 vCard，短信列表返回五条元数据。来信/来电检测、接听和短信正文/验证码仍待实测，电脑端双向通话音频未实现。Windows 的 `--phone-ui` 原生窗口现已提供电脑蓝牙名称、搜索、置顶配对确认、删除配对，以及带期限和状态显示的 HFP 持续连接。Windows 配对记录删除已回读验证，确认框置前已获用户确认。改用 Windows 设备配对接口的原生 C ABI 后，第二台 iPhone 重新配对并保持 HFP 连接成功，用户也确认手机端显示电脑已连接。窗口已使用 Windows 视觉样式、系统字体、随显示器调整的 DPI 缩放和浅色/深色/高对比度配色，并支持调整大小。配对后可分别检测来电状态、短信、联系人、最近通话和 ANCS 应用通知的实际访问能力，查看 iPhone 授权说明和分页同步预览；短信变化等待为 30 秒，可取消；应用通知只保留当前等待窗口，不同步历史。检测不会读取或替用户开启 iPhone 的授权开关。完整参数、使用示例和验收边界见[原生手机接口](docs/phone-native.md)。

## 内存工作区如何使用

```text
workspace_open -> workspace_read / workspace_search
               -> workspace_edit（预演或修改内存）
               -> workspace_commit -> 外部构建 / Git 操作
               -> workspace_close
```

`workspace_edit` 默认只预演。设置 `dry_run=false` 后只改内存；`workspace_commit` 才会重新读取磁盘文件标识和 SHA，随后替换单个文件。检测到冲突时，磁盘内容保持原样。

结果明确区分 `dirty_in_memory` 与 `written_to_disk`。关闭脏文档需要先成功提交，或者明确设置 `discard=true`。会话结束会丢弃未提交内存，不会偷偷写回磁盘。

内存文档属于一个运行中的会话。MCP 保持进程常驻；多次独立执行 `cdx --request` 不会共享文档 ID 或未提交修改。

## 工具接口

| 工具 | 用途 |
|---|---|
| `tool_info` | 查询版本、平台及文档计数。开发版 MCP 同时返回 `tool_profile` 和 `advertised_tools`，供调用方与实际可见工具核对 |
| `current_time` | 通过原生实时钟返回带固定 UTC 偏移的 ISO 8601 当前时间，默认 `+08:00`，不启动 PowerShell 或其他 Shell |
| `ssh` | Windows 原生后端支持 IP 直连、SSH 跳板、交互式堡垒机和 MCP 会话内回环端口转发。OpenSSH 支持 Windows 和 Linux 非交互执行，以及 Windows 并发端口转发。 |
| `http` | WinHTTP 原生 HTTP/HTTPS 请求，支持头、正文、代理、有界输出和取消 |
| `sftp` | [上传、下载和校对](docs/native-sftp.md)支持 OpenSSH 流式文件及递归目录（单文件或整棵目录树最多 64 MiB）和 Windows 原生文件或目录（256 MiB）。两者均支持 `stat`、有界 `read` 和独占创建的 `write`。 |
| `network` | TCP/Telnet 有界收发，以及 MQTT 3.1.1 连接、QoS0 发布 |
| `serial` | 被动串口枚举和诊断；显式请求后可主动探测、配置和字节收发 |
| `phone` | 实验性的 Windows 原生配对/删除配对、持续连接、短信、联系人分页、电话控制与有时限等待 |
| `execute_program` | 原样传递 argv，限制输出和超时，回收任务所属进程 |
| `query_processes` | 纯 C 只读查询 Windows PID、父 PID、创建时间和原始命令行；Linux 明确返回 not_supported |
| `create_file` | 按严格编码创建新文本文件，不覆盖已有路径，父目录须存在 |
| `create_directory` | 创建目录并返回绝对路径；按需显式补建父目录、接受已有目录 |
| `list_directory` | 列出目录的直接子项，可包含隐藏项并限制结果数 |
| `resolve_path` | 规范化已存在的绝对文件系统路径，返回路径及类型 |
| `verify_encoding` | 按声明编码批量验证磁盘文件，可约束数量和目录范围 |
| `workspace_open` | 按显式编码或严格 BOM/UTF-8 检测读入文件 |
| `workspace_read` | 按字节/行范围、末尾 N 行或完整原文读取内存版本 |
| `read_file` | 按路径和编码，一次读取磁盘的行范围、末尾 N 行或完整原文 |
| `read_files` | 在共同截止时间及正文/输出预算内读取 1～32 个磁盘文件，保留逐项结果和可选名称 |
| `batch_read` | 按顺序组合 1～16 项本地只读查询，保留逐项结果 |
| `read_metadata` | 分页列出 ZIP 目录，或读取托管 PE 程序集及版本资源 |
| `data_query` | 对 JSON、JSONL、CSV 做投影、过滤、计数、分组与分页，保留数字精度及部分结果状态 |
| `find_files` | 复用 rg，对完整的有界文件扫描排序、去重和分页 |
| `stat` | 查询文件、目录或链接元数据，保留字段可用性、时间表示单位与缺失路径上下文 |
| `find_program` | 按显式候选及 PATH 有界发现可执行程序，不运行候选程序 |
| `hash_file` | 按二进制字节流计算 SHA-256 |
| `copy_file` | 原子发布新的普通文件，遇到已有目标明确报冲突 |
| `move_file` | 在支持的同一文件系统内原子移动普通文件，不覆盖目标 |
| `workspace_edit` | 根据 SHA 与匹配次数预演或执行精确内存替换 |
| `workspace_convert_encoding` | 预演或执行 UTF-8/UTF-16/CP936 的无损内存转码 |
| `workspace_commit` | 校验当前磁盘版本后提交单个文档 |
| `workspace_status` | 查询内存版本和脏状态，不重新加载磁盘 |
| `workspace_search` | 在内存版本中查找 UTF-8 字面文本 |
| `workspace_close` | 释放文档，显式处理未提交内容 |

工具定义提供中文 `title`，例如“执行本地程序”“编辑文本（仅内存）”“提交文件到磁盘”，工具标识保持不变。标题是固定的；Cordonix 另从每次调用已有参数生成简短概要，例如 `git.exe：查看仓库修改状态 · Cordonix`、`读取文件 · Services/DingTalkOptions.cs · 第 61～90 行`。

概要放在结果 `_meta["cordonix/summary"]` 中；客户端提供 `_meta.progressToken` 时，还会在执行前通过标准进度消息发送。格式化使用有界 C11 规则，不调用大模型、不增加工具输入字段、不读取脚本推测业务，也不把概要重复写入模型可见的 `content`。折叠条目是否采用概要由客户端决定，桌面显示单独验收。详见[概要与客户端接入约定](docs/call-summaries.md)。

## Windows 只读进程查询

CLI/MCP 的 `query_processes` 保留 v0.0.5 已发布约定。可选 `name` 按可执行文件名筛选，`command_contains` 按命令行字面片段筛选，均按 ASCII 不区分大小写比较。

```json
{"command_contains":"Publish-QueuedBlogs","max_entries":10,"timeout_ms":5000}
```

结果的 `entries` 包含 PID、父 PID、可执行文件名与路径、尽力读取的原始命令行，以及精确 JSON 整数 `creation_filetime`。读取方应保留整数原文或使用支持大整数的解析器；JavaScript Number 可能使 FILETIME 舍入。受保护或已经退出的进程可能返回 null 元数据。结合 `status`、`inaccessible`、`skipped` 和 `truncated` 判断，部分扫描零结果仍是 UNKNOWN。快照不授权结束进程。Linux 返回 `not_supported`，不以解释器回退。

## 程序执行边界

新增通信工具使用 Windows 系统 API 和已有静态 libssh2，不安装外部客户端。具体范围与取舍见[通信协议评估](docs/communication-protocols.md)。MQTT 当前不含 TLS、认证、订阅；串口实物验收另记。FTP/FTPS 暂待具体兼容场景后决定，Linux 新增通信操作明确返回 `not_supported`。

内置网络连接默认 `proxy="auto"`：先直连，网络连接失败后限时探测本机 7890/1080，并完成 HTTP CONNECT/SOCKS5 握手再选路。`proxy="direct"` 禁用回退，显式代理指定单条线路。目标认证、TLS、主机密钥、HTTP 状态错误及已发送后的不确定结果不触发重放。详见[本机代理选路](docs/local-proxy.md)。串口设备访问仍为本地操作。

使用前先检查当前连接公布的 `ssh` 参数。默认 `native` 后端使用静态 libssh2 与 Windows CNG。
需要复用已验证的系统身份时，显式选择 `backend=openssh` 和 `action=execute`。
省略用户和端口即可继承 OpenSSH 配置。详见 [SSH 使用与回执说明](docs/native-ssh.md)。

`execute_program` 管理一次有界调用。主进程退出后，即使退出码为 0，仍会回收本次所属的剩余进程。需要持续运行的浏览器、守护进程和服务应由现有的生命周期管理入口启动。`completed` 表示命令退出状态符合预期，并不保证它启动的浏览器继续存在。结果同时提供 `active_processes_before_cleanup`、`active_processes_after_cleanup` 和 `cleanup_complete`。

`args` 是扁平的原生 argv 数组。PowerShell 7 的 `-File` 不会把后续 argv 自动重组为脚本的命名 `[string[]]` 参数；应在保存的脚本中构造数组，或使用目标脚本明确支持的数据接口。`output_encoding` 只指定捕获字节的解码方式，不改变子程序的输出编码。遇到 `encoding_error`，先查看 `process_status`、`exit_code` 和保留的 Base64 字节，再决定是否重试。详见[执行边界与示例](docs/execution-boundaries.md)。

Windows 已保存脚本可使用实际安装的 PowerShell 7 `pwsh.exe` 绝对路径，包括 Microsoft Store 和便携版。使用 `-NoProfile -File` 及已存在的绝对脚本路径；命令字符串、编码命令和 Windows PowerShell 5.1 仍在启动前拒绝。PowerShell 版本由调用方选择。这项兼容修复包含在 v0.0.5 中；v0.0.4 仍限定 MSI 安装路径。

更新后应在实际连接上检查 `tool_info`，已有 MCP 进程会继续使用旧版本。子任务的 `timeout_ms`（最长 30 分钟）与客户端工具调用期限是两层限制；预计超过客户端期限的分析应使用可轮询的终端会话，或在启动前配置足够的客户端期限。通道超时且未收到结果时，执行结果仍未知，应先检查原进程及产物再决定是否重试。详见[失败诊断与长任务处理](docs/execution-boundaries.md#child-deadlines-and-mcp-client-deadlines)。

`query_processes` 使用 Windows 进程枚举和原生进程元数据 API。`name` 与 `command_contains` 是字面 ASCII 不区分大小写匹配。受保护或已经退出的进程可能返回 `null` 路径、命令行或创建时间，并计入 `partial`/`inaccessible` 结果。原始命令行通过 Windows 进程环境块尽力读取，不构成安全边界；POSIX 后端不实现它。`max_entries`、`timeout_ms` 和 `output_limit_bytes` 都有上限，触及上限时返回 `output_limit` 和 `truncated=true`。

## 子进程环境与外部工具适配器

`execute_program` 的可选 `env` 对象只覆盖子进程环境，例如 `{"HTTPS_PROXY":"http://127.0.0.1:7890","REMOVE_ME":null,"EMPTY":""}`。其余变量从父环境继承；父进程不变。null 删除变量，空字符串保留空值。最多 64 项；名称不空、不含 `=`，最多 255 个原生字符/字节，值最多 32767。Windows 名称不区分大小写，POSIX 区分；非法编码及按平台规则重复的名称在启动前拒绝。

`search_text` 要求 rg 的绝对 `program`、`cwd`、1～32 项 `patterns` 和 1～8 个绝对 `roots`。可选 `globs` 最多 16 项，`literal` 默认 true。每个模式单独传 `-e`，根路径前传 `--`，使用 `--no-config --json`，结果保留 rg 的 `{text}` 或 Base64 `{bytes}` 字段。退出码 1 返回 `no_match`。默认 `encoding=none` 保留字节；显式 UTF-8/UTF-16/GBK 转换由 rg 完成，可能替换非法字节。严格编码验证仍使用 `verify_encoding`。

`git_status` 要求 Git 的绝对 `program` 与 `cwd`，解析 `--no-optional-locks status --porcelain=v2 --branch -z` 的分支、普通、重命名、冲突和未跟踪记录；重命名前后路径分别保留。输出路径允许空格、引号、换行。非法 UTF-8 返回 `encoding_error` 和原始 Base64，不猜测替换编码。`untracked` 可选 `normal`（默认）、`all` 或 `no`。

两个适配器都有超时、取消和输出上限：`timeout_ms` 为 1～60000（默认 30000），`output_limit_bytes` 为 1～262144，`max_entries` 为 1～1000（默认 200）。搜索另有 `max_matches_per_file` 为 1～1000（默认 50），结果会披露该限制。截断不能写成完整成功；Git 与 rg 仍须单独安装。

## 创建新文本文件

`create_file` 会立即创建一个新文件。传入绝对字面路径 `path`、UTF-8 文本 `content` 和可选 `encoding`（默认 `utf-8`）。支持 UTF-8、UTF-8 BOM、带 BOM 的 UTF-16LE/BE，以及 CP936/GBK；拒绝 `auto`。允许空文件；NUL、非法 UTF-8 或目标编码无法表示的字符在写入前拒绝。C API 的输入 UTF-8 与编码后字节均最多 8 MiB，CLI/MCP 还受现有 JSON 帧大小限制。

正文输入字段是 `content`，读取工具返回的 `text` 不是其别名。`path`、`content` 或 `encoding` 缺失或类型错误时，会在写入前指出具体参数。误把 `content` 写成 `text` 时，直接提示改名；只有实际传入 `encoding: "auto"` 才会收到不支持自动编码的提示。

```json
{"operation":"create_file","arguments":{"path":"D:\\project\\new.txt","content":"中文\r\n","encoding":"cp936"}}
```

父目录必须已经存在，已有文件、目录或链接返回 `already_exists`。实现先写入并刷新同目录临时文件，再以不覆盖目标的方式发布；正文和换行原样保留。新文件使用 Windows 目录继承权限或 Linux `0600` 权限，不创建持久内存文档。

结果包含 `written_to_disk`、`cleanup_complete`、编码后 `bytes`、`encoding`，成功时附带 `disk_sha256`。有界 I/O 操作之间检查取消和 15 秒写入期限，不能强制抢占阻塞的同步系统调用。发布后发生错误时仍可能返回 `written_to_disk=true`，应先回读再决定是否重试。`document_commits` 仍只统计内存文档提交。

## 按行读取

`Get-Content ... | Select-Object -Skip 950 -First 245` 对应 `start_line: 951`、`line_count: 245`。新工具 `read_file` 直接按绝对路径和编码读取磁盘快照，也支持一次性 CLI 请求：

```text
build\bin\cdx.exe --request examples\read-lines.json
```

[请求示例](examples/read-lines.json) 中的路径需对应本地文件；已知 GBK 必须指定 `cp936`。如果文件已经通过 `workspace_open` 打开，将相同行参数传给 `workspace_read` 即可读取当前内存版本，包含尚未提交的修改；`read_file` 则始终读取磁盘并释放临时文档。

例如，`Get-Content -LiteralPath 'D:/project/file.cs' | Select-Object -Skip 1990 -First 67` 对应以下 MCP `read_file` 参数：

```json
{"path":"D:/project/file.cs","encoding":"utf-8","start_line":1991,"line_count":67}
```

多个带标题的片段可放入同一个 `read_files` 请求。将 `-Skip M -First N`
转换为 `start_line: M + 1, line_count: N`，返回的 `results` 保持请求顺序，
每项提供的 `name` 会复制到对应结果中。

这会读取第 1991～2057 行。`-Skip 60 -First 30` 对应 `start_line: 61, line_count: 30`；`-Skip 290 -First 27` 对应 `start_line: 291, line_count: 27`。`path` 只填写文件的字面路径，各参数分别传入。CLI 使用时，将参数放入 JSON 请求文件的 `{"operation":"read_file","arguments":{...}}`，再通过 `cdx --request` 调用。

行号从 1 开始。返回文本保留 LF、CRLF、CR；空文件为零行，末尾换行不会多算一行。结果包含实际行数、下一行 `next_line`（到达 EOF 时为 null）、`eof`、编码、换行、SHA 和 `source`。默认最多 200 行、32768 UTF-8 字节；可设置到 1000 行、262144 字节。字节预算不足时只返回完整行并标记 `truncated=true`；首行过长则返回 `line_too_long`，可增加预算或使用原有字节分页。行模式不能与 `offset`/`limit` 混用。

读取前 N 行直接使用原生行范围：`start_line: 1, line_count: N`。[First 100 示例](examples/read-first.json) 直接读取 `encoding_posix.c`，不经过 Shell 管道。

| PowerShell 读取方式 | Cordonix 读取参数 |
|---|---|
| `Get-Content -First N` | `start_line: 1, line_count: N` |
| 读取文件后 `Select-Object -Skip M -First N` | `start_line: M + 1, line_count: N` |
| `Get-Content -Tail N` | `tail_lines: N` |
| `Get-Content -Raw` | `raw: true` |

## 读取末尾行和完整原文

`tail_lines: 55` 对应 `Get-Content -Tail 55`；`raw: true` 对应 `Get-Content -Raw`。`read_file` 和 `workspace_read` 都支持，分别读取磁盘快照和当前内存版本。可用 [read-tail.json](examples/read-tail.json)、[read-raw.json](examples/read-raw.json) 配合 `cdx --request` 直接调用，路径按本机位置调整。

Tail 支持 1～1000 行，文件行数不足时返回全部；Raw 不受行数限制。两者保留原始换行符及末尾换行，返回解码后的文本，编码 BOM 通过元数据表示。成功结果包含 `mode`、实际起始行和行数，并保证 `eof=true`、`next_line=null`、`truncated=false`。

输出仍受 `max_bytes` 限制，默认 32768、最多 262144 个 UTF-8 字节。Tail/Raw 必须完整放入预算；不足时返回 `output_limit`、`bytes_required` 和 `max_bytes`，不返回半份 `text`。可提高预算或改用范围分页。Tail/Raw 不能混用，也不能与 `start_line`、`line_count`、`offset`、`limit` 混用；`raw=false` 保持原有行范围语义。

## 创建目录

`create_directory` 接受绝对字面路径 `path`。`parents: true` 表示补建缺失的父目录，`exist_ok: true` 表示接受已有目录；两项默认均为 false。同名文件返回 `not_directory`，未允许已有目录时返回 `already_exists`。实现直接调用 Windows/POSIX 文件系统 API，无需启动 PowerShell 或其他 Shell。

以下一次调用即可确保目录存在并返回规范化后的绝对 `path`，替代创建目录后再执行 `Get-Item | Select-Object -ExpandProperty FullName`：

```json
{
  "operation": "create_directory",
  "arguments": {
    "path": "D:\\work\\center-query",
    "parents": true,
    "exist_ok": true
  }
}
```

成功结果包含 `type: "directory"`；`created` 表示本次是否新建目标目录，`directories_created` 是本次创建的目录总数。接受已有目录时，分别为 false 和 0。文件系统错误、取消、超时也保留实际创建结果，已创建的父目录会留在磁盘，失败后应先核对结果再重试。一次最多补建 256 个缺失目录，预检超限时不写入。`timeout_ms` 默认 5000，范围 1～60000；截止和取消在同步系统调用之间检查，不保证抢占卡住的文件系统驱动。Windows 沿用普通目录权限继承，POSIX 使用受 umask 限制的 0777。已有目录链接遵循平台行为；字面路径规范化不提供物理路径隔离。

此项目前属于本地开发改动，不包含在已发布的 v0.1.0 或仍连接着的 0.0.5 中；安装更新及客户端重新加载工具列表分别验收。

## 列出目录与解析路径

`list_directory` 接受绝对字面路径 `path`、默认 false 的 `include_hidden` 和默认 200、范围 1～1000 的 `max_entries`。设置 `include_hidden: true` 会包含 Windows HIDDEN/SYSTEM 属性项或 POSIX 点文件，对应文件系统中的 `Get-ChildItem -Force`。结果包含名称、类型、普通文件大小（其他类型为 null）、hidden/system 标志。只列直接子项，不递归，不保证顺序；观察到额外可见项时标记 `truncated=true`。空目录成功返回空数组。

`resolve_path` 规范化绝对路径中的分隔符、`.`、`..`，核对目录项存在后返回 `path` 和 `type`，保留链接名称。根路径可以是指向目录的链接；枚举时不遍历子项链接。Windows reparse 项和 POSIX 符号链接标为 `link`。这两个工具处理文件系统字面路径，不展开通配符或 PowerShell Provider。

不存在返回 `not_found`，与空目录区分；权限、编码、I/O、超时和取消也分别返回。枚举最多 100000 步，5 秒截止与取消在同步系统调用之间检查。[list-directory.json](examples/list-directory.json) 和 [resolve-path.json](examples/resolve-path.json) 可通过 `cdx --request` 或 MCP 使用。

## 编码必须明确

`auto` 识别 BOM 或严格 UTF-8，不会把无法解析的 UTF-8 自动猜成 GBK。旧中文源码应明确指定 `cp936` 或 `gbk`：

```json
{
  "operation": "workspace_open",
  "arguments": {
    "path": "D:\\project\\legacy.c",
    "encoding": "cp936"
  }
}
```

目标编码无法表示新增字符时，工具返回编码错误，不会为了写入成功而丢字节、替换成问号。`workspace_edit` 默认保留当前编码。`workspace_convert_encoding` 在提供最新 SHA 和 `dry_run=false` 后显式改变内存编码，仍须 commit 才落盘。含 Emoji 的 UTF-8 文本转换成 CP936 会被拒绝，内存和磁盘均不变。纯 ASCII 同时兼容多种编码，AUTO 是解释策略，不能证明历史编码；已知 GBK 文件应明确声明。

## 批量验证编码

`verify_encoding` 复用文档核心检查新读取的磁盘字节：严格解码、文本无 NUL、重新编码后字节完全一致。传入 1～32 个绝对路径条目 `paths` 和显式 `encoding`，不接受 `auto`。可选 `expected_count` 必须等于路径条目数，重复条目照常计数。可选 `allowed_root` 按规范化路径做词法范围检查，不约束符号链接的物理目标。整批参数、路径和范围预检完成后才读取文件内容。

替代七文件 CP936 脚本时，使用 `encoding: "cp936"`、`expected_count: 7`、对应 workflow 目录的 `allowed_root`，并传入调用方原来的七个路径。[可运行示例](examples/verify-encoding.json) 使用仓库中的一个 UTF-8 文件，可按实际清单调整。

不相容的 BOM 返回 `encoding_mismatch`；声明 UTF-8 时也接受 UTF-8 BOM。通过表示与声明编码相容，不证明历史编码。逐项结果保留状态及 PASS/FAIL，成功加载文档时附带字节数、SHA 和实际编码。汇总包含请求条目数、已尝试数、通过/失败/未运行数和 `written_to_disk: false`。只有整批成功时，严格解码、无 NUL、往返检查汇总才为 PASS；否则保留 UNKNOWN，不猜测未细分的失败步骤。

默认期限 10000 ms，可设置 1～60000 ms，在文件操作之间检查。MCP 主动取消和 EOF 通过既有工作线程处理，尚未检查的条目标记 NOT_RUN；不能强制抢占已阻塞的系统文件调用。验证不输出源码正文、不修改或提交文件，也不占用持久文档槽位。

## 构建与运行

克隆 [IoTSharp/Cordonix](https://github.com/IoTSharp/Cordonix)，使用仓库已有的 MSVC 构建入口：

```text
eng\build.cmd
eng\test.cmd
build\bin\cdx.exe --version
build\bin\cdx.exe --request examples\request.json
```

使用 Visual Studio 2022 或更新版本的 x64 开发命令行，并安装 C++ 桌面开发工作负载；脚本也能识别已知 Community/Enterprise 安装位置。构建使用 `/TC /std:c11 /W4 /WX /O2 /MT`，输出 `build/bin/cdx.exe`。运行此程序不需要 Python 或 PowerShell。

Linux 安装好 GCC、libc 开发头文件和 GNU `timeout` 后使用：

```sh
sh eng/build-linux.sh
sh eng/test-linux.sh
build/linux/bin/cdx --version
```

两平台使用相同的 JSON 请求和十七个 MCP 工具。Linux 使用绝对 UTF-8 路径，执行错误字段为 `posix_error`；Windows 保留 `win32_error`。Linux 程序动态链接系统库。Windows 完成 `eng\test.cmd` 后，在 PowerShell 7 运行 `./eng/test-package.ps1` 构建和验证本地便携 ZIP，详见[打包说明](docs/packaging.md)。

CLI 入口为：

```text
cdx --version
cdx --request C:\absolute\request.json
cdx --mcp
```

`--request` 处理一次 UTF-8 JSON 操作并返回结果；`--mcp` 启动持续的 stdio 会话。参考 [Codex 配置示例](examples/codex-config.toml)，将 command 改成实际可执行文件绝对路径，再新建 Codex 会话加载服务。

## 使用边界

- 缓存减少 Cordonix 会话内部的重复读取，不接管所有操作系统文件访问，也不会让编译器自动读取内存版本。
- 一个会话最多保留 16 个文档，每份编码后的文件最多 8 MiB；原始字节、修改后字节和 UTF-8 视图会额外占用内存。文本分页最多 32 KiB。
- 提交以单文件为单位，不宣称跨文件事务原子性。
- `workspace_status` 展示会话已知状态；提交时才进行新的磁盘变化检查。
- 进程归属用于管理生命周期，不是安全沙箱。被授权启动的程序保留其正常系统权限。
- Linux 清理限定为本次创建的进程组，并有界读取 `/proc` 核实。主动脱离进程组的程序不在保证范围；观察不完整时返回 `cleanup_complete=false`。
- Linux 文档提交支持只有一个硬链接的普通文件，拒绝符号链接；保留 owner/group/mode，写入时间正常更新。当前不保留 ACL 和扩展属性，请勿用于需要这些元数据保证的文件。
- 外部操作发出后超时，不代表它没有完成；再次执行前应先回读状态。
- 没有测量基线时，不承诺性能、磁盘 I/O 或 token 的降低比例。

## 参与贡献

先阅读 [CONTRIBUTING.md](CONTRIBUTING.md) 与 [AGENTS.md](AGENTS.md)。每项贡献围绕一个真实问题或路线任务，遵循已有工具链，用实际运行结果和受控 fixture 验证行为。

使用 [Apache-2.0](LICENSE) 许可证。
