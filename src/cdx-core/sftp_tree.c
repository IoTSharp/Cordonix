#include "sftp_tree.h"
#include "cdx/filesystem.h"
#include "../cdx-workspace/document_internal.h"
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <time.h>
#endif

static int fail(cdx_sftp_tree *tree, const char *status, const char *message) {
    tree->result->status = status;
    tree->result->message = message;
    return 0;
}

static uint64_t clock_ms(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return UINT64_MAX;
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
#endif
}

int cdx_tree_live(cdx_sftp_tree *tree) {
    cdx_cancel_handle cancel = tree->request->cancellation;
#ifdef _WIN32
    int stopped = cancel && WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0;
#else
    int stopped = cancel && atomic_load(cancel);
#endif
    if (stopped) return fail(tree, "cancelled", "Directory operation cancelled");
    if (clock_ms() >= tree->deadline) return fail(tree, "timed_out", "Directory deadline reached");
    return 1;
}

static int safe_name(const char *s, size_t n) {
    if (!n || n > 255u || memchr(s, 0, n) || !cdx_validate_utf8(s, n) ||
        (n == 1u && s[0] == '.') || (n == 2u && !memcmp(s, "..", 2))) return 0;
    for (size_t i = 0; i < n; ++i) {
        if ((unsigned char)s[i] < 32u || s[i] == '\\' || s[i] == '/' || s[i] == 96 ||
            (s[i] == '$' && i + 1u < n && (s[i+1] == '(' || s[i+1] == '{'))) return 0;
    }
#ifdef _WIN32
    return cdx_sftp_safe_component(s, n);
#else
    return 1;
#endif
}

static int add(cdx_sftp_tree *tree, cdx_tree_list *list, const cdx_tree_item *parent,
               const char *name, size_t n) {
    size_t prefix = parent ? strlen(parent->name) : 0;
    size_t length = prefix + (prefix ? 1u : 0u) + n;
    cdx_tree_item *item;
    if (parent && !safe_name(name, n))
        return fail(tree, "validation_error", "Unsafe or non-UTF-8 directory entry");
    if (list->count >= CDX_TREE_LIMIT || (parent && parent->depth >= 32u) ||
        length + (length ? 1u : 0u) + strlen(tree->request->sftp->path) > 4096u)
        return fail(tree, "too_large", "Directory count, depth or path limit exceeded");
    item = &list->items[list->count];
    item->name = malloc(length + 1u);
    if (!item->name) return fail(tree, "execution_error", "Cannot allocate relative path");
    if (prefix) { memcpy(item->name, parent->name, prefix); item->name[prefix++] = '/'; }
    memcpy(item->name + prefix, name, n);
    item->name[length] = 0;
    item->depth = parent ? parent->depth + 1u : 0u;
    ++list->count;
    return 1;
}

static int metadata(cdx_sftp_tree *tree, cdx_tree_list *list, cdx_tree_item *item,
                    int directory, uint64_t size) {
    if (!item->depth && !directory)
        return fail(tree, "validation_error", "Recursive transfers require a directory root");
    if (!directory && (size > CDX_DOCUMENT_MAX_BYTES || size > CDX_BINARY_MAX_BYTES - list->bytes))
        return fail(tree, "too_large", "OpenSSH allows 8 MiB per file and 64 MiB per tree");
    item->directory = directory;
    item->size = directory ? 0 : size;
    list->bytes += item->size;
    return 1;
}

int cdx_tree_select(cdx_sftp_tree *tree, const cdx_tree_item *item) {
    const cdx_sftp_options *o = tree->request->sftp;
    size_t local = strlen(o->local_path), remote = strlen(o->path), n = strlen(item->name);
    char *joined;
    cdx_path_char *raw;
    cdx_fs_status status;
    if (!cdx_tree_live(tree)) return 0;
    free(tree->path);
    tree->path = NULL;
    joined = malloc(local + n + 2u);
    if (!joined) return fail(tree, "execution_error", "Cannot allocate a local path");
    memcpy(joined, o->local_path, local);
    if (n && joined[local-1u] != '/' && joined[local-1u] != '\\') joined[local++] = '/';
    memcpy(joined + local, item->name, n + 1u);
    raw = cdx_ssh_path(joined);
    free(joined);
    if (!raw) return fail(tree, "encoding_error", "Invalid local path");
    status = cdx_fs_normalize_path(raw, tree->request->cancellation, &tree->path, NULL);
    free(raw);
    if (status != CDX_FS_OK) return fail(tree, cdx_fs_status_name(status), "Invalid local child path");
    memcpy(tree->remote_path, o->path, remote);
    if (n && o->path[remote-1u] != '/') tree->remote_path[remote++] = '/';
    memcpy(tree->remote_path + remote, item->name, n + 1u);
    return 1;
}

static int by_name(const void *a, const void *b) {
    return strcmp(((const cdx_tree_item *)a)->name, ((const cdx_tree_item *)b)->name);
}

#ifdef _WIN32
static int by_leaf(const void *a, const void *b) {
    const char *x = ((const cdx_tree_item *)a)->name, *y = ((const cdx_tree_item *)b)->name;
    const char *first = strrchr(x, '/'), *second = strrchr(y, '/');
    wchar_t left[256], right[256];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, first ? first + 1 : x, -1, left, 256) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, second ? second + 1 : y, -1, right, 256)) return 0;
    return CompareStringOrdinal(left, -1, right, -1, TRUE) - CSTR_EQUAL;
}
#endif

int cdx_tree_child(cdx_sftp_tree *tree, const char *name, size_t size) {
    if (tree->remote.count - tree->child_start >= CDX_FS_MAX_ENTRIES)
        return fail(tree, "too_large", "Directory exceeds 1000 immediate children");
    return add(tree, &tree->remote, &tree->remote.items[tree->index], name, size);
}

int cdx_tree_remote_info(cdx_sftp_tree *tree, unsigned long mode, uint64_t size) {
    unsigned long type = mode & 0170000u;
    if (type != 0100000u && type != 0040000u)
        return fail(tree, "validation_error", "Remote links and special files are unsupported");
    return metadata(tree, &tree->remote, &tree->remote.items[tree->index], type == 0040000u, size);
}

int cdx_tree_end_directory(cdx_sftp_tree *tree) {
    size_t count = tree->remote.count - tree->child_start;
    cdx_tree_item *siblings = tree->remote.items + tree->child_start;
    int (*order)(const void *, const void *) = by_name;
#ifdef _WIN32
    if (tree->download) order = by_leaf;
#endif
    if (count > 1u) qsort(siblings, count, sizeof(*siblings), order);
    for (size_t i = 1; i < count; ++i) {
        if (!cdx_tree_live(tree)) return 0;
        if (!order(&siblings[i-1u], &siblings[i]))
            return fail(tree, "validation_error", "Duplicate or colliding remote names");
    }
    return 1;
}

static int scan_children(cdx_sftp_tree *tree, const cdx_tree_item *parent, const cdx_fs_result *dir) {
    if (dir->kind != CDX_FS_DIRECTORY) return fail(tree, "validation_error", "Expected a local directory");
    if (dir->truncated) return fail(tree, "too_large", "Directory exceeds 1000 immediate children");
    for (size_t i = 0; i < dir->entry_count; ++i) {
        const cdx_fs_entry *e = &dir->entries[i];
        if (!cdx_tree_live(tree)) return 0;
        if (e->kind != CDX_FS_DIRECTORY && (e->kind != CDX_FS_FILE || !e->size_known))
            return fail(tree, "validation_error", "Local links and special files are unsupported");
        if (!add(tree, &tree->local, parent, e->name, strlen(e->name)) ||
            !metadata(tree, &tree->local, &tree->local.items[tree->local.count-1u],
                      e->kind == CDX_FS_DIRECTORY, e->size_bytes)) return 0;
    }
    return 1;
}

int cdx_tree_scan_local(cdx_sftp_tree *tree) {
    cdx_tree_list *list = &tree->local;
    if (!add(tree, list, NULL, "", 0)) return 0;
    list->items[0].directory = 1;
    for (size_t i = 0; i < list->count && i < CDX_TREE_LIMIT; ++i) {
        cdx_fs_request request = {0};
        cdx_fs_result dir = {0};
        cdx_fs_status status;
        int ok;
        if (!list->items[i].directory) continue;
        if (!cdx_tree_select(tree, &list->items[i])) return 0;
        request.path = tree->path;
        request.cancellation = tree->request->cancellation;
        request.max_entries = CDX_FS_MAX_ENTRIES;
        request.include_hidden = 1;
        status = cdx_fs_query(&request, &dir);
        if (!i && status == CDX_FS_NOT_FOUND && !tree->upload && !tree->download) {
            cdx_fs_result_free(&dir);
            free(list->items[0].name);
            list->items[0].name = NULL;
            list->count = 0;
            return 1;
        }
        if (status == CDX_FS_OK && dir.kind == CDX_FS_DIRECTORY) {
            cdx_fs_result_free(&dir);
            request.list_directory = 1;
            status = cdx_fs_query(&request, &dir);
        }
        ok = status == CDX_FS_OK ? scan_children(tree, &list->items[i], &dir) :
            fail(tree, cdx_fs_status_name(status), "Cannot inspect local directory");
        cdx_fs_result_free(&dir);
        if (!ok) return 0;
    }
    qsort(list->items, list->count, sizeof(list->items[0]), by_name);
    return 1;
}

int cdx_tree_start(cdx_sftp_tree *tree, const cdx_ssh_request *request, cdx_ssh_result *result, uint64_t deadline) {
    memset(tree, 0, sizeof(*tree));
    tree->request = request;
    tree->result = result;
    tree->deadline = deadline;
    tree->download = !strcmp(request->sftp->operation, "download");
    tree->upload = !strcmp(request->sftp->operation, "upload");
    tree->scanning = !tree->upload;
    return add(tree, &tree->remote, NULL, "", 0) && (tree->download || cdx_tree_scan_local(tree));
}

int cdx_tree_mkdir(cdx_sftp_tree *tree) {
    cdx_fs_create_request request = {0};
    cdx_fs_create_result result = {0};
    cdx_fs_status status;
    uint64_t now = clock_ms(), left = tree->deadline > now ? tree->deadline - now : 0;
    if (!left) return fail(tree, "timed_out", "Deadline reached before directory creation");
    request.timeout_ms = (unsigned int)(left < 60000u ? left : 60000u);
    request.cancellation = tree->request->cancellation;
    request.path = tree->path;
    status = cdx_fs_create_directory(&request, &result);
    cdx_fs_create_result_free(&result);
    return status == CDX_FS_OK || fail(tree, cdx_fs_status_name(status), "Cannot create a new local directory");
}

int cdx_tree_compare(cdx_sftp_tree *tree) {
    cdx_tree_list *a = &tree->local, *b = &tree->remote;
    cdx_ssh_result *r = tree->result;
    qsort(b->items, b->count, sizeof(b->items[0]), by_name);
    for (size_t i = 0; i < a->count || i < b->count; ++i) {
        cdx_tree_item *x = &a->items[i], *y = &b->items[i];
        int cmp;
        if (!cdx_tree_live(tree)) return 0;
        cmp = i == a->count ? 1 : i == b->count ? -1 : strcmp(x->name, y->name);
        if (cmp || x->directory != y->directory || x->size != y->size) {
            const char *name = cmp > 0 ? y->name : x->name;
            r->comparison_complete = r->remote_result_known = 1;
            r->difference = cmp > 0 ? "remote_only" : cmp < 0 ? "local_only" :
                x->directory != y->directory ? "type" : "size";
            if (*name) memcpy(r->difference_path, name, strlen(name)+1u);
            else memcpy(r->difference_path, ".", 2u);
            return fail(tree, "mismatch", "Local and remote trees differ");
        }
        if (x->directory) ++r->directories_verified;
    }
    return 1;
}

static void clear_list(cdx_tree_list *list) {
    for (size_t i = list->count; i > 0; --i) {
        cdx_tree_item *item = &list->items[i - 1u];
        free(item->name);
        item->name = NULL;
    }
    list->count = 0;
}

void cdx_tree_free(cdx_sftp_tree *tree) {
    if (!tree) return;
    clear_list(&tree->local);
    clear_list(&tree->remote);
    free(tree->path);
    free(tree);
}
