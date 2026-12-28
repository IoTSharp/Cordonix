# 跨会话经验提取与 Cordonix 第一批落地

## 范围和证据边界

本轮目标是从多个项目的 Codex 会话中提取反复出现、需要实际排查或多次验证才能稳定复用的方法，并把适合程序化的脚本流程收敛到 Cordonix 的类型化能力。

本轮可读到的会话资料分成三层。

| 资料 | 观察结果 | 用途 |
| --- | ---: | --- |
| Codex 应用历史 | 39 个本地项目，159 个可读 Codex 历史会话 | 深读项目主题和 turns |
| `.codex/session_index.jsonl` | 4,231 条会话索引记录 | 全局标题和时间范围统计 |
| `.codex/sessions` rollout JSONL | 453 个近期 rollout 文件 | 交叉核对近期工具和流程模式 |

当前登录账户的 ChatGPT conversation 接口返回不可用，因此 ChatGPT 会话没有进入深读范围。部分旧 rollout 以压缩归档保存，本轮使用可读索引、应用历史和近期 rollout 进行覆盖核对，没有把无法展开的压缩原文当成已深读证据。

本轮深读的主要样本包括 Cordonix、HealthChecks、Lyrava、LaneApp、XJETC、SonnetDB、IoTSharp、IoTSharp.Publishing 和日常工作。四个并行分析方向分别覆盖协作流程、车道现场、数据库与消息系统，以及模型、硬件和音视频项目。未把单一业务字段或单台设备行为升级为通用规则。

## 反复出现的经验

### 1. 分层表达完成度

多项目和发布渠道都反复需要区分代码、测试、包、安装、运行、远程、公开渠道、真实消费者和现场验收。统一使用 `PASS`、`FAIL`、`UNKNOWN`、`NOT_RUN`、`BLOCKED`、`TIMED_OUT` 和 `NOT_RECORDED`，每个状态附带来源、时间和范围。

HTTP 200、容器 healthy、本地构建、命令退出 0、消息已接收和文件已复制都只能关闭各自的检查项。它们不能单独关闭业务或现场验收。

### 2. 现场故障先找最后正常和首次异常

LaneApp 和 XJETC 会话中稳定复用的排查顺序是确认资产身份、固定时间基准、找最后正常事件、找首次异常事件、限制前后窗口、合并日志和结构化数据，再判断故障层次。进程、磁盘文件、状态接口、配置、站级数据库和远程平台各自保留来源。

### 3. 版本必须形成矩阵

部署和排障反复遇到磁盘版本、运行进程版本、状态接口版本、遥测版本和配置版本不一致。应分别记录源代码 SHA、构建配置、产物 SHA、远端文件 SHA、运行进程身份、状态接口回读和遥测时间。文件存在不能证明进程使用了它，遥测滞后也不能代表实时现场。

### 4. 稳定关联键决定跨层结论

交易号、消息号、请求/回复号、PASSID、图片编号、队列 ID 和设备序号被用于区分“已接收”“已执行”“已落账”“已被平台消费”和“现场已通过”。缺失、重复、迟到和多匹配都需要保留。未知执行结果不能通过重放写操作来确认。

### 5. 并行工作需要保护拥有范围

多智能体会话反复要求先读分支、HEAD、上游、工作树和未跟踪路径，按文件或职责划分拥有范围，保留其他任务的修改，提交前再次核对差异和提交范围。工作树干净是观察结果，不是并行任务安全条件。

### 6. Git 交付必须有远端回读

有充分证据支持以下闭环。

1. 读工作树、分支、HEAD、上游和拥有范围
2. 运行适用验证
3. 按授权创建提交
4. 记录本地提交 SHA
5. 推送指定分支
6. 独立读取远端 ref
7. 比较本地 SHA 与远端 SHA
8. 再读工作树并生成回执

推送结果未知时先回读远端 ref，不能先重复推送。

### 7. 部署和数据库恢复要保持 fail-closed

数据库迁移、消息消费、容器升级和租约资格会话都展示了同一边界。写入完成、规则 started、规则完成、ACK 可推进、容器健康和业务健康必须分开。审计失败、远程结果未知、有效配置未切换、生产目录兼容性未知或真实消费者未运行时，应保持停止或未决状态。

### 8. 积压分析要分开新增、完成和净消化

IoTSharp 会话反复区分生产新增速度、消费完成速度、数据库写入确认、队首年龄、死信、资源指标和净消化速度。短时峰值、历史积压追赶和持续容量属于不同证据。时间窗口不足时不能给出容量结论。

## 技能沉淀

本轮新增四个全局技能入口，位置位于 `C:\Users\mysti\.codex\skills`。

| 技能 | 责任 |
| --- | --- |
| `evidence-closure` | 证据分层、状态表达、未知结果和外部写入回读 |
| `git-delivery-readback` | 并行工作保护、提交/推送闭环和远端 SHA 对账 |
| `field-evidence-timeline` | 资产身份、时间线、最后正常/首次异常、版本矩阵和稳定关联键 |
| `deployment-health-readback` | 部署前后版本、配置、镜像、服务健康、队列和真实消费者回读 |

这些技能直接调用 Cordonix 的类型化能力。没有新增 PowerShell、Python 或 shell 编排脚本来重复已有底层操作。

技能创建校验器在本机缺少 `PyYAML`，`quick_validate.py` 因 `ModuleNotFoundError: yaml` 未能执行。四个文件已通过 Cordonix 严格 UTF-8 写入，人工核对了 frontmatter、名称和描述。该校验限制仍需在具备依赖的环境中补跑。

## Cordonix 第一批实现

新增只读工具 `git_snapshot`。

### 输入

- 绝对 Git 可执行文件和工作目录
- 可选 `remote` 与 `ref`，用于 `git ls-remote` 和本地 ref 对账
- 可选 `expected_sha`
- `include_worktrees`
- 未跟踪文件模式、记录数上限、子进程超时和输出上限

### 输出

- 复用现有 `git_status` 的分支、HEAD、上游和改动路径
- 当前 HEAD
- 可选本地 ref SHA、远端 ref SHA、`sha_equal` 和 `expected_match`
- 关联 worktree 的路径、HEAD、分支、detached、locked 和 prunable 字段
- 每个检查的状态和截断信息

该工具只调用外部 Git 的字面 argv。它不提交、推送、清理、重置、检出或修改本地 ref。`worktree list --porcelain -z` 的 NUL 分隔记录按记录独立解码，未知、取消、超时、失败和输出超限保持独立状态。

## 选择暂缓的 C11 方向

以下内容已形成技能合同候选，但本轮没有塞入 Cordonix 核心。

- JSONL/CSV 时间窗口差分、速率、净消化和计数器回绕检测
- 数据库 ACK 资格、规则凭证、租约所有者和物理点审计
- 业务字段、车道状态码、车型或支付状态解释
- 发布平台的列表/详情公开状态和浏览器验证码流程

这些方向需要更稳定的输入输出合同或项目业务语义。当前可通过 `data_query`、`diagnostic_view`、`execute_program`、`ssh`、`sftp`、`http`、`hash_file`、`project_facts` 和 `failure_loop` 组合完成基础证据采集。

## 验证结果

### Windows

- `eng\\build.cmd` 通过。第一次链接遇到 `LNK1104`，有界重跑后通过。当前没有发现构建目录中的运行中 `cdx.exe`，该第一次失败保留为过程证据。
- `eng\\test.cmd` 最终通过，退出码 0。
- 新增 Git 适配器测试通过 28/28。
- 工具档案测试通过 89/89。
- MCP stdio 运行与工具 schema 检查通过 377/377。
- edit-batch pilot 和 full 检查通过，full 为 45 项。
- 重建 `build\\bin\\cdx.exe` 后，`--request` 直接验证了无 worktree、包含 worktree 和 `HEAD` 本地 SHA 三条 `git_snapshot` 路径。

### 尚未完成的独立门禁

- Linux `sh eng/test-linux.sh` 本轮未运行
- ASan/UBSan、静态分析、便携包、发布、安装替换和远端 CI 本轮未运行
- 当前已连接的 Cordonix MCP 仍是先前的 0.11.0 运行时，未重连采用新工具。fresh built CLI 和 fresh stdio schema 已通过，安装版采用仍需单独验证

## 当前工作树和交付边界

本轮没有提交、推送或发布。Cordonix 工作树在任务开始时已经存在其他会话的修改，涉及 README、CHANGELOG、HANDOFF、ROADMAP、多个 SSH/SFTP 文件、测试文件和文档。它们被保留，不能视为本轮全部改动。

本轮新增或直接改动的主要路径包括 `src/cdx-protocol/git_snapshot.c`、工具分发和档案文件、Windows/Linux 构建与测试入口、Git 适配器测试、工具档案测试、stdio/tool-surface 计数，以及上述经验文档。最终提交前应再次用 Git 逐路径区分这些改动与并行改动。
