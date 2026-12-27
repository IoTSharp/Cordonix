#ifndef CDX_SSH_TERMINAL_H
#define CDX_SSH_TERMINAL_H

#include <string.h>

typedef enum cdx_prompt_action {
    CDX_PROMPT_WAIT, CDX_PROMPT_READY, CDX_PROMPT_RESPOND, CDX_PROMPT_REPEATED,
    CDX_PROMPT_HOST_KEY, CDX_PROMPT_DENIED
} cdx_prompt_action;

static inline void cdx_terminal_text(char *text) {
    size_t read = 0, write = 0, length = strlen(text);
    for (; read < length; ++read) {
        unsigned char ch = (unsigned char)text[read];
        if (ch == 27u && read + 1u < length && text[read + 1u] == '[') {
            read += 2u;
            for (; read < length && !((unsigned char)text[read] >= 0x40u && (unsigned char)text[read] <= 0x7eu); ++read) { }
        } else if (ch == 27u && read + 1u < length && text[read + 1u] == ']') {
            read += 2u;
            for (; read < length && text[read] != 7 && !(text[read] == 27 && read + 1u < length && text[read+1u] == '\\'); ++read) { }
            if (read < length && text[read] == 27) ++read;
        } else if (ch == '\b') { if (write) --write; }
        else if (ch != '\r') text[write++] = (char)ch;
    }
    text[write] = 0;
}

/* A banner or an old line in a redrawn menu is not a live prompt. */
static inline int cdx_prompt_suffix(const char *text, size_t size, const char *prompt) {
    size_t length = strlen(prompt);
    if (!length) return 0;
    for (; size >= length; --size) {
        if (!memcmp(text + size - length, prompt, length)) return 1;
        if (text[size - 1u] != ' ' && text[size - 1u] != '\t') break;
    }
    return 0;
}

static inline cdx_prompt_action cdx_terminal_prompt(char *text, const char *prompt,
                                                    const char *challenge, int responded) {
    size_t size;
    cdx_terminal_text(text);
    if (strstr(text, "SSO_PERMISSION_DENIED")) return CDX_PROMPT_DENIED;
    if (strstr(text, "yes/no") || strstr(text, "continue connecting")) return CDX_PROMPT_HOST_KEY;
    /* The random readiness line may be followed by another shell prompt. */
    if (!challenge) {
        const char *marker = strstr(text, prompt);
        return marker && (marker == text || marker[-1] == '\n') && marker[strlen(prompt)] == '\n'
            ? CDX_PROMPT_READY : CDX_PROMPT_WAIT;
    }
    size = strlen(text);
    if (cdx_prompt_suffix(text, size, challenge))
        return responded ? CDX_PROMPT_REPEATED : CDX_PROMPT_RESPOND;
    return cdx_prompt_suffix(text, size, prompt) ? CDX_PROMPT_READY : CDX_PROMPT_WAIT;
}

/* The PTY can split either the decimal status or its CRLF across reads. */
static inline int cdx_terminal_result(const char *text, const char *begin, const char *end,
                                      const char **body, size_t *length, int *code) {
    const char *start = strstr(text, begin), *finish, *number;
    int value = 0;
    size_t digits = 0;
    if (!start) return 0;
    start += strlen(begin);
    if (*start == '\r') ++start;
    if (*start != '\n') return 0;
    ++start;
    finish = strstr(start, end);
    if (!finish || finish == start || finish[-1] != '\n') return 0;
    number = finish + strlen(end);
    for (; digits < 3u && *number >= '0' && *number <= '9'; ++digits, ++number)
        value = value * 10 + (*number - '0');
    if (*number == '\r') ++number;
    if (!digits || value > 255 || *number != '\n') return 0;
    --finish;
    if (finish > start && finish[-1] == '\r') --finish;
    *body = start;
    *length = (size_t)(finish - start);
    *code = value;
    return 1;
}

#endif
