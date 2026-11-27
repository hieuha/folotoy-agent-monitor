// main/agent_proto.c — relay/device wire protocol parsing and formatting.
#include "agent_proto.h"

#include <string.h>

#define AM_FIELD_MAX 5

typedef struct {
    const char *ptr;
    size_t len;
} field_t;

// Split on '\t'. The last field keeps any further tabs so a detail can never
// be mistaken for extra fields.
static size_t split_fields(const char *line, size_t len, field_t *fields, size_t max)
{
    size_t count = 0;
    size_t start = 0;

    for (size_t i = 0; i <= len; i++) {
        if (i < len && (line[i] != '\t' || count + 1 == max)) continue;
        fields[count].ptr = line + start;
        fields[count].len = i - start;
        count++;
        start = i + 1;
        if (count == max) break;
    }
    return count;
}

// Copy a field into a fixed buffer, truncating and replacing anything the
// device font cannot draw.
static void copy_text(char *dst, size_t cap, const field_t *src)
{
    size_t n = src->len < cap - 1 ? src->len : cap - 1;

    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)src->ptr[i];
        dst[i] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
    }
    dst[n] = '\0';
}

static bool parse_slot(const field_t *f, uint8_t *slot)
{
    if (f->len != 1 || f->ptr[0] < '0' || f->ptr[0] >= '0' + AM_SLOT_COUNT) return false;
    *slot = (uint8_t)(f->ptr[0] - '0');
    return true;
}

static bool parse_state(const field_t *f, am_session_state_t *state)
{
    if (f->len != 1) return false;
    switch (f->ptr[0]) {
    case 'W': *state = AM_SESSION_WORKING; return true;
    case 'A': *state = AM_SESSION_ATTENTION; return true;
    case 'I': *state = AM_SESSION_IDLE; return true;
    case 'E': *state = AM_SESSION_ENDED; return true;
    default: return false;
    }
}

// Ids are echoed back to the relay, so accept only a strict alphanumeric token.
static bool parse_id(const field_t *f, char *id)
{
    if (f->len == 0 || f->len >= AM_PROMPT_ID_MAX) return false;
    for (size_t i = 0; i < f->len; i++) {
        char c = f->ptr[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!ok) return false;
        id[i] = c;
    }
    id[f->len] = '\0';
    return true;
}

bool am_parse_line(const char *line, size_t len, am_msg_t *out)
{
    field_t f[AM_FIELD_MAX];
    size_t n;

    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!line || len == 0 || len > AM_LINE_MAX) return false;

    n = split_fields(line, len, f, AM_FIELD_MAX);
    if (f[0].len != 1) return false;

    switch (f[0].ptr[0]) {
    case 'H':
        if (n != 1) return false;
        out->type = AM_MSG_HEARTBEAT;
        return true;
    case 'X':
        if (n != 1) return false;
        out->type = AM_MSG_RESET;
        return true;
    case 'S':
        if (n != 5 || !parse_slot(&f[1], &out->slot) || !parse_state(&f[2], &out->state)) {
            return false;
        }
        copy_text(out->name, sizeof(out->name), &f[3]);
        copy_text(out->detail, AM_DETAIL_MAX, &f[4]);
        out->type = AM_MSG_SESSION;
        return true;
    case 'P':
        if (n != 5 || !parse_id(&f[1], out->id) || !parse_slot(&f[2], &out->slot)) {
            return false;
        }
        copy_text(out->name, sizeof(out->name), &f[3]);
        copy_text(out->detail, sizeof(out->detail), &f[4]);
        out->type = AM_MSG_PROMPT;
        return true;
    case 'C':
        if (n != 2 || !parse_id(&f[1], out->id)) return false;
        out->type = AM_MSG_CANCEL;
        return true;
    default:
        return false;
    }
}

size_t am_format_decision(char *out, size_t cap, const char *id, am_decision_t decision)
{
    static const char CODES[] = { 'A', 'N', 'S' };
    size_t id_len;

    if (!out || !id || (unsigned)decision >= sizeof(CODES)) return 0;
    id_len = strlen(id);
    if (id_len == 0 || id_len >= AM_PROMPT_ID_MAX || cap < id_len + 6) return 0;

    out[0] = 'D';
    out[1] = '\t';
    memcpy(out + 2, id, id_len);
    out[2 + id_len] = '\t';
    out[3 + id_len] = CODES[decision];
    out[4 + id_len] = '\n';
    out[5 + id_len] = '\0';
    return id_len + 5;
}

void am_line_reset(am_line_buf_t *lb)
{
    lb->len = 0;
    lb->overflow = false;
}

void am_line_feed(am_line_buf_t *lb, const uint8_t *data, size_t n, am_line_cb_t cb, void *ctx)
{
    for (size_t i = 0; i < n; i++) {
        char c = (char)data[i];

        if (c == '\n') {
            if (!lb->overflow && lb->len > 0) {
                lb->buf[lb->len] = '\0';
                cb(lb->buf, lb->len, ctx);
            }
            am_line_reset(lb);
        } else if (lb->overflow) {
            // Keep discarding until the terminator resynchronises the stream.
        } else if (lb->len >= AM_LINE_MAX) {
            lb->overflow = true;
        } else if (c != '\r') {
            lb->buf[lb->len++] = c;
        }
    }
}
