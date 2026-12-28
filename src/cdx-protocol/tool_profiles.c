#include "cdx/tool_profiles.h"
#include <stddef.h>
#include <string.h>

int cdx_tool_profile_parse(const char *name, cdx_tool_profile *profile) {
    if (!name || !strcmp(name, "full")) {
        *profile = CDX_TOOL_PROFILE_FULL;
        return 1;
    }
    if (!strcmp(name, "local-code")) {
        *profile = CDX_TOOL_PROFILE_LOCAL_CODE;
        return 1;
    }
    if (!strcmp(name, "codex")) {
        *profile = CDX_TOOL_PROFILE_CODEX;
        return 1;
    }
    return 0;
}

const char *cdx_tool_profile_name(cdx_tool_profile profile) {
    switch (profile) {
    case CDX_TOOL_PROFILE_FULL: return "full";
    case CDX_TOOL_PROFILE_LOCAL_CODE: return "local-code";
    case CDX_TOOL_PROFILE_CODEX: return "codex";
    default: return NULL;
    }
}

/* Keep the full list in tools/list order. The last profile in each row is
   the smallest discovery surface that still includes this operation. */
static const struct {
    const char *name;
    cdx_tool_profile through;
} registry[] = {
    {"current_time", CDX_TOOL_PROFILE_CODEX}, {"create_directory", CDX_TOOL_PROFILE_CODEX},
    {"ssh", CDX_TOOL_PROFILE_FULL}, {"phone", CDX_TOOL_PROFILE_FULL},
    {"query_processes", CDX_TOOL_PROFILE_CODEX}, {"search_text", CDX_TOOL_PROFILE_CODEX},
    {"git_status", CDX_TOOL_PROFILE_CODEX}, {"git_snapshot", CDX_TOOL_PROFILE_CODEX},
    {"create_file", CDX_TOOL_PROFILE_CODEX},
    {"tool_info", CDX_TOOL_PROFILE_CODEX}, {"execute_program", CDX_TOOL_PROFILE_CODEX},
    {"workspace_open", CDX_TOOL_PROFILE_CODEX}, {"list_directory", CDX_TOOL_PROFILE_CODEX},
    {"resolve_path", CDX_TOOL_PROFILE_CODEX}, {"verify_encoding", CDX_TOOL_PROFILE_CODEX},
    {"read_file", CDX_TOOL_PROFILE_CODEX}, {"workspace_read", CDX_TOOL_PROFILE_CODEX},
    {"workspace_edit", CDX_TOOL_PROFILE_CODEX}, {"workspace_commit", CDX_TOOL_PROFILE_CODEX},
    {"workspace_convert_encoding", CDX_TOOL_PROFILE_CODEX}, {"workspace_status", CDX_TOOL_PROFILE_CODEX},
    {"workspace_search", CDX_TOOL_PROFILE_CODEX}, {"workspace_close", CDX_TOOL_PROFILE_CODEX},
    {"sftp", CDX_TOOL_PROFILE_FULL}, {"http", CDX_TOOL_PROFILE_FULL},
    {"serial", CDX_TOOL_PROFILE_FULL}, {"network", CDX_TOOL_PROFILE_FULL},
    {"read_files", CDX_TOOL_PROFILE_CODEX}, {"screenshot", CDX_TOOL_PROFILE_FULL},
    {"vnc_screenshot", CDX_TOOL_PROFILE_FULL}, {"data_query", CDX_TOOL_PROFILE_LOCAL_CODE},
    {"hash_file", CDX_TOOL_PROFILE_CODEX}, {"copy_file", CDX_TOOL_PROFILE_CODEX},
    {"move_file", CDX_TOOL_PROFILE_CODEX}, {"find_files", CDX_TOOL_PROFILE_CODEX},
    {"find_program", CDX_TOOL_PROFILE_CODEX}, {"stat", CDX_TOOL_PROFILE_CODEX},
    {"project_facts", CDX_TOOL_PROFILE_CODEX}, {"failure_loop", CDX_TOOL_PROFILE_CODEX},
    {"diagnostic_view", CDX_TOOL_PROFILE_CODEX}, {"batch_read", CDX_TOOL_PROFILE_CODEX},
    {"read_metadata", CDX_TOOL_PROFILE_CODEX}
};

#define TOOL_COUNT (sizeof(registry) / sizeof(registry[0]))
_Static_assert(TOOL_COUNT <= sizeof(((cdx_tool_catalog *)0)->names) / sizeof(const char *), "catalog capacity");

static size_t lookup(const char *name) {
    size_t i;
    if (name) {
        for (i = 0; i < TOOL_COUNT; ++i)
            if (!strcmp(name, registry[i].name)) return i;
    }
    return TOOL_COUNT;
}

int cdx_tool_supported(const char *name) {
    return lookup(name) < TOOL_COUNT;
}

int cdx_tool_profile_advertises(cdx_tool_profile profile, const char *tool_name) {
    size_t i;
    if (profile == CDX_TOOL_PROFILE_FULL) return 1;
    if (!cdx_tool_profile_name(profile)) return 0;
    i = lookup(tool_name);
    return i < TOOL_COUNT && profile <= registry[i].through;
}

cdx_tool_catalog cdx_tool_profile_catalog(cdx_tool_profile profile) {
    cdx_tool_catalog catalog = {0};
    size_t i;
    catalog.profile = cdx_tool_profile_name(profile);
    if (catalog.profile) {
        for (i = 0; i < TOOL_COUNT; ++i)
            if (profile <= registry[i].through) catalog.names[catalog.count++] = registry[i].name;
    }
    return catalog;
}
