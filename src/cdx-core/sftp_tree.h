#ifndef CDX_SFTP_TREE_H
#define CDX_SFTP_TREE_H

#include "cdx/ssh.h"

#define CDX_TREE_LIMIT 4096u

typedef struct cdx_tree_item {
    char *name;
    uint64_t size;
    unsigned int depth;
    int directory;
} cdx_tree_item;

typedef struct cdx_tree_list {
    cdx_tree_item items[CDX_TREE_LIMIT];
    size_t count;
    uint64_t bytes;
} cdx_tree_list;

typedef struct cdx_sftp_tree {
    cdx_tree_list local, remote;
    const cdx_ssh_request *request;
    cdx_ssh_result *result;
    uint64_t deadline;
    size_t index, child_start;
    int scanning, upload, download;
    cdx_path_char *path;
    char remote_path[4097];
} cdx_sftp_tree;

int cdx_tree_start(cdx_sftp_tree *, const cdx_ssh_request *, cdx_ssh_result *, uint64_t);
int cdx_tree_live(cdx_sftp_tree *);
int cdx_tree_select(cdx_sftp_tree *, const cdx_tree_item *);
int cdx_tree_child(cdx_sftp_tree *, const char *, size_t);
int cdx_tree_remote_info(cdx_sftp_tree *, unsigned long, uint64_t);
int cdx_tree_end_directory(cdx_sftp_tree *);
int cdx_tree_mkdir(cdx_sftp_tree *);
int cdx_tree_compare(cdx_sftp_tree *);
int cdx_tree_scan_local(cdx_sftp_tree *);
void cdx_tree_free(cdx_sftp_tree *);
#ifdef _WIN32
int cdx_sftp_safe_component(const char *, size_t);
#endif

#endif
