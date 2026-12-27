#include "ssh_client.h"
#include "sftp_tree.h"
#include "sftp_local.h"
#include "file_ops_internal.h"
#include "cdx/filesystem.h"
#include "../cdx-workspace/document_internal.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
int cdx_sftp_validate_paths(const cdx_sftp_options *);
#endif

/* SFTP v3 over ssh -s. sftp(1) batch put cannot request exclusive creation.
   Paths are length-prefixed bytes, never command syntax. */
enum { INIT = 1, VERSION = 2, OPEN = 3, CLOSE = 4, READ = 5, WRITE = 6,
       LSTAT = 7, OPENDIR = 11, READDIR = 12, MKDIR = 14, STAT = 17,
       STATUS = 101, HANDLE_REPLY = 102, DATA = 103, NAMES = 104, ATTRS = 105 };
enum { READ_ONLY = 1, CREATE_EXCLUSIVE = 2 | 8 | 32, FX_EOF = 1, CHUNK = 32768 };
typedef struct sftp_stream {
    cdx_exchange exchange;
    const cdx_sftp_options *options;
    cdx_ssh_result *result;
    cdx_sftp_tree *tree;
    unsigned char frame[262148], handle[256], check[CHUNK];
    size_t used, handle_size, position, pending, length;
    cdx_sftp_local local;
    cdx_path_char *path;
    cdx_cancel_handle cancellation;
    uint64_t deadline;
    uint32_t id;
    int op, writing, download, verify, done, missing;
} sftp_stream;

_Static_assert(sizeof(sftp_stream) <= 300u * 1024u, "OpenSSH SFTP packet and file buffers exceed 300 KiB");

static int local_error(sftp_stream *s, const char *status, const char *message) {
    s->result->status = status;
    s->result->message = message;
    s->done = 1;
    return 0;
}

static uint32_t u32(const unsigned char *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static unsigned char *put32(unsigned char *p, uint32_t n) {
    p[0] = (unsigned char)(n >> 24); p[1] = (unsigned char)(n >> 16);
    p[2] = (unsigned char)(n >> 8); p[3] = (unsigned char)n;
    return p + 4;
}

static unsigned char *put_string(unsigned char *p, const void *data, size_t size) {
    p = put32(p, (uint32_t)size);
    memcpy(p, data, size);
    return p + size;
}

/* One packet in flight. Maximum request is a 32 KiB write with a 256-byte handle. */
static int send_request(sftp_stream *s, int op) {
    const cdx_sftp_options *o = s->options;
    unsigned char *p = s->frame + 4;
    const char *stop = cdx_file_checkpoint(s->cancellation, s->deadline);
    if (stop) return local_error(s, stop, "SFTP interrupted before next packet");
    if (s->id >= 65536u) return local_error(s, "limit_exceeded", "SFTP packet budget reached");
    s->op = op;
    *p++ = (unsigned char)op;
    p = put32(p, op == INIT ? 3u : ++s->id);
    if (op == OPEN || op == STAT || op == LSTAT || op == OPENDIR || op == MKDIR) {
        const char *path = s->tree ? s->tree->remote_path : o->path;
        p = put_string(p, path, strlen(path));
        if (op == MKDIR) { p = put32(p, 4u); p = put32(p, 0700u); }
        if (op == OPEN) {
            p = put32(p, s->writing ? CREATE_EXCLUSIVE : READ_ONLY);
            p = put32(p, s->writing ? 4u : 0u);
            if (s->writing) p = put32(p, 0600u);
        }
    } else if (op != INIT) {
        p = put_string(p, s->handle, s->handle_size);
        if (op == READ || op == WRITE) {
            uint64_t offset = o->offset + s->position;
            p = put32(p, (uint32_t)(offset >> 32));
            p = put32(p, (uint32_t)offset);
            s->pending = s->length - s->position;
            if (s->pending > CHUNK) s->pending = CHUNK;
            if (op == WRITE && o->local_path) {
                p = put32(p, (uint32_t)s->pending);
                if (!cdx_sftp_local_read(&s->local, p, s->pending))
                    return local_error(s, "io_error", "Cannot read the next local upload block");
                p += s->pending;
            } else if (op == WRITE) {
                p = put_string(p, o->data + s->position, s->pending);
            } else {
                /* A whole-file read must also observe EOF at the expected length. */
                if (!s->pending) s->pending = 1;
                p = put32(p, (uint32_t)s->pending);
            }
        }
    }
    s->used = 0;
    s->exchange.data = s->frame;
    s->exchange.size = (size_t)(p - s->frame);
    put32(s->frame, (uint32_t)(s->exchange.size - 4u));
    return 1;
}

static int finish(sftp_stream *s, const char *status, const char *message) {
    s->result->status = status;
    s->result->message = message;
    s->result->remote_result_known = 1;
    s->done = 1;
    return 0;
}

static int difference(sftp_stream *s, const char *kind) {
    s->result->difference = kind;
    const char *relative = ".";
    if (s->tree) {
        cdx_sftp_tree *t = s->tree;
        relative = (t->download ? t->remote.items : t->local.items)[t->index].name;
    }
    memcpy(s->result->difference_path, relative, strlen(relative) + 1u);
    s->result->comparison_complete = 1;
    return finish(s, "mismatch", "File contents or metadata differ");
}

static int open_source(sftp_stream *s, const cdx_path_char *path) {
    uint64_t size = 0;
    const char *error = cdx_sftp_local_open(&s->local, path, 0, &size);
    if (error) {
        if (!s->tree && s->verify && !strcmp(error, "not_found")) { s->missing = 1; return 1; }
        return local_error(s, error, "Cannot open a regular local source. Directories require recursive=true");
    }
    if (size > CDX_BINARY_MAX_BYTES) return local_error(s, "too_large", "OpenSSH path transfers are limited to 64 MiB");
    if (s->tree && size != s->length) return local_error(s, "file_changed", "Local size changed after enumeration");
    s->length = (size_t)size;
    return 1;
}

static int finish_local(sftp_stream *s) {
    cdx_ssh_result *r = s->result;
    const char *stop = cdx_file_checkpoint(s->cancellation, s->deadline);
    const char *error = cdx_sftp_local_close(&s->local, !stop, &r->cleanup_complete);
    if (error || stop) {
        r->stage = s->download ? "local_publish" : "local_verify";
        r->comparison_complete = r->matches = 0;
        if (!s->tree) r->files_verified = r->verified_bytes = 0;
        return finish(s, stop ? stop : error, s->download ? "Cannot publish the verified download to a new path" :
                      "Local source verification could not be completed");
    }
    return 1;
}

static int tree_next(sftp_stream *s) {
    cdx_sftp_tree *t = s->tree;
    cdx_ssh_result *r = s->result;
    /* Local-only steps (mkdir or skipping a directory during comparison) can
       advance without another packet. Both lists include their root. */
    for (unsigned int i = 0; i < CDX_TREE_LIMIT + 3u && cdx_tree_live(t); ++i) {
        cdx_tree_list *list = t->scanning || t->download ? &t->remote : &t->local;
        const cdx_tree_item *item;
        if (t->index >= list->count) {
            if (t->upload && !t->scanning) {
                t->scanning = 1;
                t->index = 0;
                continue;
            }
            if (t->scanning && t->download) {
                t->scanning = 0;
                t->index = 0;
                continue;
            }
            if (t->download && !cdx_tree_scan_local(t)) return 0;
            if (t->scanning || t->download) {
                if (!cdx_tree_compare(t)) return 0;
                if (!t->upload && !t->download) {
                    t->scanning = 0;
                    t->index = 0;
                    continue;
                }
            }
            r->comparison_complete = r->matches = 1;
            return finish(s, "completed", "Directory structure and file contents verified");
        }
        item = &list->items[t->index];
        if (!cdx_tree_select(t, item)) return 0;
        if (t->scanning) {
            r->stage = "sftp_list";
            return send_request(s, LSTAT);
        }
        r->stage = t->upload ? "sftp_upload" : t->download ? "sftp_download" : "sftp_verify";
        if (item->directory) {
            if (t->upload) return send_request(s, MKDIR);
            if (t->download && !cdx_tree_mkdir(t)) return 0;
            ++t->index;
            continue;
        }
        s->position = 0;
        s->writing = t->upload;
        s->verify = !t->upload && !t->download;
        s->length = (size_t)item->size;
        if (!t->download && !open_source(s, t->path)) return 0;
        return send_request(s, t->upload ? OPEN : LSTAT);
    }
    return 0;
}

/* Read one SSH string from an untrusted NAME packet, without a NUL terminator. */
static int take_string(const unsigned char **p, size_t *n, const char **value, size_t *length) {
    if (*n < 4u) return 0;
    *length = u32(*p);
    if (*length > *n - 4u) return 0;
    *value = (const char *)*p + 4;
    *p += *length + 4u;
    *n -= *length + 4u;
    return 1;
}

static int directory_names(sftp_stream *s, const unsigned char *p, size_t n) {
    uint32_t count;
    if (n < 4u || !(count = u32(p)) || count > CDX_FS_MAX_ENTRIES + 2u) return 0;
    p += 4; n -= 4;
    for (uint32_t i = 0; i < count; ++i) {
        const char *name, *discard;
        size_t size, ignored, fields;
        uint32_t flags;
        if (!cdx_tree_live(s->tree) || !take_string(&p, &n, &name, &size) ||
            !take_string(&p, &n, &discard, &ignored) || n < 4u) return 0;
        flags = u32(p);
        if (flags & ~0x8000000fu) return 0;
        fields = 4u + ((flags & 1u) ? 8u : 0u) + ((flags & 2u) ? 8u : 0u) +
            ((flags & 4u) ? 4u : 0u) + ((flags & 8u) ? 8u : 0u);
        if (n < fields) return 0;
        p += fields; n -= fields;
        if (flags & 0x80000000u) {
            uint32_t extensions;
            if (n < 4u || (extensions = u32(p)) > 64u) return 0;
            p += 4; n -= 4;
            for (uint32_t j = 0; j < extensions; ++j)
                if (!take_string(&p, &n, &discard, &ignored) || !take_string(&p, &n, &discard, &ignored)) return 0;
        }
        if ((size == 1u && *name == '.') || (size == 2u && !memcmp(name, "..", 2))) continue;
        if (!cdx_tree_child(s->tree, name, size)) return 0;
    }
    return !n && send_request(s, READDIR);
}

static int attributes(sftp_stream *s, const unsigned char *p, size_t n) {
    cdx_ssh_result *r = s->result;
    uint32_t flags;
    if (n < 4) return 0;
    flags = u32(p); p += 4; n -= 4;
    if (flags & 1u) {
        if (n < 8) return 0;
        r->file_size = (uint64_t)u32(p) << 32 | u32(p + 4);
        p += 8; n -= 8;
    }
    if (flags & 2u) {
        if (n < 8) return 0;
        p += 8; n -= 8;
    }
    if (flags & 4u) {
        if (n < 4) return 0;
        r->file_permissions = u32(p);
    }
    r->file_attribute_flags = flags;
    if (s->op == STAT) return finish(s, "completed", "SFTP attributes received");
    if (s->tree && s->tree->scanning) {
        cdx_sftp_tree *tree = s->tree;
        if (!(flags & 4u) || (!(flags & 1u) && (r->file_permissions & 0170000u) == 0100000u)) return 0;
        if (!cdx_tree_remote_info(tree, r->file_permissions, r->file_size)) return 0;
        if (tree->remote.items[tree->index].directory) {
            tree->child_start = tree->remote.count;
            return send_request(s, OPENDIR);
        }
        ++tree->index;
        return tree_next(s);
    }
    if ((flags & 5u) != 5u || (r->file_permissions & 0170000u) != 0100000u)
        return finish(s, "not_supported", "OpenSSH path transfers require a regular file with size and permissions");
    if (s->missing) return difference(s, "remote_only");
    if (r->file_size > CDX_BINARY_MAX_BYTES)
        return finish(s, "too_large", "OpenSSH path transfers are limited to 64 MiB");
    if (s->tree && r->file_size != s->length) return difference(s, "size");
    if (s->download && !s->verify) {
        s->length = (size_t)r->file_size;
        const cdx_path_char *path = s->tree ? s->tree->path : s->path;
        const char *error = cdx_sftp_local_open(&s->local, path, 1, NULL);
        if (error) return finish(s, error, "Cannot create a new local download");
    } else if (r->file_size != s->length) return difference(s, "size");
    return send_request(s, OPEN);
}

static int handle_reply(sftp_stream *s, int type, const unsigned char *p, size_t n) {
    const cdx_sftp_options *o = s->options;
    cdx_ssh_result *r = s->result;
    if (s->op == INIT) {
        if (type != VERSION || n < 4 || u32(p) != 3) return 0;
        r->target_authenticated = r->target_host_key_verified = 1;
        r->remote_command_started = 1;
        if (s->tree) return tree_next(s);
        if (!strcmp(o->operation, "stat")) return send_request(s, STAT);
        return send_request(s, o->local_path && !s->writing ? LSTAT : OPEN);
    }
    if (n < 4 || u32(p) != s->id) return 0;
    p += 4; n -= 4;
    if (type == STATUS) {
        uint32_t code;
        if (n < 4) return 0;
        code = u32(p);
        if (s->op == READDIR && code == FX_EOF)
            return cdx_tree_end_directory(s->tree) && send_request(s, CLOSE);
        if (s->op == READ && code == FX_EOF) {
            if (o->local_path && s->position != s->length) return difference(s, "size");
            return send_request(s, CLOSE);
        }
        if (code) {
            r->sftp_error = code;
            if (code == 2 && s->op == LSTAT && s->tree && s->tree->scanning &&
                !s->tree->index && !strcmp(o->operation, "compare")) {
                if (!s->tree->local.count) return finish(s, "not_found", "Neither directory exists");
                return difference(s, "local_only");
            }
            if (code == 2 && s->op == LSTAT && !s->tree && !strcmp(o->operation, "compare"))
                return s->missing ? finish(s, "not_found", "Neither file exists") : difference(s, "local_only");
            return finish(s, "sftp_error", "SFTP server rejected the request");
        }
        if (s->op == MKDIR || (s->op == CLOSE && s->tree && s->tree->scanning)) {
            ++s->tree->index;
            return tree_next(s);
        }
        if (s->op == WRITE) {
            s->position += s->pending;
            r->transferred_bytes += s->pending;
            return send_request(s, s->position == s->length ? CLOSE : WRITE);
        }
        if (s->op != CLOSE) return 0;
        if (o->local_path) {
            if (!s->verify) {
                if (!cdx_sftp_local_rewind(&s->local, s->length))
                    return finish(s, "io_error", "Cannot flush or rewind file for SFTP verification");
                r->stage = "sftp_verify";
                s->writing = 0;
                s->verify = 1;
                s->position = 0;
                return send_request(s, LSTAT);
            }
            /* Single downloads wait for the child to finish before publication. */
            if ((s->tree || !s->download) && !finish_local(s)) return 0;
            if (s->tree) {
                cdx_sftp_tree *tree = s->tree;
                ++r->files_verified;
                r->verified_bytes += s->length;
                ++tree->index;
                return tree_next(s);
            }
            r->files_verified = 1;
            r->verified_bytes = s->length;
            r->comparison_complete = r->matches = 1;
        }
        return finish(s, "completed", "SFTP operation completed");
    }
    if (type == NAMES && s->op == READDIR) return directory_names(s, p, n);
    if (type == ATTRS && (s->op == STAT || s->op == LSTAT)) return attributes(s, p, n);
    if (n < 4 || u32(p) != n - 4u) return 0;
    p += 4; n -= 4;
    if (type == HANDLE_REPLY && (s->op == OPEN || s->op == OPENDIR) && n <= sizeof(s->handle)) {
        memcpy(s->handle, p, n);
        s->handle_size = n;
        if (s->op == OPENDIR) return send_request(s, READDIR);
        return send_request(s, s->writing ? (s->length ? WRITE : CLOSE) : READ);
    }
    if (type != DATA || s->op != READ || !n || n > s->pending) return 0;
    if (n > s->length - s->position) return difference(s, "size");
    if (s->verify) {
        if (!cdx_sftp_local_read(&s->local, s->check, n))
            return local_error(s, "io_error", "Cannot read local block for verification");
        if (memcmp(s->check, p, n)) return difference(s, "content");
    } else {
        if (o->local_path) {
            if (!cdx_sftp_local_write(&s->local, p, n))
                return local_error(s, "io_error", "Cannot write temporary download block");
        } else memcpy(r->stdout_data + s->position, p, n);
        r->transferred_bytes += n;
        if (!o->local_path) r->stdout_size += n;
    }
    s->position += n;
    return send_request(s, !o->local_path && s->position == s->length ? CLOSE : READ);
}

static int receive_frame(cdx_exchange *exchange, const unsigned char *data, size_t n) {
    sftp_stream *s = (sftp_stream *)exchange;
    size_t length;
    if (n > sizeof(s->frame) - s->used) return 0;
    memcpy(s->frame + s->used, data, n);
    s->used += n;
    if (s->used < 4u) return 1;
    length = u32(s->frame);
    if (length < 5u || length > sizeof(s->frame) - 4u || s->used > length + 4u) return 0;
    if (s->used < length + 4u) return 1;
    int more = handle_reply(s, s->frame[4], s->frame + 5, length - 1u);
    if (!more && s->tree && strcmp(s->result->status, "sftp_protocol_error")) s->done = 1;
    return more;
}

static int unsafe_path(const char *path) {
    return !path || !*path || strlen(path) > 4096u || strpbrk(path, "\r\n") ||
        strchr(path, 96) || strstr(path, "$(") || strstr(path, "$" "{");
}

static int prepare_stream(sftp_stream *s, const cdx_ssh_request *request) {
    cdx_cancel_handle cancel = request->cancellation;
    const cdx_sftp_options *o = s->options;
    cdx_ssh_result *r = s->result;
    const char *action = o->operation;
    cdx_path_char *raw;
    r->message = "Invalid OpenSSH SFTP action or path. Writes require allow_write=true";
    if (!action || unsafe_path(o->path)) return 0;
    s->writing = !strcmp(action, "upload") || !strcmp(action, "write");
    s->download = !strcmp(action, "download");
    if ((s->writing || s->download) && !o->allow_write) return 0;
    if (o->recursive && !o->local_path) return 0;
    if (o->local_path) {
        if ((strcmp(action, "compare") && strcmp(action, "upload") && !s->download) ||
            o->offset || o->read_bytes || o->data || o->data_size) return 0;
#ifdef _WIN32
        if (!cdx_sftp_validate_paths(o)) return 0;
#else
        if (o->local_path[0] != '/' || unsafe_path(o->local_path)) return 0;
#endif
        raw = cdx_ssh_path(o->local_path);
        if (!raw) return 0;
        if (cdx_fs_normalize_path(raw, cancel, &s->path, NULL) != CDX_FS_OK) { free(raw); return 0; }
        free(raw);
        s->verify = !strcmp(action, "compare");
        if (o->recursive) {
            s->tree = malloc(sizeof(*s->tree));
            if (!s->tree) { r->status = "execution_error"; r->message = "Cannot allocate directory lists"; return 0; }
            if (!cdx_tree_start(s->tree, request, r, s->deadline)) return 0;
        } else if (!s->download && !open_source(s, s->path)) return 0;
    } else if (!strcmp(action, "read")) {
        if (!o->read_bytes || o->read_bytes > CDX_SSH_MAX_OUTPUT || o->offset > 9007199254740991ull) return 0;
        s->length = o->read_bytes;
        r->stdout_data = calloc(s->length + 1u, 1);
        if (!r->stdout_data) return 0;
    } else if (!strcmp(action, "write")) {
        if (o->offset || o->data_size > CDX_SSH_MAX_SCRIPT || (o->data_size && !o->data)) return 0;
        s->length = o->data_size;
    } else if (strcmp(action, "stat")) return 0;
    s->exchange.receive = receive_frame;
    return send_request(s, INIT);
}

void cdx_openssh_sftp(const cdx_ssh_request *request, const char *const *args, size_t count,
                      cdx_exec_request *process, cdx_ssh_result *result) {
    uint64_t started = cdx_file_clock_ms(), deadline = started + request->timeout_ms, now;
    sftp_stream *s = calloc(1, sizeof(*s));
    cdx_exec_result client;
    if (!s) { result->status = "execution_error"; result->message = "Cannot allocate SFTP stream"; return; }
    s->options = request->sftp;
    s->result = result;
    s->deadline = deadline;
    s->cancellation = request->cancellation;
    if (request->require_root || (request->script && *request->script) ||
        s->options->read_bytes > request->output_limit_bytes ||
        !prepare_stream(s, request)) goto done;
    now = cdx_file_clock_ms();
    if (now >= deadline) { result->status = "timed_out"; result->message = "SFTP deadline reached"; goto done; }
    process->timeout_ms = (uint32_t)(deadline - now);
    result->stage = "sftp";
    result->status = "sftp_protocol_error";
    result->message = "Missing or malformed SFTP v3 reply";
    cdx_result_init(&client);
    cdx_openssh_run(args, count, process, &client, &s->exchange);
    result->cleanup_complete = result->cleanup_complete && client.cleanup_complete;
    result->stderr_data = client.stderr_bytes.data;
    result->stderr_size = client.stderr_bytes.size;
    client.stderr_bytes.data = NULL;
    if (client.status == CDX_COMPLETED || client.status == CDX_FAILED) {
        result->client_exit_known = client.exit_code_known;
        result->client_exit_code = client.exit_code;
    }
    /* A subsystem can close without an SSH exit-status request. A matching
       final SFTP reply (including CLOSE for a successful transfer) is conclusive. */
    if (client.status != CDX_COMPLETED && !(client.status == CDX_FAILED && s->done)) {
        result->status = client.status == CDX_FAILED ? "openssh_error" : cdx_status_name(client.status);
        result->message = "OpenSSH SFTP client did not exit successfully";
        result->error_kind = cdx_openssh_diagnostic(result->stderr_data);
        if (!result->target_authenticated) result->stage = "openssh";
        result->comparison_complete = result->matches = 0;
    } else if (!s->tree && s->done && s->download && result->matches) {
        (void)finish_local(s);
    }
    cdx_result_free(&client);
done:
    (void)cdx_sftp_local_close(&s->local, 0, &result->cleanup_complete);
    result->elapsed_ms = cdx_file_clock_ms() - started;
    free(s->path);
    cdx_tree_free(s->tree);
    free(s);
}
