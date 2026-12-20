#ifndef CDX_TOOL_PROFILES_H
#define CDX_TOOL_PROFILES_H
#include <stddef.h>

typedef enum cdx_tool_profile {
    CDX_TOOL_PROFILE_FULL = 0,
    CDX_TOOL_PROFILE_LOCAL_CODE,
    CDX_TOOL_PROFILE_CODEX
} cdx_tool_profile;

typedef struct cdx_tool_catalog {
    const char *profile;
    const char *names[64];
    size_t count;
} cdx_tool_catalog;

int cdx_tool_supported(const char *name);
cdx_tool_catalog cdx_tool_profile_catalog(cdx_tool_profile profile);
int cdx_tool_profile_parse(const char *name, cdx_tool_profile *profile);
const char *cdx_tool_profile_name(cdx_tool_profile profile);
/* Advertisement selection does not authorize or reject tools/call. */
int cdx_tool_profile_advertises(cdx_tool_profile profile, const char *tool_name);

#endif
