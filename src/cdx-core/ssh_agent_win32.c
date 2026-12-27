/* libssh2 1.11.1's Windows agent transport blocks on pipe reads and probes
   Pageant first. Keep libssh2's agent protocol, but bind its I/O to the
   selected local OpenSSH pipe and to the SSH request deadline. */
#include "libssh2_priv.h"
#include "ssh_win32_internal.h"

static __declspec(thread) ssh_context *owner;

void cdx_agent_context(ssh_context *context) {
    owner = context;
}

static HANDLE agent_pipe(const char *name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES attributes,
                         DWORD disposition, DWORD flags, HANDLE template_file) {
    if (!owner || !name || strncmp(name, "\\\\.\\pipe\\", 9u) || !name[9] ||
        strpbrk(name + 9, "\\/\r\n") || stopped(owner, 0)) {
        SetLastError(ERROR_INVALID_NAME);
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileA(name, access, share, attributes, disposition, flags | FILE_FLAG_OVERLAPPED, template_file);
}

static BOOL agent_io(HANDLE pipe, void *buffer, DWORD size, DWORD *count, OVERLAPPED *overlapped, int send_data) {
    BOOL ok;
    *count = 0;
    if (!owner || !size || size > 1048576u || stopped(owner, 0)) goto failed;
    ResetEvent(overlapped->hEvent);
    ok = send_data ? WriteFile(pipe, buffer, size, count, overlapped)
                   : ReadFile(pipe, buffer, size, count, overlapped);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        for (unsigned int i = 0; i < SSH_POLLS && !stopped(owner, 0); ++i) {
            DWORD wait = WaitForSingleObject(overlapped->hEvent, 20);
            if (wait == WAIT_TIMEOUT) continue;
            if (wait == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(pipe, overlapped, count, FALSE);
                if (ok && *count) return TRUE;
            }
            break;
        }
        (void)CancelIoEx(pipe, overlapped);
        (void)GetOverlappedResult(pipe, overlapped, count, TRUE);
    }
    if (ok && *count) return TRUE;
failed:
    *count = 0;
    SetLastError(ERROR_OPERATION_ABORTED);
    return FALSE;
}

#define FindWindowA(class_name, title) NULL
#define WaitNamedPipeA(path, timeout) FALSE
#define CreateFileA agent_pipe
#define ReadFile(pipe, buffer, size, count, op) agent_io(pipe, buffer, size, count, op, 0)
#define WriteFile(pipe, buffer, size, count, op) agent_io(pipe, buffer, size, count, op, 1)
#include "agent.c"
