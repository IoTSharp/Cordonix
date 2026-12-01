# 复制给 AI：安装或迁移 Cordonix 并自动更新

请安装或升级本机的 Cordonix，配置 Codex MCP，并检查每日启动更新是否生效。先阅读[安装说明](https://github.com/IoTSharp/Cordonix/blob/main/docs/install-update.md)。GitHub 不通时用 [Gitee 文档](https://gitee.com/IoTSharp/Cordonix/blob/main/docs/install-update.md)。

1. 识别系统、架构和已有安装。Windows 和 Linux 的正式资产都只支持 x64。使用既有结构化文件和程序工具执行，分开传入绝对程序路径、参数数组、工作目录、环境变量和超时。限制下载次数、时长和大小，保留可核对的回执。
2. **Windows** 从 [GitHub Release](https://github.com/IoTSharp/Cordonix/releases) 或 [Gitee Release](https://gitee.com/IoTSharp/Cordonix/releases) 下载同源 v0.7.1 或更高稳定版的 `cordonix-<version>-win-x64.zip` 和同名 `.sha256`。核对校验文件内的完整文件名和 ZIP 的 SHA-256。需要验证构建来源时，另外根据签名文档检查 Sigstore bundle。解压到独占临时目录，只执行经过校验的 `cdx.exe`，参数为 `["--install"]`。默认根目录为 `%LOCALAPPDATA%\Cordonix`，可传 `--install-root` 和绝对目录。Windows 的原生安装、启动和自动更新使用系统自带的 curl 和 tar。如果直接联网失败，为这次安装传 `--proxy http://127.0.0.1:7890`。
3. **Linux** 从官方仓库下载 `install/install.sh` 并保存到独占目录，阅读后执行 `sh <绝对脚本>`。依赖 Python 3.9+ 标准库及 GNU timeout。默认安装到 `~/.local/opt/cordonix`。脚本验证 `cordonix-<version>-linux-x64.tar.gz` 及同名校验文件。识别正式资产的完整文件名，排除平台自动生成的源码压缩包。
4. 合并现有 `mcp_servers.cordonix` 配置，保留其他服务器和用户设置。Windows 的 `command` 为回执里的 `cdx-launch.exe` 绝对路径，`args = ['--launch', '--mcp']`，`startup_timeout_sec = 60`。Linux 的 `command` 为 `<root>/launch.sh`，`args = ['--mcp']`。已有 Windows `launch.ps1` 注册应切换到新稳定入口。如旧安装曾创建 Windows 备用计划任务，按文档处理有明确归属的旧任务，再保留原有的自动更新意图。
5. 读取 `update-settings.json` 核对是否启用。保留显式关闭的设置。默认首次启动只下载校验过的更新，下一次稳定入口应用待安装包并通过 stderr 提示。查看 `last-update-check.json`、`pending-update.json` 和版本指针。已有旧会话照常结束。在新连接上调用 `tool_info`，核对版本及实际 `tools/list`。同版本无待安装包时，分别报告实际检查结果和两阶段切换的验证状态。
6. 后续日常操作优先使用 `read_files`、`find_program`、`search_text`、`git_status`、`data_query` 和 `execute_program`。使用真实的域工具处理业务脚本和长任务。迁移 SSH 时以权限、主机密钥、原始 stdin、退出码和超时行为为验收项。仅在确实调用既有 PowerShell 脚本时检查 PowerShell 7。详见[迁移指南](../docs/shell-free-workflows.md)。

```text
status: PASS | FAIL | UNKNOWN | NOT_RUN
operation: install | update | up_to_date | older_release
source: github | gitee | none
tag: vX.Y.Z | none
asset: exact filename | none
sha256: verified value | none
installed_version: value | none
stable_command: absolute command and literal argv | none
config_updated: true | false | unknown
daily_update: enabled | disabled | UNKNOWN | NOT_RUN
pending_apply_verified: true | false
new_connection_verified: true | false
notes: specific remaining evidence
```

> 按安装说明安装或迁移 Cordonix 并配置 Codex MCP。Windows 用经过校验的正式 ZIP 内的原生 cdx.exe 安装，注册原生稳定入口。Linux 用安装脚本。优先 GitHub，失败时查 Gitee 正式成果物。保留用户设置，分别报告校验、安装、每日更新与新连接回读。
