#ifndef CDX_EXECUTION_TEMPLATES_H
#define CDX_EXECUTION_TEMPLATES_H

#include <string.h>

typedef enum {
    GIT_DIFF, GIT_LOG, DOTNET_BUILD, DOTNET_TEST,
    DOCKER_PS, DOCKER_LOGS, GH_PR_VIEW, GH_ISSUE_VIEW
} cdx_template_kind;

typedef struct {
    cdx_template_kind id;
    const char *kind, *program, *action, *fields[3];
} cdx_execution_template;

static const cdx_execution_template *execution_template(const char *kind) {
    static const cdx_execution_template templates[] = {
        {GIT_DIFF, "git_diff", "git", "查看代码差异", {"files", "stat", "staged"}},
        {GIT_LOG, "git_log", "git", "查看提交历史", {"files", "limit"}},
        {DOTNET_BUILD, "dotnet_build", "dotnet", "构建 .NET 项目", {"project", "configuration", "no_restore"}},
        {DOTNET_TEST, "dotnet_test", "dotnet", "运行 .NET 测试", {"project", "configuration", "no_restore"}},
        {DOCKER_PS, "docker_ps", "docker", "列出容器", {"all"}},
        {DOCKER_LOGS, "docker_logs", "docker", "查看容器日志", {"container", "tail"}},
        {GH_PR_VIEW, "gh_pr_view", "gh", "查看 PR", {"repo", "number"}},
        {GH_ISSUE_VIEW, "gh_issue_view", "gh", "查看 Issue", {"repo", "number"}}
    };
    size_t i;
    for (i = 0; i < sizeof(templates) / sizeof(templates[0]); ++i)
        if (!strcmp(kind, templates[i].kind)) return &templates[i];
    return NULL;
}

static int named(const char *program, const char *name) {
    size_t i, length = strlen(name);
    for (i = 0; i < length && i < 64u; ++i) {
        unsigned char value = (unsigned char)program[i];
        if (value >= 'A' && value <= 'Z') value = (unsigned char)(value + ('a' - 'A'));
        if (value != (unsigned char)name[i]) return 0;
    }
    return i == length && (!program[i] || !strcmp(program + i, ".exe") || !strcmp(program + i, ".EXE"));
}

static int github_repo(const char *value, size_t length) {
    size_t i;
    int slash = 0;
    if (length < 3 || length > 140) return 0;
    for (i = 0; i < length; ++i) {
        char ch = value[i];
        if (ch == '/' && !slash && i > 0 && i + 1 < length) slash = 1;
        else if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                   (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')) return 0;
    }
    return slash;
}

#endif
