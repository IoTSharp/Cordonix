#ifndef CDX_SFTP_LOCAL_H
#define CDX_SFTP_LOCAL_H

#include "cdx/ssh.h"
#ifndef _WIN32
#include <sys/stat.h>
#endif

/* A single open source or unpublished download survives both SFTP passes.
   path is borrowed until close. NULL means that no file is owned. */
typedef struct cdx_sftp_local {
    const cdx_path_char *path;
    int download;
#ifdef _WIN32
    HANDLE file;
#else
    int file;
    char *temporary;
    struct stat before;
#endif
} cdx_sftp_local;

const char *cdx_sftp_local_open(cdx_sftp_local *, const cdx_path_char *, int download, uint64_t *size);
int cdx_sftp_local_read(cdx_sftp_local *, unsigned char *, size_t);
int cdx_sftp_local_write(cdx_sftp_local *, const unsigned char *, size_t);
int cdx_sftp_local_rewind(cdx_sftp_local *, uint64_t size);
const char *cdx_sftp_local_close(cdx_sftp_local *, int publish, int *cleanup_complete);

#endif
