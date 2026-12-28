# Cordonix 安装与自动更新

把[安装提示词](../examples/cordonix-install-update-prompt.md)复制给 AI，或让 AI 读取这个链接。Windows x64 从 v0.7.1 起用正式包中的原生 `cdx.exe` 安装，稳定入口为 `cdx-launch.exe`。Windows 安装、启动、每日检查和待安装更新使用 Cordonix 和系统自带的 `curl.exe`/`tar.exe`。Linux x64 使用 `install.sh`、Python 3.9+ 标准库及 GNU timeout。两端默认在每天首次启动时检查并下载验证后的更新，在下一次稳定入口调用时应用。显式关闭自动更新的设置会保留。

## 下载入口

| 内容 | GitHub（优先） | Gitee（回退） |
| --- | --- | --- |
| 仓库 | [IoTSharp/Cordonix](https://github.com/IoTSharp/Cordonix) | [IoTSharp/Cordonix](https://gitee.com/IoTSharp/Cordonix) |
| Release | [发布与附件](https://github.com/IoTSharp/Cordonix/releases) | [发布与附件](https://gitee.com/IoTSharp/Cordonix/releases) |
| Windows 安装脚本 | [install.ps1](https://raw.githubusercontent.com/IoTSharp/Cordonix/main/install/install.ps1) | [install.ps1](https://gitee.com/IoTSharp/Cordonix/raw/main/install/install.ps1) |
| Linux 安装脚本 | [install.sh](https://raw.githubusercontent.com/IoTSharp/Cordonix/main/install/install.sh) | [install.sh](https://gitee.com/IoTSharp/Cordonix/raw/main/install/install.sh) |
| AI 提示词 | [复制提示词](https://github.com/IoTSharp/Cordonix/blob/main/examples/cordonix-install-update-prompt.md) | [复制提示词](https://gitee.com/IoTSharp/Cordonix/blob/main/examples/cordonix-install-update-prompt.md) |

先将对应脚本下载并保存到本地，检查来源后执行，避免把网络响应直接送进解释器。安装器查询 GitHub https://api.github.com/repos/IoTSharp/Cordonix/releases/latest；GitHub 网络、元数据或资产下载失败时，再使用 Gitee https://gitee.com/api/v5/repos/IoTSharp/Cordonix/releases?page=1&per_page=20 。Gitee 在最多 20 个条目中选择数值最高的稳定版本，忽略预发布和草稿。

Tag 必须是规范的 vMAJOR.MINOR.PATCH，例如 v0.0.1。两个发布源提供相同 tag、源提交和二进制资产：

| 平台 | 压缩包 | 校验文件 |
| --- | --- | --- |
| Windows x64 | `cordonix-<version>-win-x64.zip` | 同名 `.zip.sha256` |
| Linux x64 | `cordonix-<version>-linux-x64.tar.gz` | 同名 `.tar.gz.sha256` |

Linux 发布包由 Ubuntu 24.04 构建，动态链接 glibc；其他发行版需通过实际运行验证。当前不提供 ARM64、macOS 或 musl/Alpine 二进制。Gitee 还会列出自动生成的源码压缩包，安装器只匹配上表中的完整资产名。

## Windows

1. 在 Release 选择 v0.7.1 或更高的稳定版本。下载同一发布源的 `cordonix-<version>-win-x64.zip` 和同名 `.sha256`。核对校验文件里的完整文件名，用本地 SHA-256 工具核对原始 ZIP。需要验证构建来源时读取同名 Sigstore bundle。校验通过后解压到独占临时目录。
2. 以绝对路径运行解压后的 `cdx.exe`，把参数作为独立 argv 传入。首次安装可用现有终端或执行器，已有 Cordonix 就用 `execute_program`。首次启动的原生安装器查询同一发布系列，验证所选包与运行时身份并建立用户目录安装。

```text
cdx.exe --install
cdx.exe --install --install-root D:\Tools\Cordonix --source gitee
cdx.exe --install --source auto --proxy http://127.0.0.1:7890
```

默认安装根目录为 `%LOCALAPPDATA%\Cordonix`，`versions\<version>` 保存版本文件，`current.json` 指定当前版本。系统版本须提供 Windows 自带的 curl 和 tar。安装回执的 `launcher` 是原生稳定入口的绝对路径。将它填入已有的 Cordonix 表，保留其他 MCP 注册和用户设置。60 秒启动预算为已有待安装包时的校验和应用留出时间。

```toml
[mcp_servers.cordonix]
command = 'C:\Users\USER\AppData\Local\Cordonix\cdx-launch.exe'
args = ['--launch', '--mcp', '--tool-profile', 'full']
startup_timeout_sec = 60
tool_timeout_sec = 300
```

`full` 展示该版本的全部工具。0.7.6 的三个档案分别为 39、31、30 项。当前开发版的 `full` 为 42 项，`local-code` 为 34 项（含
`data_query`），`codex` 为 33 项，并包含只读 `git_snapshot`。更换档案后需新建 MCP 连接，核对
[`tool_info` 与客户端可见清单](mcp-tool-guide.md#discover-the-connected-contract)。
显示工具不会授予访问设备、远程主机或修改文件的权限。

```text
cdx.exe --install --check-only
cdx.exe --install --disable-auto-update
cdx.exe --install --enable-auto-update
cdx.exe --checkupgrade --install-root C:\absolute\Cordonix
```

`--check-only` 只查询线上版本。`--install` 手动安装或升级，复用已经下载的待安装包。`--checkupgrade` 只检查和准备待安装包。原生入口按本地日历调度，已有 Windows 计划任务属于历史安装。旧版曾显式注册过任务时，先按照旧版明确的入口及归属停用该任务，再迁移配置。若原本启用了自动更新，用原生入口显式恢复。历史脚本供旧版及其兼容性测试使用。[旧 PowerShell 安装入口](../install/install.ps1)

## Linux

```sh
sh /absolute/install.sh
```

默认安装根目录是 `~/.local/opt/cordonix`，可用 `--root /absolute/path` 更换。版本位于 `versions/<version>`，稳定启动入口是 `<root>/launch.sh`；`current` 是验证通过后原子切换的符号链接。`--source gitee` 可固定来源，默认 `--source auto` 保留 GitHub 优先、Gitee 回退。网络代理采用进程环境的 `HTTPS_PROXY`/`HTTP_PROXY`，初次安装的代理环境会保存供自动任务使用；可在 `update-settings.json` 调整。不要在代理 URL 中写入凭据。

```toml
[mcp_servers.cordonix]
command = '/home/USER/.local/opt/cordonix/launch.sh'
args = ['--mcp']
startup_timeout_sec = 15
tool_timeout_sec = 300
```

Linux 启动器补查后通过 `current` 符号链接选择版本；自定义安装根目录时，同样使用该根目录下的稳定绝对路径。旧的 `<root>/current/cdx` 入口仍然有效，但绕过启动补查，只能依赖定时任务。

默认 `auto_update=daily_startup`，无需用户 systemd 管理器。`--enable-auto-update` 可重新启用曾关闭的更新，并按兼容行为额外注册每日用户 timer。该备用服务单次最多 190 秒，安装器内部另有 170 秒预算及 180 秒外层超时。它不使用 sudo，也不修改全局 PATH。用户管理器不可用时回执报告 `auto_update=startup_fallback` 和注册错误，每日启动检查仍可使用。

```sh
sh /absolute/install.sh --check
sh /absolute/install.sh
sh /absolute/install.sh --disable-auto-update
```

`--schedule-dry-run` 只处理 `<root>/systemd` 中的定义，回执标记真实注册 `NOT_RUN`。

## 自动触发、诊断和旧安装迁移

稳定启动器每天首次启动时开启独立后台实例，主程序继续启动。后台实例只准备已验证的包，下一次稳定入口启动时重新校验并切换版本。状态写到安装根目录，安装成功后的版本变化通过 stderr 提示，MCP stdout 供协议使用。

- Windows 原生安装记录 `update-settings.json`、`last-update-check.json` 与 `pending-update.json`。Windows 待安装包为 `.native-update.zip`。`last-update-check.json` 的 `checking` 表示后台尝试已开始。退出失败和待安装状态由 `status` 区分。更新时遇到仍加载的旧二进制，稳定入口会在后续启动时尝试回收。
- Linux 使用 `.update-pending/`、`last-update-launch.json` 和安装器生成的 `update-request.json`。Linux 的 `--checkupgrade` 仍启动已安装的 Python 更新器。Linux 可按需使用已有的 systemd 备用调度。
- 已有 Windows `launch.ps1` 注册的用户先按 Windows 步骤运行一次已验证的新版本 `cdx.exe --install`，再改用回执里的稳定入口。已有 Linux `current/cdx` 注册的用户改用 `launch.sh`。最后通过新客户端连接做回读。

## 同类工具的更新方式

以下对照在 2026-11-07 查阅官方文档：

| 工具 / 安装方式 | 检测和更新方式 | 对 Cordonix 的参考价值 |
| --- | --- | --- |
| [Claude Code 原生安装](https://code.claude.com/docs/en/setup#auto-updates) | 启动及运行期间检查，后台下载和安装，下次启动生效；包管理器安装有独立规则 | 自动检测、自动安装和当前会话采用新版本应分别处理 |
| [VS Code Windows User Setup](https://code.visualstudio.com/docs/setup/windows#updates) | 支持后台更新，按提示安装；系统安装需要提权，ZIP 安装需手动更新 | 使用用户目录和稳定入口；明确安装渠道影响更新能力 |
| [uv 独立安装](https://docs.astral.sh/uv/getting-started/installation/#upgrading-uv) | 提供 `uv self update`；其他渠道交给包管理器 | 有自更新命令仍需自动触发，不能把命令存在当作自动更新 |
| [WinGet / Homebrew 等包管理器](https://code.claude.com/docs/en/setup#auto-updates) | 由包管理器执行升级；Claude Code 对 WinGet/Homebrew 另提供显式开启后台升级的选项 | 发布包到目录或包仓库本身不会自动更新现有用户 |

Cordonix 复用现有安装器、版本目录和校验流程，默认每日首次启动开启独立后台更新实例；当前会话保留原进程，后续启动使用验证后的入口。Windows/Linux 的打包门禁必须验证原生更新命令、能力字段及真实的有界执行，防止后续发布漏掉自动更新入口。

## 校验、切换和回滚

每个源最多一次元数据请求、一次校验文件和一次压缩包下载。Windows 原生入口的单次 curl 请求最多 24 秒，元数据最多 1 MiB，压缩包最多 256 MiB。文件名与 SHA-256 必须匹配，再检查归档路径和大小，随后运行实际 cdx --version 和 tool_info，确认 tag、平台和 runtime=C11。验证失败时继续使用原入口。Windows 的 SHA 校验失败会停止，Linux 会记录失败原因并在 auto 模式尝试另一个来源。

只有所有验证通过才切换当前版本。相同版本返回 up_to_date，远端更旧返回 older_release。切换成功后尝试删除已替换的旧版本目录。Windows 原生入口通过 `.native-retired.json` 记录等待回收的目录。需要回滚时，应在删除前保留已验证的包或用单独安装根验证目标版本。回滚期间先停用自动检查。

正在运行的 MCP 会话继续使用原来的进程；新版本在下次启动 MCP 时生效。升级不会强行终止其他会话。新建聊天可能复用现有连接，不能仅凭“新聊天”断言已加载更新；按下节验证实际连接的版本和工具。

当前 Release 工作流通过 GitHub Actions OIDC 和固定版本的 attestation action，为 Windows ZIP、Linux tar.gz 生成随附件发布的 `<archive>.sigstore.json` 构建来源证明。验证命令与适用版本见[发布签名说明](release-signing.md)。这是 Sigstore artifact provenance，不等于 Windows Authenticode 或 SmartScreen 信任；安装器当前只自动检查 SHA-256 和运行时身份，不自动验证 Sigstore bundle。不得把安装校验成功写成已完成来源证明验证。

PASS、FAIL、UNKNOWN、NOT_RUN 分开保留；下载完成、安装通过、自动任务注册成功及新客户端加载新版本是四项不同证据。

## 确认客户端发现新增工具

安装器选择已发布稳定版本；源码中新加的能力，只有连接到包含该能力的构建后才能使用。完整选择表、参数示例与验证流程见 [MCP 工具发现与选择](mcp-tool-guide.md)。

1. 记录安装回执及稳定入口。Windows 读取 `<root>/current.json`，Linux 核对 `current` 的目标。单独运行另一个 `cdx --request` 只验证那个二进制，不证明当前客户端已采用它。
2. 保存 MCP 配置，并启动新的客户端连接，或使用该客户端实际提供的 MCP 重连机制；保留其他会话及共享服务的生命周期，不结束共享 MCP 进程。
3. 调用实际连接的 `tool_info`，核对 `version`、`platform`、`runtime=C11`。开发构建可能复用版本号，因此还需查看实际 `tools/list` 和所需工具的 `inputSchema`，不能靠版本或固定工具总数推断能力。
4. 采用本次源码能力时，确认 `data_query`、`find_files`、`hash_file`、`copy_file`、`move_file`；所需旧能力另核对 `read_files`、`create_directory`、`screenshot`。工具出现在列表中，仍可能在特定平台返回 `not_supported`，例如 Linux 截图。
5. 运行[只读 smoke check](mcp-tool-guide.md#fresh-client-smoke-check)：内联 CSV 的 `data_query` 应返回 `count:2` 且 `scan_complete:true`。文件与写入能力按已授权的实际工作流另行验证，未运行的项目保留 `NOT_RUN`。

旧版 `examples/codex-config.toml` 中的固定 `enabled_tools` 列表会隐藏未列入的新工具。复用旧配置时，若无工具白名单需求，可省略 `enabled_tools`；若有需求，则在原列表中补齐所需名称，保留其他已用工具，并同时核对 `disabled_tools` 的有意排除项。修改配置后仍须建立新的连接并验证实际可见 schema。

这两个过滤字段已根据 [OpenAI 官方 Codex 配置 schema](https://github.com/openai/codex/blob/main/codex-rs/core/config.schema.json) 核对；它们属于客户端配置，不是 Cordonix 工具参数。客户端配置与可用重连方式以[官方 MCP 文档](https://developers.openai.com/codex/mcp/)及实际安装版本为准。
