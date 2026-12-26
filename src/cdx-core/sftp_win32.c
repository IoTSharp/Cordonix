#define WIN32_LEAN_AND_MEAN
#include "ssh_win32_internal.h"
#include "sftp_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define ENTRY_LIMIT 4096u
#define DEPTH_LIMIT 32u
#define BYTE_LIMIT (256u * 1024u * 1024u)
#define CHUNK 65536u
#define LOCAL_CAP 32768u
#define REMOTE_CAP 4097u

typedef struct item {
    uint64_t size;
    unsigned depth;
    int directory;
    char *name;
} item;

typedef struct tree {
    item *entries[ENTRY_LIMIT];
    size_t count;
    uint64_t bytes;
} tree;

typedef struct transfer {
    ssh_context *ssh;
    const cdx_sftp_options *options;
    cdx_ssh_result *result;
    int upload, download;
    tree local, remote;
    wchar_t local_path[LOCAL_CAP];
    wchar_t temporary[LOCAL_CAP];
    char remote_path[REMOTE_CAP];
    char buffer[CHUNK], check[CHUNK];
} transfer;

static int code_path(const char *path) {
    return strpbrk(path, "\r\n`") || strstr(path, "$(") || strstr(path, "${");
}

/* A READDIR entry must be a single literal component on both systems. */
int cdx_sftp_safe_component(const char *name, size_t n) {
    size_t stem = 0;
    if (!n || name[n - 1u] == '.' || name[n - 1u] == ' ') return 0;
    for (size_t i = 0; i < n; ++i)
        if ((unsigned char)name[i] < 32u || strchr("\\/:*?\"<>|", name[i])) return 0;
    while (stem < n && name[stem] != '.') ++stem;
    while (stem && name[stem - 1u] == ' ') --stem;
    if (stem == 3u && (!_strnicmp(name, "con", 3) || !_strnicmp(name, "nul", 3) ||
                       !_strnicmp(name, "prn", 3) || !_strnicmp(name, "aux", 3))) return 0;
    if ((stem == 6u && !_strnicmp(name, "conin$", 6)) || (stem == 7u && !_strnicmp(name, "conout$", 7))) return 0;
    if (stem >= 4u && (!_strnicmp(name, "com", 3) || !_strnicmp(name, "lpt", 3))) {
        if (stem == 4u && name[3] >= '0' && name[3] <= '9') return 0;
        if (stem == 5u && name[3] == '\xc2' && (name[4] == '\xb9' || name[4] == '\xb2' || name[4] == '\xb3')) return 0;
    }
    return 1;
}

int cdx_sftp_validate_paths(const cdx_sftp_options *options) {
    const char *path = options->local_path;
    int drive, unc;
    if (!path || strlen(path) < 3u || strlen(path) > 32760u || options->data || options->data_size ||
        options->offset || options->read_bytes || (options->recursive != 0 && options->recursive != 1) ||
        (strcmp(options->operation, "compare") && options->allow_write != 1) ||
        code_path(path) || code_path(options->path) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, options->path, -1, NULL, 0)) return 0;
    drive = ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':' && (path[2] == '\\' || path[2] == '/');
    unc = path[0] == '\\' && path[1] == '\\' && path[2] != '.' && path[2] != '\\' && strchr(path + 2, '\\');
    if (!drive && !unc) return 0;
    path += drive ? 3 : 2;
    while (*path) {
        size_t length = strcspn(path, "/\\");
        if (!cdx_sftp_safe_component(path, length)) return 0;
        path += length;
        if (*path) ++path;
    }
    return 1;
}

static int fail(transfer *t, const char *status, const char *message) {
    t->result->status = status;
    t->result->message = message;
    return 0;
}

static int different(transfer *t, const item *entry, const char *reason) {
    t->result->remote_result_known = 1;
    t->result->comparison_complete = 1;
    t->result->difference = reason;
    (void)strcpy_s(t->result->difference_path, sizeof(t->result->difference_path), *entry->name ? entry->name : ".");
    return fail(t, "mismatch", "Local and remote contents differ");
}

static int remote_error(transfer *t, int rc) {
    if (rc == LIBSSH2_ERROR_EAGAIN) return 0;
    if (rc == LIBSSH2_ERROR_SFTP_PROTOCOL) {
        t->result->sftp_error = libssh2_sftp_last_error(t->ssh->sftp);
        if (t->result->sftp_error != LIBSSH2_FX_OK) {
            t->result->remote_result_known = 1;
            return fail(t, "sftp_error", "SFTP server rejected the operation");
        }
    }
    return fail(t, "connection_error", "SFTP operation did not complete");
}

/* Keep one live handle in the session so SSH teardown also owns interrupted calls. */
static int remote_open(transfer *t, int directory, int write) {
    ssh_context *s = t->ssh;
    unsigned long flags = write ? LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL : LIBSSH2_FXF_READ;
    int rc;
    do {
        if (stopped(s, 0)) return 0;
        t->result->remote_command_started = 1;
        s->sftp_handle = directory ? libssh2_sftp_opendir(s->sftp, t->remote_path) :
            libssh2_sftp_open(s->sftp, t->remote_path, flags, 0600);
        if (s->sftp_handle) return 1;
        rc = libssh2_session_last_errno(s->target);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(s, 1));
    return remote_error(t, rc);
}

static int remote_close(transfer *t) {
    int rc;
    do {
        if (stopped(t->ssh, 0)) return 0;
        rc = libssh2_sftp_close(t->ssh->sftp_handle);
        if (rc != LIBSSH2_ERROR_EAGAIN) t->ssh->sftp_handle = NULL;
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(t->ssh, 1));
    return !rc || remote_error(t, rc);
}

static int paths(transfer *t, const item *entry) {
    const char *root = t->options->path;
    size_t n = strlen(root);
    int length, written;
    const char *base = t->options->local_path;
    written = snprintf(t->buffer, CHUNK, "%s%s%s", base,
                       *entry->name && !strchr("/\\", base[strlen(base) - 1u]) ? "\\" : "", entry->name);
    if (written < 0 || written >= (int)CHUNK ||
        !(length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, t->buffer, -1, t->local_path, LOCAL_CAP)))
        return fail(t, "validation_error", "Invalid or overlong local path");
    --length;
    for (int i = 0; i < length; ++i) if (t->local_path[i] == L'/') t->local_path[i] = L'\\';
    while (length > 3 && t->local_path[length - 1] == L'\\') t->local_path[--length] = 0;
    while (n > 1u && root[n - 1] == '/') --n;
    written = snprintf(t->remote_path, REMOTE_CAP, "%.*s%s%s", (int)n, root,
                       *entry->name && root[n - 1u] != '/' ? "/" : "", entry->name);
    if (written < 0 || written >= (int)REMOTE_CAP)
        return fail(t, "validation_error", "Remote path exceeds 4096 bytes");
    return 1;
}

static int add_entry(transfer *t, tree *list, const char *relative, unsigned depth) {
    size_t length = strlen(relative) + 1u;
    item *entry = (item *)calloc(1, sizeof(item) + length);
    if (!entry) return fail(t, "io_error", "Cannot allocate directory entry");
    /* Store the name in the same allocation without MSVC 2022's C4200 flexible array diagnostic. */
    entry->name = (char *)(entry + 1);
    memcpy(entry->name, relative, length);
    entry->depth = depth;
    list->entries[list->count++] = entry;
    return 1;
}

static int add_child(transfer *t, tree *list, const item *parent, const char *name) {
    char relative[REMOTE_CAP];
    int length;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 1;
    if (code_path(name) || !cdx_sftp_safe_component(name, strlen(name)))
        return fail(t, "validation_error", "Unsupported directory entry name");
    if (parent->depth >= DEPTH_LIMIT || list->count >= ENTRY_LIMIT)
        return fail(t, "limit_exceeded", "Directory exceeds 4096 entries or 32 levels");
    length = snprintf(relative, sizeof(relative), "%s%s%s", parent->name, *parent->name ? "/" : "", name);
    if (length < 0 || length >= (int)sizeof(relative)) return fail(t, "validation_error", "Child path too long");
    return add_entry(t, list, relative, parent->depth + 1u);
}

static int local_children(transfer *t, const item *parent) {
    WIN32_FIND_DATAW data;
    HANDLE search;
    int ok = 0;
    if (wcslen(t->local_path) + 3u > LOCAL_CAP)
        return fail(t, "validation_error", "Local directory path too long");
    (void)wcscat_s(t->local_path, LOCAL_CAP, L"\\*");
    search = FindFirstFileW(t->local_path, &data);
    if (search == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND || fail(t, "io_error", "Cannot list local directory");
    for (unsigned i = 0; i < ENTRY_LIMIT + 2u; ++i) {
        char name[4 * MAX_PATH];
        if (stopped(t->ssh, 0)) break;
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1, name, sizeof(name), NULL, NULL)) {
            fail(t, "encoding_error", "Invalid Unicode directory entry");
            break;
        }
        if (!add_child(t, &t->local, parent, name)) break;
        if (!FindNextFileW(search, &data)) {
            ok = GetLastError() == ERROR_NO_MORE_FILES || fail(t, "io_error", "Cannot finish local listing");
            break;
        }
    }
    if (!FindClose(search)) t->result->cleanup_complete = 0;
    return ok;
}

static int windows_child_order(const void *a, const void *b) {
    const char *left = (*(item *const *)a)->name, *right = (*(item *const *)b)->name;
    const char *leaf_a = strrchr(left, '/'), *leaf_b = strrchr(right, '/');
    wchar_t x[256], y[256];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, leaf_a ? leaf_a + 1 : left, -1, x, 256) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, leaf_b ? leaf_b + 1 : right, -1, y, 256)) return 0;
    return CompareStringOrdinal(x, -1, y, -1, TRUE) - CSTR_EQUAL;
}

static int check_download_names(transfer *t, size_t first) {
    size_t count = t->remote.count - first;
    item **siblings = t->remote.entries + first;
    if (count < 2u) return 1;
    qsort(siblings, count, sizeof(*siblings), windows_child_order);
    for (size_t i = 1; i < count; ++i) {
        if (stopped(t->ssh, 0)) return 0;
        if (!windows_child_order(&siblings[i - 1u], &siblings[i]))
            return fail(t, "validation_error", "Remote names collide on Windows");
    }
    return 1;
}

static int remote_children(transfer *t, const item *parent) {
    size_t first = t->remote.count;
    if (!remote_open(t, 1, 0)) return 0;
    for (unsigned i = 0; i < ENTRY_LIMIT + 3u; ++i) {
        char name[REMOTE_CAP];
        LIBSSH2_SFTP_ATTRIBUTES attrs;
        int rc, units;
        do {
            if (stopped(t->ssh, 0)) return 0;
            rc = libssh2_sftp_readdir(t->ssh->sftp_handle, name, sizeof(name), &attrs);
        } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(t->ssh, 1));
        if (rc < 0) return remote_error(t, rc);
        if (!rc) return remote_close(t) && (!t->download || check_download_names(t, first));
        if (rc >= (int)sizeof(name) || memchr(name, 0, (size_t)rc))
            return fail(t, "validation_error", "Invalid SFTP directory entry");
        units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, rc, NULL, 0);
        if (!units || units > 255) return fail(t, "validation_error", "Invalid or overlong SFTP entry name");
        name[rc] = 0;
        if (!add_child(t, &t->remote, parent, name)) return 0;
    }
    return fail(t, "limit_exceeded", "SFTP directory listing too large");
}

static int local_info(transfer *t, item *entry, int *missing) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(t->local_path, GetFileExInfoStandard, &data)) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            *missing = 1;
            return 1;
        }
        return fail(t, "io_error", "Cannot query local attributes");
    }
    if (data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
        return fail(t, "validation_error", "Local links and devices are unsupported");
    entry->directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!entry->directory) entry->size = ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow;
    return 1;
}

static int remote_info(transfer *t, item *entry, int *missing) {
    LIBSSH2_SFTP_ATTRIBUTES data = {0};
    int rc;
    do {
        if (stopped(t->ssh, 0)) return 0;
        t->result->remote_command_started = 1;
        rc = libssh2_sftp_lstat(t->ssh->sftp, t->remote_path, &data);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(t->ssh, 1));
    if (rc == LIBSSH2_ERROR_SFTP_PROTOCOL) {
        unsigned long status = libssh2_sftp_last_error(t->ssh->sftp);
        if (status == LIBSSH2_FX_NO_SUCH_FILE || status == LIBSSH2_FX_NO_SUCH_PATH) {
            *missing = 1;
            return 1;
        }
    }
    if (rc) return remote_error(t, rc);
    if (!(data.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) ||
        (!LIBSSH2_SFTP_S_ISREG(data.permissions) && !LIBSSH2_SFTP_S_ISDIR(data.permissions)))
        return fail(t, "validation_error", "SFTP requires a regular file or directory with known type");
    entry->directory = LIBSSH2_SFTP_S_ISDIR(data.permissions);
    if (!entry->directory) {
        if (!(data.flags & LIBSSH2_SFTP_ATTR_SIZE)) return fail(t, "sftp_error", "Remote file size unavailable");
        entry->size = data.filesize;
    }
    return 1;
}

static int by_name(const void *left, const void *right) {
    return strcmp((*(item *const *)left)->name, (*(item *const *)right)->name);
}

/* The list doubles as a breadth-first queue. Close each directory before opening another. */
static int scan(transfer *t, tree *list) {
    int remote = list == &t->remote;
    t->result->stage = remote ? "sftp_remote_scan" : "sftp_local_scan";
    if (!add_entry(t, list, "", 0)) return 0;
    for (size_t i = 0; i < list->count && i < ENTRY_LIMIT; ++i) {
        item *entry = list->entries[i];
        int missing = 0;
        if (stopped(t->ssh, 0) || !paths(t, entry)) return 0;
        if (!(remote ? remote_info(t, entry, &missing) : local_info(t, entry, &missing))) return 0;
        if (missing) {
            if (!i && !t->upload && !t->download) {
                free(entry);
                list->entries[0] = NULL;
                list->count = 0;
                return 1;
            }
            if (remote) return remote_error(t, LIBSSH2_ERROR_SFTP_PROTOCOL);
            return fail(t, "not_found", "Local path not found");
        }
        if (entry->directory) {
            if (!t->options->recursive) return fail(t, "validation_error", "Directories require recursive=true");
            if (!(remote ? remote_children(t, entry) : local_children(t, entry))) return 0;
        } else {
            if (entry->size > BYTE_LIMIT - list->bytes)
                return fail(t, "limit_exceeded", "SFTP tree exceeds 256 MiB");
            list->bytes += entry->size;
        }
    }
    qsort(list->entries, list->count, sizeof(*list->entries), by_name);
    for (size_t i = 1; i < list->count; ++i) {
        if (stopped(t->ssh, 0)) return 0;
        if (!strcmp(list->entries[i - 1]->name, list->entries[i]->name))
            return fail(t, "validation_error", "Duplicate SFTP directory entry");
    }
    return 1;
}

static int create_directory(transfer *t) {
    int rc;
    if (t->download) {
        if (CreateDirectoryW(t->local_path, NULL)) return 1;
        if (GetLastError() == ERROR_ALREADY_EXISTS) return fail(t, "already_exists", "Local directory already exists");
        return fail(t, "io_error", "Cannot create local directory");
    }
    do {
        if (stopped(t->ssh, 0)) return 0;
        t->result->remote_command_started = 1;
        rc = libssh2_sftp_mkdir(t->ssh->sftp, t->remote_path, 0700);
    } while (rc == LIBSSH2_ERROR_EAGAIN && !stopped(t->ssh, 1));
    return !rc || remote_error(t, rc);
}

static int send_file(transfer *t, HANDLE file, const item *entry) {
    uint64_t remaining = entry->size;
    if (!remote_open(t, 0, 1)) return 0;
    for (unsigned i = 0; remaining && i < BYTE_LIMIT / CHUNK; ++i) {
        DWORD size = remaining > CHUNK ? CHUNK : (DWORD)remaining;
        DWORD got;
        size_t offset = 0;
        if (stopped(t->ssh, 0)) return 0;
        if (!ReadFile(file, t->buffer, size, &got, NULL) || got != size)
            return fail(t, "io_error", "Cannot read local source file");
        while (offset < size) {
            ssize_t sent;
            if (stopped(t->ssh, 0)) return 0;
            sent = libssh2_sftp_write(t->ssh->sftp_handle, t->buffer + offset, size - offset);
            if (sent == LIBSSH2_ERROR_EAGAIN || !sent) {
                if (stopped(t->ssh, 1)) return 0;
            } else if (sent < 0) return remote_error(t, (int)sent);
            else {
                offset += (size_t)sent;
                t->result->transferred_bytes += (size_t)sent;
            }
        }
        remaining -= size;
    }
    return !remaining && remote_close(t);
}

/* Read through EOF even at the expected size. A prefix is never a successful comparison. */
static int receive_file(transfer *t, HANDLE file, const item *entry, int verify) {
    uint64_t remaining = entry->size;
    if (!remote_open(t, 0, 0)) return 0;
    for (uint64_t step = 0; step <= entry->size; ++step) {
        ssize_t got;
        DWORD count;
        do {
            if (stopped(t->ssh, 0)) return 0;
            got = libssh2_sftp_read(t->ssh->sftp_handle, t->buffer, CHUNK);
        } while (got == LIBSSH2_ERROR_EAGAIN && !stopped(t->ssh, 1));
        if (got < 0) return remote_error(t, (int)got);
        if (!got) {
            if (!remote_close(t)) return 0;
            if (remaining) return different(t, entry, "size");
            return 1;
        }
        if ((uint64_t)got > remaining) return different(t, entry, "size");
        if (verify) {
            if (!ReadFile(file, t->check, (DWORD)got, &count, NULL))
                return fail(t, "io_error", "Cannot read local file for comparison");
            if (count != (DWORD)got) return different(t, entry, "size");
            if (memcmp(t->buffer, t->check, count)) return different(t, entry, "content");
        } else {
            if (!WriteFile(file, t->buffer, (DWORD)got, &count, NULL) || count != (DWORD)got)
                return fail(t, "io_error", "Cannot write local temporary file");
            t->result->transferred_bytes += count;
        }
        remaining -= (uint64_t)got;
    }
    return different(t, entry, "size");
}

static HANDLE new_download(transfer *t) {
    const wchar_t *separator = wcsrchr(t->local_path, L'\\');
    DWORD attributes = GetFileAttributesW(t->local_path);
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        fail(t, "already_exists", "Local destination already exists");
        return INVALID_HANDLE_VALUE;
    }
    if (!separator || _snwprintf_s(t->temporary, LOCAL_CAP, _TRUNCATE, L"%.*ls.cdx-sftp-%lu-%llu.tmp",
            (int)(separator - t->local_path + 1), t->local_path, GetCurrentProcessId(), GetTickCount64()) < 0) {
        fail(t, "validation_error", "Invalid download path");
        return INVALID_HANDLE_VALUE;
    }
    HANDLE file = CreateFileW(t->temporary, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) fail(t, "io_error", "Cannot create local temporary file");
    return file;
}

/* Publish or discard the same file that was verified, without reopening by name. */
static int finish_download(transfer *t, HANDLE file, int ok) {
    FILE_DISPOSITION_INFO discard = {TRUE};
    if (ok && !stopped(t->ssh, 0)) {
        DWORD bytes = (DWORD)(wcslen(t->local_path) * sizeof(wchar_t));
        DWORD length = (DWORD)sizeof(FILE_RENAME_INFO) + bytes;
        FILE_RENAME_INFO *rename = (FILE_RENAME_INFO *)calloc(1, length);
        if (rename) {
            DWORD error;
            rename->ReplaceIfExists = FALSE;
            rename->FileNameLength = bytes;
            memcpy(rename->FileName, t->local_path, bytes);
            ok = SetFileInformationByHandle(file, FileRenameInfo, rename, length);
            error = GetLastError();
            free(rename);
            if (ok) return 1;
            fail(t, error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS ? "already_exists" : "io_error",
                 "Cannot publish local file without replacing an existing path");
        } else fail(t, "io_error", "Cannot allocate download destination");
    }
    if (!SetFileInformationByHandle(file, FileDispositionInfo, &discard, sizeof(discard)))
        t->result->cleanup_complete = 0;
    return 0;
}

static int process_file(transfer *t, const item *entry) {
    HANDLE file;
    BY_HANDLE_FILE_INFORMATION info;
    LARGE_INTEGER start = {0};
    int ok = 0;
    if (t->download) {
        file = new_download(t);
        if (file == INVALID_HANDLE_VALUE) return 0;
        if (!receive_file(t, file, entry, 0)) goto done;
        if (!FlushFileBuffers(file)) {
            fail(t, "io_error", "Cannot flush local download");
            goto done;
        }
    } else {
        file = CreateFileW(t->local_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        if (file == INVALID_HANDLE_VALUE) return fail(t, "io_error", "Cannot open local source");
    }
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) ||
        (((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow) != entry->size) {
        fail(t, "file_changed", "Local file type or size changed");
        goto done;
    }
    if (t->upload && !send_file(t, file, entry)) goto done;
    t->result->stage = "sftp_verify";
    if (!SetFilePointerEx(file, start, NULL, FILE_BEGIN)) {
        fail(t, "io_error", "Cannot rewind local file");
        goto done;
    }
    ok = receive_file(t, file, entry, 1);
done:
    if (t->download) ok = finish_download(t, file, ok);
    if (!CloseHandle(file)) {
        t->result->cleanup_complete = 0;
        if (ok) ok = fail(t, "io_error", "Cannot close local file");
    }
    if (ok) {
        ++t->result->files_verified;
        t->result->verified_bytes += (size_t)entry->size;
    }
    return ok;
}

static int copy_tree(transfer *t, const tree *source) {
    for (size_t i = 0; i < source->count; ++i) {
        const item *entry = source->entries[i];
        if (stopped(t->ssh, 0) || !paths(t, entry)) return 0;
        t->result->stage = t->upload ? "sftp_upload" : "sftp_download";
        if (!(entry->directory ? create_directory(t) : process_file(t, entry))) return 0;
    }
    return 1;
}

static int compare_trees(transfer *t) {
    t->result->stage = "sftp_verify";
    if (!t->local.count && !t->remote.count) return fail(t, "not_found", "Neither path exists");
    for (size_t i = 0; i < t->local.count || i < t->remote.count; ++i) {
        const item *local = t->local.entries[i], *remote = t->remote.entries[i];
        int order;
        if (stopped(t->ssh, 0)) return 0;
        if (i == t->remote.count) return different(t, local, "local_only");
        if (i == t->local.count) return different(t, remote, "remote_only");
        order = strcmp(local->name, remote->name);
        if (order < 0) return different(t, local, "local_only");
        if (order > 0) return different(t, remote, "remote_only");
        if (local->directory != remote->directory) return different(t, local, "type");
        if (local->size != remote->size) return different(t, local, "size");
        if (local->directory) ++t->result->directories_verified;
        else if (!t->upload && !t->download && (!paths(t, local) || !process_file(t, local))) return 0;
    }
    t->result->comparison_complete = 1;
    t->result->matches = 1;
    t->result->remote_result_known = 1;
    t->result->status = "completed";
    t->result->message = "Local and remote names, types, sizes and file bytes match";
    return 1;
}

static void free_tree(tree *list) {
    for (size_t i = 0; i < list->count; ++i) free(list->entries[i]);
}

int cdx_sftp_transfer(ssh_context *context) {
    transfer *t = (transfer *)calloc(1, sizeof(*t));
    tree *source, *other;
    int ok;
    if (!t) {
        context->result->status = "io_error";
        context->result->message = "Cannot allocate SFTP transfer buffers";
        return 0;
    }
    t->ssh = context;
    t->options = context->request->sftp;
    t->result = context->result;
    t->upload = !strcmp(t->options->operation, "upload");
    t->download = !strcmp(t->options->operation, "download");
    source = t->download ? &t->remote : &t->local;
    other = t->download ? &t->local : &t->remote;
    ok = scan(t, source) && ((!t->upload && !t->download) || copy_tree(t, source)) &&
        scan(t, other) && compare_trees(t);
    free_tree(&t->local);
    free_tree(&t->remote);
    SecureZeroMemory(t, sizeof(*t));
    free(t);
    return ok;
}
