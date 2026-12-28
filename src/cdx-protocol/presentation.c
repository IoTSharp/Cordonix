#include "cdx/presentation.h"
#include "execution_templates.h"
#include <stdio.h>
#include <string.h>

static const char *text_arg(const cdx_json *json, int object, const char *key) {
    int node = cdx_json_get(json, object, key);
    return node >= 0 && json->nodes[node].type == CDX_JSON_STRING ? json->nodes[node].string : "";
}

static unsigned number_arg(const cdx_json *json, int object, const char *key, unsigned fallback) {
    int node = cdx_json_get(json, object, key);
    double value = node >= 0 ? json->nodes[node].number : -1;
    return node >= 0 && json->nodes[node].type == CDX_JSON_NUMBER && value >= 0 && value <= 1000000000 &&
        value == (double)(unsigned)value ? (unsigned)value : fallback;
}

static int first_arg(const cdx_json *json, int object, const char *key) {
    int node = cdx_json_get(json, object, key);
    return node >= 0 && json->nodes[node].type == CDX_JSON_ARRAY ? json->nodes[node].first : -1;
}

static const char *arg_text(const cdx_json *json, int node) {
    return node >= 0 && json->nodes[node].type == CDX_JSON_STRING ? json->nodes[node].string : "";
}

static int separator(char value) { return value == '/' || value == '\\'; }

static void short_text(char *output, size_t capacity, const char *text, size_t length) {
    size_t input = 0, used = 0, step;
    /* The JSON parser established UTF-8 validity; keep truncation on code point boundaries. */
    for (step = 0; step < capacity && input < length; ++step) {
        unsigned char value = (unsigned char)text[input];
        size_t width = value < 0x80 ? 1u : value < 0xe0 ? 2u : value < 0xf0 ? 3u : 4u;
        if (input + width > length || used + width + 4u > capacity) break;
        if (value < 0x20 || value == 0x7f) output[used++] = ' ';
        else { memcpy(output + used, text + input, width); used += width; }
        input += width;
    }
    if (input < length) { memcpy(output + used, "...", 3); used += 3; }
    output[used] = 0;
}

static void short_path(char *output, size_t capacity, const char *path, unsigned parts) {
    size_t end = strlen(path), begin, walked;
    unsigned found = 0;
    if ((end == 1u && separator(path[0])) || (end == 3u && path[1] == ':' && separator(path[2]))) {
        short_text(output, capacity, path, end); return;
    }
    for (walked = 0; walked < 32768u && end > 3u && separator(path[end - 1u]); ++walked) --end;
    begin = end;
    for (walked = 0; walked < 32768u && begin; ++walked) {
        if (separator(path[begin - 1u]) && ++found == parts) break;
        --begin;
    }
    short_text(output, capacity, path + begin, end - begin);
}

static const char *git_command(const cdx_json *json, int node, char *context, size_t capacity) {
    unsigned count;
    for (count = 0; node >= 0 && count < 32u; ++count) {
        const char *arg = arg_text(json, node);
        if (*arg != '-') return arg;
        if (!strcmp(arg, "-C") || !strcmp(arg, "-c") || !strcmp(arg, "--git-dir") || !strcmp(arg, "--work-tree")) {
            node = json->nodes[node].next;
            if (node < 0) return "";
            if (!strcmp(arg, "-C")) short_path(context, capacity, arg_text(json, node), 1);
        } else if (strcmp(arg, "--no-optional-locks") && strcmp(arg, "--no-pager") &&
                   strcmp(arg, "--literal-pathspecs") && strcmp(arg, "--bare")) return "";
        node = json->nodes[node].next;
    }
    return "";
}

static const char *command_action(const char *command, int dotnet) {
    static const struct { const char *command, *action; } git[] = {
        {"status", "查看仓库修改状态"}, {"diff", "查看代码差异"}, {"log", "查看提交历史"},
        {"show", "查看提交或文件内容"}, {"rev-parse", "查询仓库或提交标识"}, {"ls-remote", "查询远端引用"},
        {"ls-tree", "查看 Git 树中的文件"}, {"grep", "搜索 Git 跟踪内容"},
        {"check-ignore", "检查忽略规则"}, {"fetch", "获取远端提交"}, {"pull", "拉取并整合远端提交"},
        {"push", "推送提交到远端"}, {"add", "暂存文件改动"}, {"commit", "创建 Git 提交"}
    };
    static const struct { const char *command, *action; } dotnet_actions[] = {
        {"build", "构建 .NET 项目"}, {"test", "运行 .NET 测试"}, {"restore", "还原 .NET 依赖"},
        {"publish", "生成 .NET 发布产物"}, {"run", "运行 .NET 项目"}
    };
    size_t i;
    if (dotnet) {
        for (i = 0; i < sizeof(dotnet_actions) / sizeof(dotnet_actions[0]); ++i)
            if (!strcmp(command, dotnet_actions[i].command)) return dotnet_actions[i].action;
    } else {
        for (i = 0; i < sizeof(git) / sizeof(git[0]); ++i)
            if (!strcmp(command, git[i].command)) return git[i].action;
    }
    return "运行程序";
}

static const char *docker_action(const cdx_json *json, int first) {
    static const struct { const char *command, *action; } actions[] = {
        {"exec", "在容器内执行命令"}, {"ps", "列出容器"}, {"run", "创建并运行容器"},
        {"build", "构建镜像"}, {"inspect", "查看 Docker 对象详情"}, {"logs", "查看容器日志"},
        {"pull", "拉取镜像"}, {"push", "推送镜像"}, {"images", "列出镜像"},
        {"cp", "在容器与本机之间复制文件"}, {"stop", "停止容器"}, {"start", "启动容器"},
        {"create", "创建容器"}, {"image", "管理 Docker 镜像"}, {"buildx", "运行 Docker Buildx"},
        {"restart", "重启容器"}, {"rm", "删除容器"}, {"version", "查询 Docker 版本"}
    };
    const char *command = arg_text(json, first);
    size_t i;
    if (!strcmp(command, "compose")) {
        const char *verb = arg_text(json, json->nodes[first].next);
        if (!strcmp(verb, "ps")) return "列出 Compose 容器";
        if (!strcmp(verb, "logs")) return "查看 Compose 服务日志";
        if (!strcmp(verb, "exec")) return "在 Compose 服务内执行命令";
        if (!strcmp(verb, "up")) return "创建并启动 Compose 服务";
        if (!strcmp(verb, "down")) return "停止并移除 Compose 服务";
        return "运行 Docker Compose";
    }
    for (i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i)
        if (!strcmp(command, actions[i].command)) return actions[i].action;
    return "运行 Docker CLI";
}

static const char *github_issue_or_pr(const cdx_json *json, int node, int pr, char *target, size_t capacity) {
    const char *verb = arg_text(json, node), *repo = "", *number = "", *action;
    unsigned count;
    if (!strcmp(verb, "list")) action = pr ? "列出 PR" : "列出 Issue";
    else if (!strcmp(verb, "view")) action = pr ? "查看 PR" : "查看 Issue";
    else if (pr && !strcmp(verb, "diff")) action = "查看 PR 差异";
    else if (pr && !strcmp(verb, "checks")) action = "查看 PR 检查结果";
    else if (!strcmp(verb, "comment")) action = pr ? "发布 PR 评论" : "发布 Issue 评论";
    else if (!strcmp(verb, "create")) action = pr ? "创建 PR" : "创建 Issue";
    else if (pr && !strcmp(verb, "merge")) action = "合并 PR";
    else return pr ? "执行 GitHub PR 操作" : "执行 GitHub Issue 操作";
    for (count = 0; node >= 0 && count < 64u; ++count) {
        const char *arg;
        size_t digits;
        node = json->nodes[node].next;
        if (node < 0) break;
        arg = arg_text(json, node);
        if (!strcmp(arg, "-R") || !strcmp(arg, "--repo")) {
            node = json->nodes[node].next;
            repo = arg_text(json, node);
        } else if (!strncmp(arg, "--repo=", 7)) repo = arg + 7;
        else if (!strcmp(arg, "-b") || !strcmp(arg, "--body") || !strcmp(arg, "-F") || !strcmp(arg, "--body-file"))
            node = json->nodes[node].next;
        else if (!strcmp(verb, "comment") && (!strcmp(arg, "--edit-last") || !strcmp(arg, "--delete-last")))
            action = pr ? "修改已有 PR 评论" : "修改已有 Issue 评论";
        else if (count == 0u && strcmp(verb, "list") && strcmp(verb, "create")) {
            digits = strspn(arg, "0123456789");
            if (digits && digits <= 20u && !arg[digits]) number = arg;
        }
    }
    if (!github_repo(repo, strlen(repo))) repo = "";
    (void)snprintf(target, capacity, "%s%s%s%s", repo, *repo && *number ? " " : "", *number ? "#" : "", number);
    return action;
}

static const char *github_api(const cdx_json *json, int node, char *target, size_t capacity) {
    const char *endpoint = arg_text(json, node), *method = NULL;
    const char *owner, *slash, *resource, *number = "";
    size_t repo_length, resource_length, digits = 0;
    unsigned count;
    int fields = 0, known_flags = 1;
    if (!strcmp(endpoint, "graphql")) return "调用 GitHub GraphQL API";
    if (!strncmp(endpoint, "repos/", 6)) {
        owner = endpoint + 6;
        slash = strchr(owner, '/');
        if (slash) {
            resource = slash + 1 + strcspn(slash + 1, "/?#");
            repo_length = (size_t)(resource - owner);
            if (github_repo(owner, repo_length)) {
                if (*resource == '/') {
                    ++resource;
                    resource_length = strspn(resource, "abcdefghijklmnopqrstuvwxyz-");
                    if (resource_length > 24u || !strchr("/?#", resource[resource_length])) resource_length = 0;
                    if (resource[resource_length] == '/' &&
                        ((resource_length == 5u && !memcmp(resource, "pulls", 5u)) ||
                         (resource_length == 6u && !memcmp(resource, "issues", 6u)))) {
                        number = resource + resource_length + 1u;
                        digits = strspn(number, "0123456789");
                        if (digits > 20u || !strchr("/?#", number[digits])) digits = 0;
                    }
                } else resource_length = 0;
                (void)snprintf(target, capacity, "%.*s%s%.*s%s%.*s", (int)repo_length, owner,
                    resource_length ? " · " : "", (int)resource_length, resource,
                    digits ? " #" : "", (int)digits, number);
            }
        }
    }
    for (count = 0; node >= 0 && count < 64u; ++count) {
        const char *arg;
        node = json->nodes[node].next;
        if (node < 0) break;
        arg = arg_text(json, node);
        if (!strcmp(arg, "-X") || !strcmp(arg, "--method")) {
            node = json->nodes[node].next;
            method = arg_text(json, node);
        } else if (!strncmp(arg, "--method=", 9)) method = arg + 9;
        else if (!strcmp(arg, "-f") || !strcmp(arg, "-F") || !strcmp(arg, "--raw-field") || !strcmp(arg, "--field") || !strcmp(arg, "--input")) {
            fields = 1;
            node = json->nodes[node].next;
        } else if (!strncmp(arg, "--field=", 8) || !strncmp(arg, "--raw-field=", 12) || !strncmp(arg, "--input=", 8)) fields = 1;
        else if (!strcmp(arg, "--jq") || !strcmp(arg, "-q") || !strcmp(arg, "-H") || !strcmp(arg, "--header") ||
                 !strcmp(arg, "--hostname") || !strcmp(arg, "--cache") || !strcmp(arg, "--template")) node = json->nodes[node].next;
        else if (strcmp(arg, "--paginate") && strcmp(arg, "--slurp") && strcmp(arg, "--silent") && strcmp(arg, "--include")) known_flags = 0;
    }
    if (!known_flags || count == 64u || !*endpoint || *endpoint == '-') return "调用 GitHub REST API";
    if (!method) method = fields ? "POST" : "GET";
    if (method && !strcmp(method, "GET")) return "查询 GitHub REST API（GET）";
    if (method && !strcmp(method, "HEAD")) return "查询 GitHub REST API（HEAD）";
    if (method && !strcmp(method, "POST")) return "调用 GitHub REST API（POST）";
    if (method && !strcmp(method, "PUT")) return "调用 GitHub REST API（PUT）";
    if (method && !strcmp(method, "PATCH")) return "调用 GitHub REST API（PATCH）";
    if (method && !strcmp(method, "DELETE")) return "调用 GitHub REST API（DELETE）";
    return "调用 GitHub REST API";
}

static const char *template_summary(const cdx_json *json, int object, char *target, size_t capacity) {
    const cdx_execution_template *spec = execution_template(text_arg(json, object, "kind"));
    const char *value;
    if (!spec) return "检查执行模板";
    switch (spec->id) {
    case GIT_DIFF:
    case GIT_LOG: {
        int node = first_arg(json, object, "files");
        char path[96], suffix[32] = "";
        unsigned count;
        short_path(path, sizeof(path), arg_text(json, node), 2);
        for (count = 0; node >= 0 && count < 32u; ++count) node = json->nodes[node].next;
        if (count > 1u) (void)snprintf(suffix, sizeof(suffix), " 等 %u%s 项", count, node >= 0 ? "+" : "");
        if (spec->id == GIT_DIFF) {
            int staged = cdx_json_get(json, object, "staged");
            (void)snprintf(target, capacity, "%s%s", path, suffix);
            if (staged >= 0 && json->nodes[staged].type == CDX_JSON_BOOL && json->nodes[staged].boolean)
                return "查看已暂存差异";
        } else (void)snprintf(target, capacity, "%s%s%s最近 %u 条", path, suffix, *path ? " · " : "",
                              number_arg(json, object, "limit", 10));
        break;
    }
    case DOTNET_BUILD:
    case DOTNET_TEST:
        short_path(target, capacity, text_arg(json, object, "project"), 2);
        break;
    case DOCKER_LOGS: {
        char name[96];
        value = text_arg(json, object, "container");
        short_text(name, sizeof(name), value, strlen(value));
        (void)snprintf(target, capacity, "%s%s末尾 %u 行", name, *name ? " · " : "",
                       number_arg(json, object, "tail", 100));
        break;
    }
    case GH_PR_VIEW:
    case GH_ISSUE_VIEW:
        value = text_arg(json, object, "repo");
        if (github_repo(value, strlen(value))) {
            unsigned number = number_arg(json, object, "number", 0);
            if (number) (void)snprintf(target, capacity, "%s #%u", value, number);
        }
        break;
    case DOCKER_PS: break;
    }
    return spec->action;
}

static void program_summary(const cdx_json *json, int arguments, char *summary) {
    char program[72], context[96], target[160] = "", purpose[96];
    int first = first_arg(json, arguments, "args"), node = first;
    int object = cdx_json_get(json, arguments, "template");
    const char *arg = arg_text(json, first), *action = "运行程序";
    const char *reason = text_arg(json, arguments, "purpose");
    unsigned count;
    if (cdx_json_get(json, arguments, "steps") >= 0) {
        char order[400] = "";
        node = first_arg(json, arguments, "steps");
        for (count = 0; node >= 0 && count < 8u; ++count, node = json->nodes[node].next) {
            char name[44];
            size_t used = strlen(order);
            short_path(name, sizeof(name), text_arg(json, node, "program"), 1);
            (void)snprintf(order + used, sizeof(order) - used, "%s%s", count ? " → " : "", *name ? name : "未指定程序");
        }
        if (!count || node >= 0)
            (void)snprintf(summary, CDX_CALL_SUMMARY_BYTES, "顺序执行需要 1 至 8 步");
        else
            (void)snprintf(summary, CDX_CALL_SUMMARY_BYTES, "顺序执行 %u 步 · %s", count, order);
        return;
    }
    short_path(program, sizeof(program), text_arg(json, arguments, "program"), 1);
    short_path(context, sizeof(context), text_arg(json, arguments, "cwd"), 1);
    if (object >= 0) action = template_summary(json, object, target, sizeof(target));
    else if (!strcmp(arg, "--version")) action = "查询程序版本";
    else if (!strcmp(arg, "--help") || !strcmp(arg, "-h") || !strcmp(arg, "/?")) action = "查看程序帮助";
    else if (named(program, "git")) action = command_action(git_command(json, first, context, sizeof(context)), 0);
    else if (named(program, "dotnet")) action = command_action(arg, 1);
    else if (named(program, "docker")) action = docker_action(json, first);
    else if (named(program, "gh")) {
        node = first >= 0 ? json->nodes[first].next : -1;
        if (!strcmp(arg, "issue") || !strcmp(arg, "pr"))
            action = github_issue_or_pr(json, node, !strcmp(arg, "pr"), target, sizeof(target));
        else if (!strcmp(arg, "api")) action = github_api(json, node, target, sizeof(target));
        else action = "运行 GitHub CLI";
    } else if (named(program, "curl")) action = "执行 HTTP 请求";
    else if (named(program, "where")) {
        char second[72] = "";
        action = "查找程序路径";
        if (!strncmp(arg, "$PATH:", 6)) arg += 6;
        short_text(target, 72, arg, strlen(arg));
        if (first >= 0 && json->nodes[first].next >= 0) {
            arg = arg_text(json, json->nodes[first].next);
            if (!strncmp(arg, "$PATH:", 6)) arg += 6;
            short_text(second, sizeof(second), arg, strlen(arg));
            (void)snprintf(target + strlen(target), sizeof(target) - strlen(target), "、%s", second);
        }
    } else if (named(program, "rg")) action = !strcmp(arg, "--files") ? "列出文件路径" : "搜索文件文本";
    else if (named(program, "cl") || named(program, "gcc") || named(program, "clang") || named(program, "cc")) action = "编译 C/C++ 源码";
    else if (named(program, "cmake")) action = !strcmp(arg, "--build") ? "构建 CMake 项目" : "运行 CMake";
    else if (named(program, "pwsh")) {
        action = "运行 PowerShell 脚本";
        for (count = 0; node >= 0 && count < 32u; ++count, node = json->nodes[node].next) {
            if (!strcmp(arg_text(json, node), "-File") || !strcmp(arg_text(json, node), "-file")) {
                short_path(target, sizeof(target), arg_text(json, json->nodes[node].next), 2); break;
            }
        }
    } else if (named(program, "node") || named(program, "python") || named(program, "python3")) {
        action = "运行脚本或模块";
        if (*arg && *arg != '-') short_path(target, sizeof(target), arg, 2);
        else if (!strcmp(arg, "-m")) short_path(target, sizeof(target), arg_text(json, first >= 0 ? json->nodes[first].next : -1), 1);
    }
    short_text(purpose, sizeof(purpose), reason, strlen(reason));
    (void)snprintf(summary, CDX_CALL_SUMMARY_BYTES, "%s：%s%s%s%s%s%s%s", *program ? program : "未指定程序", action,
        *target ? " · " : "", target, *context ? " · " : "", context, *purpose ? " · 用途：" : "", purpose);
}

static const char *request_action(const char *operation, const cdx_json *json, int arguments) {
    static const struct { const char *tool, *verb, *label; } actions[] = {
        {"network", "connect", "检查网络连接"}, {"network", "exchange", "交换网络数据"},
        {"network", "publish", "发布 MQTT 消息"}, {"network", NULL, "执行网络操作"},
        {"serial", "list", "列出串口"}, {"serial", "diagnose", "诊断串口"},
        {"serial", "exchange", "交换串口数据"}, {"serial", NULL, "执行串口操作"},
        {"sftp", "stat", "查询 SFTP 文件元数据"}, {"sftp", "read", "读取 SFTP 文件"},
        {"sftp", "write", "写入 SFTP 文件"}, {"sftp", "upload", "上传并校验 SFTP 文件或目录"},
        {"sftp", "download", "下载并校验 SFTP 文件或目录"}, {"sftp", "compare", "比对本地与 SFTP 文件或目录"},
        {"sftp", NULL, "执行 SFTP 操作"},
        {"project_facts", "upsert", "更新项目事实"}, {"project_facts", "revoke", "撤销项目事实"},
        {"project_facts", "render", "查看项目事实"}, {"project_facts", "fingerprint", "生成失败指纹"},
        {"project_facts", "reset", "重置项目事实"}, {"project_facts", NULL, "管理项目事实"},
        {"phone", NULL, "操作蓝牙手机"}, {"failure_loop", NULL, "检查重复失败"},
        {"current_time", NULL, "查询当前时间"}
    };
    int node = cdx_json_get(json, arguments, "action");
    const char *verb = arg_text(json, node);
    size_t i;
    if (node < 0) {
        if (!strcmp(operation, "network")) verb = "connect";
        else if (!strcmp(operation, "serial")) verb = "list";
        else if (!strcmp(operation, "sftp")) verb = "stat";
    }
    for (i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i)
        if (!strcmp(operation, actions[i].tool) && (!actions[i].verb || !strcmp(verb, actions[i].verb)))
            return actions[i].label;
    return NULL;
}

void cdx_summarize_call(const char *operation, const cdx_json *json, int arguments,
                        char summary[CDX_CALL_SUMMARY_BYTES]) {
    char target[192], range[96] = "", fallback[80];
    const char *action;
    unsigned first, count;
    if (!strcmp(operation, "execute_program")) { program_summary(json, arguments, summary); return; }
    action = request_action(operation, json, arguments);
    if (action) { (void)snprintf(summary, CDX_CALL_SUMMARY_BYTES, "%s", action); return; }
    short_text(fallback, sizeof(fallback), operation, strlen(operation)); action = fallback;
    short_path(target, sizeof(target), text_arg(json, arguments, "path"), 2);
    if (!strcmp(operation, "read_file") || !strcmp(operation, "workspace_read")) {
        int raw = cdx_json_get(json, arguments, "raw");
        action = !strcmp(operation, "read_file") ? "读取文件" : "读取内存文档";
        first = number_arg(json, arguments, "start_line", 1);
        count = number_arg(json, arguments, "line_count", 200);
        if (raw >= 0 && json->nodes[raw].type == CDX_JSON_BOOL && json->nodes[raw].boolean) (void)snprintf(range, sizeof(range), " · 全文");
        else if (cdx_json_get(json, arguments, "tail_lines") >= 0) (void)snprintf(range, sizeof(range), " · 末尾 %u 行", number_arg(json, arguments, "tail_lines", 0));
        else if (!strcmp(operation, "workspace_read") && raw < 0 && cdx_json_get(json, arguments, "max_bytes") < 0 &&
                 cdx_json_get(json, arguments, "start_line") < 0 && cdx_json_get(json, arguments, "line_count") < 0)
            (void)snprintf(range, sizeof(range), " · UTF-8 字节 %u 起，最多 %u 字节", number_arg(json, arguments, "offset", 0), number_arg(json, arguments, "limit", 32768));
        else (void)snprintf(range, sizeof(range), " · 第 %u～%u 行", first, first + (count ? count - 1u : 0u));
    } else if (!strcmp(operation, "read_metadata")) {
        action = "读取文件元数据";
    } else if (!strcmp(operation, "batch_read")) {
        int node = first_arg(json, arguments, "operations");
        for (count = 0; node >= 0 && count < 16u; ++count) node = json->nodes[node].next;
        target[0] = 0;
        (void)snprintf(fallback, sizeof(fallback), "组合只读查询 %u%s 项", count, node >= 0 ? "+" : "");
    } else if (!strcmp(operation, "read_files")) {
        int file = first_arg(json, arguments, "files"), node = file;
        for (count = 0; node >= 0 && count < 32u; ++count) node = json->nodes[node].next;
        short_path(target, sizeof(target), text_arg(json, file, "path"), 2);
        (void)snprintf(fallback, sizeof(fallback), "批量读取 %u%s 项", count, node >= 0 ? "+" : "");
    } else if (!strcmp(operation, "http")) {
        const char *method = cdx_json_get(json, arguments, "method") < 0 ? "GET" : text_arg(json, arguments, "method");
        action = "发送 HTTP 请求";
        target[0] = 0;
        if (!strcmp(method, "GET") || !strcmp(method, "HEAD") || !strcmp(method, "POST") ||
            !strcmp(method, "PUT") || !strcmp(method, "PATCH") || !strcmp(method, "DELETE") || !strcmp(method, "OPTIONS"))
            (void)snprintf(target, sizeof(target), "%s", method);
    } else if (!strcmp(operation, "diagnostic_view")) {
        const char *stream = text_arg(json, arguments, "stream");
        int captured = cdx_json_get(json, arguments, "capture_log_path") >= 0;
        action = captured ? "解析执行日志" : "解析搜索与构建诊断";
        target[0] = 0;
        if (captured && (!strcmp(stream, "stdout") || !strcmp(stream, "stderr")))
            (void)snprintf(target, sizeof(target), "%s", stream);
    } else if (!strcmp(operation, "list_directory")) action = "列出目录";
    else if (!strcmp(operation, "resolve_path")) action = "确认路径是否存在";
    else if (!strcmp(operation, "stat")) action = "查询文件元数据";
    else if (!strcmp(operation, "find_program")) {
        const char *name = text_arg(json, arguments, "name");
        action = "发现可执行程序";
        short_text(target, sizeof(target), name, strlen(name));
    }
    else if (!strcmp(operation, "git_status")) { action = "查看 Git 仓库状态"; short_path(target, sizeof(target), text_arg(json, arguments, "cwd"), 1); }
    else if (!strcmp(operation, "git_snapshot")) { action = "读取 Git 仓库快照"; short_path(target, sizeof(target), text_arg(json, arguments, "cwd"), 1); }
    else if (!strcmp(operation, "search_text")) {
        char pattern[64];
        const char *value = arg_text(json, first_arg(json, arguments, "patterns"));
        action = "搜索文件文本"; short_path(target, sizeof(target), arg_text(json, first_arg(json, arguments, "roots")), 2);
        short_text(pattern, sizeof(pattern), value, strlen(value));
        if (*pattern) (void)snprintf(range, sizeof(range), " · %s", pattern);
    }
    else if (!strcmp(operation, "create_file")) action = "创建新文件";
    else if (!strcmp(operation, "create_directory")) action = "创建目录";
    else if (!strcmp(operation, "workspace_open")) action = "打开文件到内存";
    else if (!strcmp(operation, "workspace_edit")) action = "编辑内存文档";
    else if (!strcmp(operation, "workspace_commit")) action = "提交内存文档到磁盘";
    else if (!strcmp(operation, "workspace_close")) action = "关闭内存文档";
    else if (!strcmp(operation, "workspace_status")) action = "查看内存文档状态";
    else if (!strcmp(operation, "workspace_search")) action = "搜索内存文档";
    else if (!strcmp(operation, "workspace_convert_encoding")) action = "转换内存文档编码";
    else if (!strcmp(operation, "verify_encoding")) action = "验证文件编码";
    else if (!strcmp(operation, "query_processes")) action = "查询 Windows 进程";
    else if (!strcmp(operation, "screenshot")) action = "截取窗口或屏幕";
    else if (!strcmp(operation, "vnc_screenshot")) action = "截取 VNC 远程屏幕";
    else if (!strcmp(operation, "data_query")) action = "查询结构化数据";
    else if (!strcmp(operation, "find_files")) { action = "查找文件"; short_path(target, sizeof(target), arg_text(json, first_arg(json, arguments, "roots")), 2); }
    else if (!strcmp(operation, "hash_file")) action = "计算文件 SHA-256";
    else if (!strcmp(operation, "copy_file") || !strcmp(operation, "move_file")) {
        action = !strcmp(operation, "copy_file") ? "复制文件" : "移动文件";
        short_path(target, sizeof(target), text_arg(json, arguments, "source"), 2);
    }
    else if (!strcmp(operation, "tool_info")) action = "查看 Cordonix 版本和会话状态";
    else if (!strcmp(operation, "ssh")) action = "远程 SSH 操作";
    if (!strcmp(operation, "workspace_edit") || !strcmp(operation, "workspace_convert_encoding")) {
        int dry_run = cdx_json_get(json, arguments, "dry_run");
        if (dry_run < 0 || (json->nodes[dry_run].type == CDX_JSON_BOOL && json->nodes[dry_run].boolean))
            (void)snprintf(range, sizeof(range), "（预览）");
    }
    if (!*target && cdx_json_get(json, arguments, "document_id") >= 0)
        (void)snprintf(target, sizeof(target), "#%u", number_arg(json, arguments, "document_id", 0));
    (void)snprintf(summary, CDX_CALL_SUMMARY_BYTES, "%s%s%s%s", action, *target ? " · " : "", target, range);
}

int cdx_summary_progress(const cdx_json *json, int params, const char *summary, cdx_json_output *output) {
    int token = cdx_json_get(json, cdx_json_get(json, params, "_meta"), "progressToken");
    if (token < 0 || (json->nodes[token].type != CDX_JSON_STRING && json->nodes[token].type != CDX_JSON_NUMBER)) return 0;
    cdx_json_raw(output, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/progress\",\"params\":{\"progressToken\":");
    if (json->nodes[token].type == CDX_JSON_STRING) cdx_json_quote(output, json->nodes[token].string, strlen(json->nodes[token].string));
    else cdx_json_rawn(output, json->nodes[token].number_text, json->nodes[token].number_length);
    cdx_json_raw(output, ",\"progress\":0,\"message\":"); cdx_json_quote(output, summary, strlen(summary)); cdx_json_raw(output, "}}");
    return 1;
}

void cdx_summary_metadata(const char *summary, cdx_json_output *output) {
    cdx_json_raw(output, ",\"_meta\":{\"" CDX_CALL_SUMMARY_META "\":");
    cdx_json_quote(output, summary, strlen(summary)); cdx_json_raw(output, "}");
}

void cdx_quote_tool_result(cdx_json_output *output, const cdx_json_output *data) {
    static const char limited[] = "{\"status\":\"output_limit\"}";
    const char *body = data->failed || !data->data ? limited : data->data;
    size_t length = body == limited ? sizeof(limited) - 1u : data->size;
    cdx_json_quote(output, body, length);
}
