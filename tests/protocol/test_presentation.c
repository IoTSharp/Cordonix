#include "cdx/presentation.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static unsigned passed, total;
static void check(const char *name, int valid) {
    ++total; if (valid) ++passed;
    (void)printf("%s: %s\n", name, valid ? "PASS" : "FAIL");
}

int main(int argc, char **argv) {
    static const struct { const char *operation, *arguments, *expected; } cases[] = {
        {"execute_program", "{\"program\":\"C:/Git/git.exe\",\"args\":[\"--no-optional-locks\",\"status\"],\"cwd\":\"D:/GitHub/Cordonix\"}", "git.exe：查看仓库修改状态 · Cordonix"},
        {"execute_program", "{\"steps\":[{\"program\":\"C:/Git/git.exe\",\"cwd\":\"D:/src\",\"template\":{\"kind\":\"git_log\"}},{\"program\":\"D:/工具/检查.exe\",\"cwd\":\"D:/src\",\"args\":[\"secret\"],\"env\":{\"TOKEN\":\"hidden\"}}]}", "顺序执行 2 步 · git.exe → 检查.exe"},
        {"execute_program", "{\"steps\":[{\"program\":\"/bin/git\",\"cwd\":\"/tmp\",\"args\":[\"status\"]}]}", "顺序执行 1 步 · git"},
        {"execute_program", "{\"steps\":[]}", "顺序执行需要 1 至 8 步"},
        {"execute_program", "{\"program\":\"/usr/bin/git\",\"args\":[\"-C\",\"/src/other\",\"diff\"],\"cwd\":\"/src/Cordonix\"}", "git：查看代码差异 · other"},
        {"execute_program", "{\"program\":\"/usr/bin/git\",\"args\":[\"push\"],\"cwd\":\"/src/Cordonix\"}", "git：推送提交到远端 · Cordonix"},
        {"execute_program", "{\"program\":\"/usr/bin/git\",\"args\":[\"config\",\"alias.push\",\"status\"]}", "git：运行程序"},
        {"execute_program", "{\"program\":\"/bin/git\",\"args\":[\"-c\",\"alias.status=push\",\"status\"]}", "git：查看仓库修改状态"},
        {"execute_program", "{\"program\":\"C:/Windows/where.exe\",\"args\":[\"$PATH:git.exe\",\"$PATH:rg.exe\"]}", "where.exe：查找程序路径 · git.exe、rg.exe"},
        {"execute_program", "{\"program\":\"/bin/rg\",\"args\":[\"--files\"]}", "rg：列出文件路径"},
        {"execute_program", "{\"program\":\"/bin/rg\",\"args\":[\"-n\",\"hello\"]}", "rg：搜索文件文本"},
        {"execute_program", "{\"program\":\"/bin/git\",\"args\":[\"--version\"]}", "git：查询程序版本"},
        {"execute_program", "{\"program\":\"/bin/dotnet\",\"args\":[\"test\"]}", "dotnet：运行 .NET 测试"},
        {"execute_program", "{\"program\":\"/bin/git\",\"template\":{\"kind\":\"git_diff\",\"staged\":true,\"files\":[\"src/a,b.c\"]}}", "git：查看已暂存差异 · src/a,b.c"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"template\":{\"kind\":\"docker_logs\",\"container\":\"web\"}}", "docker：查看容器日志 · web · 末尾 100 行"},
        {"execute_program", "{\"program\":\"/bin/git\",\"template\":{\"kind\":\"git_diff\",\"files\":[\"a.cs\",\"b.cs\",\"c.cs\"]}}", "git：查看代码差异 · a.cs 等 3 项"},
        {"execute_program", "{\"program\":\"/bin/git\",\"template\":{\"kind\":\"git_log\",\"limit\":3,\"files\":[\"a.cs\",\"b.cs\"]}}", "git：查看提交历史 · a.cs 等 2 项 · 最近 3 条"},
        {"execute_program", "{\"program\":\"/bin/git\",\"template\":{\"kind\":\"git_log\"}}", "git：查看提交历史 · 最近 10 条"},
        {"execute_program", "{\"program\":\"/bin/gh\",\"template\":{\"kind\":\"gh_pr_view\",\"repo\":\"org/repo\",\"number\":17}}", "gh：查看 PR · org/repo #17"},
        {"execute_program", "{\"program\":\"C:/Docker/docker.exe\",\"args\":[\"exec\",\"-e\",\"TOKEN=hidden\",\"builder\",\"private command\"],\"cwd\":\"D:/XJETC/laneapp\",\"purpose\":\"核对容器进程\"}", "docker.exe：在容器内执行命令 · laneapp · 用途：核对容器进程"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"ps\",\"--filter\",\"name=hidden\"]}", "docker：列出容器"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"cp\",\"app:/private/a\",\"/hidden\"]}", "docker：在容器与本机之间复制文件"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"rm\",\"-f\",\"private-container\"]}", "docker：删除容器"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"start\",\"private-container\"]}", "docker：启动容器"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"create\",\"private-image\"]}", "docker：创建容器"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"image\",\"inspect\",\"private-image\"]}", "docker：管理 Docker 镜像"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"buildx\",\"build\",\"--secret\",\"hidden\"]}", "docker：运行 Docker Buildx"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"run\",\"--env\",\"KEY=value\",\"hidden\"]}", "docker：创建并运行容器"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"build\",\"--secret\",\"hidden\"]}", "docker：构建镜像"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"inspect\",\"private-container\"]}", "docker：查看 Docker 对象详情"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"logs\",\"private-container\"]}", "docker：查看容器日志"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"compose\",\"up\",\"-d\"]}", "docker：创建并启动 Compose 服务"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"compose\",\"-f\",\"logs\",\"up\"]}", "docker：运行 Docker Compose"},
        {"execute_program", "{\"program\":\"/bin/docker\",\"args\":[\"--context\",\"ps\",\"rm\"]}", "docker：运行 Docker CLI"},
        {"execute_program", "{\"program\":\"C:/VS/cl.exe\",\"args\":[\"/std:c11\",\"main.c\"]}", "cl.exe：编译 C/C++ 源码"},
        {"execute_program", "{\"program\":\"C:/PS/pwsh.exe\",\"args\":[\"-NoProfile\",\"-File\",\"D:/project/eng/test.ps1\"]}", "pwsh.exe：运行 PowerShell 脚本 · eng/test.ps1"},
        {"execute_program", "{\"program\":\"/bin/python3\",\"args\":[\"-m\",\"pytest\"]}", "python3：运行脚本或模块 · pytest"},
        {"execute_program", "{\"program\":\"/bin/custom\",\"args\":[\"secret-value\"],\"stdin\":\"hidden\",\"env\":{\"TOKEN\":\"hidden\"}}", "custom：运行程序"},
        {"execute_program", "{\"program\":\"/bin/custom\",\"args\":[\"secret-value\"],\"purpose\":\"检查测试数据\\n并比对记录\"}", "custom：运行程序 · 用途：检查测试数据 并比对记录"},
        {"execute_program", "{\"program\":\"C:/GitHub CLI/gh.exe\",\"args\":[\"issue\",\"comment\",\"2101\",\"-R\",\"Xabaril/AspNetCore.Diagnostics.HealthChecks\",\"--body\",\"private comment body\"],\"cwd\":\"D:/GitHub/HealthChecks\"}", "gh.exe：发布 Issue 评论 · Xabaril/AspNetCore.Diagnostics.HealthChecks #2101 · HealthChecks"},
        {"execute_program", "{\"program\":\"/bin/gh\",\"args\":[\"pr\",\"comment\",\"2467\",\"--repo=org/project\",\"--edit-last\",\"--body\",\"-R\"]}", "gh：修改已有 PR 评论 · org/project #2467"},
        {"execute_program", "{\"program\":\"/bin/gh\",\"args\":[\"pr\",\"checks\",\"12\",\"-R\",\"org/project\"]}", "gh：查看 PR 检查结果 · org/project #12"},
        {"execute_program", "{\"program\":\"/bin/gh\",\"args\":[\"api\",\"repos/org/project/pulls/2471/files?secret=value\",\"--paginate\",\"--jq\",\"ignored filter\"]}", "gh：查询 GitHub REST API（GET） · org/project · pulls #2471"},
        {"execute_program", "{\"program\":\"/bin/gh\",\"args\":[\"api\",\"repos/org/project/issues\",\"-f\",\"body=hidden\"]}", "gh：调用 GitHub REST API（POST） · org/project · issues"},
        {"execute_program", "{\"program\":\"/bin/gh\",\"args\":[\"api\",\"repos/org/project/issues\",\"-f\",\"body=hidden\",\"--method=GET\"]}", "gh：查询 GitHub REST API（GET） · org/project · issues"},
        {"execute_program", "{\"program\":\"/bin/gh\",\"args\":[\"api\",\"graphql\",\"-f\",\"query=hidden\"],\"purpose\":\"读取上游讨论\"}", "gh：调用 GitHub GraphQL API · 用途：读取上游讨论"},
        {"execute_program", "{\"program\":\"/bin/curl\",\"args\":[\"https://example.com/?token=hidden\"]}", "curl：执行 HTTP 请求"},
        {"read_file", "{\"path\":\"D:/TOLNSD/Services/DingTalkOptions.cs\",\"start_line\":61,\"line_count\":30}", "读取文件 · Services/DingTalkOptions.cs · 第 61～90 行"},
        {"read_file", "{\"path\":\"/src/中文.cs\",\"raw\":true}", "读取文件 · src/中文.cs · 全文"},
        {"read_file", "{\"path\":\"/src/a.cs\",\"tail_lines\":55}", "读取文件 · src/a.cs · 末尾 55 行"},
        {"read_files", "{\"files\":[{\"name\":\"label\",\"path\":\"/work/src/a.c\"},{\"path\":\"/work/test.c\"}]}", "批量读取 2 项 · src/a.c"},
        {"read_files", "{\"files\":[{\"path\":\"D:/项目/说明.md\"}]}", "批量读取 1 项 · 项目/说明.md"},
        {"read_files", "{\"files\":false}", "批量读取 0 项"},
        {"find_program", "{\"name\":\"git.exe\",\"path\":\"D:/private/a;D:/private/b\"}", "发现可执行程序 · git.exe"},
        {"current_time", "{}", "查询当前时间"},
        {"http", "{\"url\":\"https://host/?token=hidden\"}", "发送 HTTP 请求 · GET"},
        {"http", "{\"method\":\"PATCH\",\"url\":\"https://host\",\"body\":\"private body\"}", "发送 HTTP 请求 · PATCH"},
        {"http", "{\"method\":\"GET\\nprivate value\"}", "发送 HTTP 请求"},
        {"network", "{\"host\":\"hidden\",\"port\":80}", "检查网络连接"},
        {"network", "{\"action\":\"publish\",\"topic\":\"hidden\",\"payload_hex\":\"1122\"}", "发布 MQTT 消息"},
        {"sftp", "{\"path\":\"/private/hidden\"}", "查询 SFTP 文件元数据"},
        {"sftp", "{\"action\":\"write\",\"path\":\"/private/hidden\",\"data_hex\":\"abcd\"}", "写入 SFTP 文件"},
        {"sftp", "{\"action\":\"upload\",\"local_path\":\"C:/hidden\",\"path\":\"/private\"}", "上传并校验 SFTP 文件或目录"},
        {"sftp", "{\"action\":\"download\",\"local_path\":\"C:/hidden\",\"path\":\"/private\"}", "下载并校验 SFTP 文件或目录"},
        {"sftp", "{\"action\":\"compare\",\"local_path\":\"C:/hidden\",\"path\":\"/private\"}", "比对本地与 SFTP 文件或目录"},
        {"serial", "{}", "列出串口"},
        {"serial", "{\"action\":\"exchange\",\"tx_hex\":\"abcd\"}", "交换串口数据"},
        {"phone", "{\"action\":\"sms_send\",\"body\":\"private body\",\"recipient\":\"hidden\"}", "操作蓝牙手机"},
        {"project_facts", "{\"action\":\"fingerprint\",\"raw\":\"private data\"}", "生成失败指纹"},
        {"failure_loop", "{\"evidence\":\"private data\"}", "检查重复失败"},
        {"diagnostic_view", "{\"raw_log\":\"private log\"}", "解析搜索与构建诊断"},
        {"diagnostic_view", "{\"capture_log_path\":\"D:/private/a.log\",\"stream\":\"stdout\"}", "解析执行日志 · stdout"},
        {"diagnostic_view", "{\"capture_log_path\":\"D:/private/a.log\",\"stream\":\"stderr\"}", "解析执行日志 · stderr"},
        {"diagnostic_view", "{\"capture_log_path\":\"D:/private/a.log\",\"stream\":\"private data\"}", "解析执行日志"},
        {"list_directory", "{\"path\":\"D:/GitHub/Cordonix/eng/\"}", "列出目录 · Cordonix/eng"},
        {"resolve_path", "{\"path\":\"D:/GitHub/Cordonix\"}", "确认路径是否存在 · GitHub/Cordonix"},
        {"create_directory", "{\"path\":\"D:/Temp/query 目录\",\"exist_ok\":true}", "创建目录 · Temp/query 目录"},
        {"hash_file", "{\"path\":\"/tmp/source.bin\"}", "计算文件 SHA-256 · tmp/source.bin"},
        {"copy_file", "{\"source\":\"/tmp/source.bin\",\"destination\":\"/out/copy.bin\"}", "复制文件 · tmp/source.bin"},
        {"move_file", "{\"source\":\"/tmp/source.bin\",\"destination\":\"/out/moved.bin\"}", "移动文件 · tmp/source.bin"},
        {"data_query", "{\"path\":\"/tmp/input.csv\"}", "查询结构化数据 · tmp/input.csv"},
        {"find_files", "{\"roots\":[\"/src/project\"]}", "查找文件 · src/project"},
        {"git_status", "{\"cwd\":\"/src/Cordonix\"}", "查看 Git 仓库状态 · Cordonix"},
        {"git_status", "{\"cwd\":\"/\"}", "查看 Git 仓库状态 · /"},
        {"git_status", "{\"cwd\":\"C:/\"}", "查看 Git 仓库状态 · C:/"},
        {"workspace_read", "{\"document_id\":3,\"offset\":100,\"limit\":200}", "读取内存文档 · #3 · UTF-8 字节 100 起，最多 200 字节"},
        {"workspace_read", "{\"document_id\":3}", "读取内存文档 · #3 · UTF-8 字节 0 起，最多 32768 字节"},
        {"workspace_read", "{\"document_id\":3,\"max_bytes\":400}", "读取内存文档 · #3 · 第 1～200 行"},
        {"workspace_read", "{\"document_id\":3,\"raw\":false}", "读取内存文档 · #3 · 第 1～200 行"},
        {"execute_program", "{\"program\":null,\"args\":42,\"cwd\":false}", "未指定程序：运行程序"},
        {"read_file", "{\"path\":\"/src/a\\n$(literal).cs\",\"line_count\":1}", "读取文件 · src/a $(literal).cs · 第 1～1 行"}
    };
    time_t deadline = time(NULL) + 5;
    size_t i, limit = argc > 1 && !strcmp(argv[1], "--pilot") ? 1u : sizeof(cases) / sizeof(cases[0]);
    for (i = 0; i < limit && time(NULL) < deadline; ++i) {
        cdx_json json;
        char summary[CDX_CALL_SUMMARY_BYTES];
        int valid = cdx_json_parse(&json, cases[i].arguments, strlen(cases[i].arguments));
        if (valid) cdx_summarize_call(cases[i].operation, &json, 0, summary);
        check(cases[i].expected, valid && !strcmp(summary, cases[i].expected));
        cdx_json_free(&json);
    }
    check("summary cases finish within the fixed deadline", i == limit);
    if (limit > 1u) {
        cdx_json json = {0}, parsed = {0};
        cdx_json_output output;
        char path[1200], input[1400], summary[CDX_CALL_SUMMARY_BYTES];
        for (i = 0; i < 300u && time(NULL) < deadline; ++i) memcpy(path + i * 3u, "中", 3);
        path[i * 3u] = 0;
        (void)snprintf(input, sizeof(input), "{\"path\":\"/src/%s中文.cs\"}", path);
        (void)cdx_json_parse(&json, input, strlen(input));
        cdx_summarize_call("read_file", &json, 0, summary);
        cdx_json_output_init(&output); cdx_json_raw(&output, "{\"content\":[]");
        cdx_summary_metadata(summary, &output); cdx_json_raw(&output, "}");
        check("bounded summary metadata remains strict UTF8 JSON", strlen(summary) < CDX_CALL_SUMMARY_BYTES &&
            !output.failed && cdx_json_parse(&parsed, output.data, output.size));
        cdx_json_free(&parsed); cdx_json_free(&json); cdx_json_output_free(&output);
    }
    (void)printf("{\"status\":\"%s\",\"passed\":%u,\"total\":%u}\n", passed == total ? "PASS" : "FAIL", passed, total);
    return passed == total ? 0 : 1;
}
