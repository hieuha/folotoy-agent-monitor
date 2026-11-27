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

// Length of the well-formed UTF-8 sequence at p (1..4), or 0 when the bytes
// there do not form one. Overlong forms and surrogates are rejected.
static size_t utf8_sequence(const unsigned char *p, size_t available)
{
    size_t len;
    unsigned min_second = 0x80;
    unsigned max_second = 0xBF;

    if (p[0] < 0x80) return 1;
    if (p[0] >= 0xC2 && p[0] <= 0xDF) {
        len = 2;
    } else if (p[0] >= 0xE0 && p[0] <= 0xEF) {
        len = 3;
        if (p[0] == 0xE0) min_second = 0xA0;
        if (p[0] == 0xED) max_second = 0x9F;
    } else if (p[0] >= 0xF0 && p[0] <= 0xF4) {
        len = 4;
        if (p[0] == 0xF0) min_second = 0x90;
        if (p[0] == 0xF4) max_second = 0x8F;
    } else {
        return 0;
    }
    if (available < len || p[1] < min_second || p[1] > max_second) return 0;
    for (size_t i = 2; i < len; i++) {
        if ((p[i] & 0xC0) != 0x80) return 0;
    }
    return len;
}

// Copy a field into a fixed buffer. Text is cut only between characters, so
// the result is always valid UTF-8; control bytes and malformed sequences
// become '?' instead of reaching the renderer.
static void copy_text(char *dst, size_t cap, const field_t *src)
{
    const unsigned char *in = (const unsigned char *)src->ptr;
    size_t out = 0;

    for (size_t i = 0; i < src->len;) {
        size_t len = utf8_sequence(in + i, src->len - i);
        bool ok = len > 1 || (len == 1 && in[i] >= 0x20 && in[i] != 0x7f);

        if (!ok) len = 1;
        if (out + len > cap - 1) break;
        if (ok) {
            memcpy(dst + out, in + i, len);
        } else {
            dst[out] = '?';
        }
        out += len;
        i += len;
    }
    dst[out] = '\0';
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

static bool parse_kind(const field_t *f, am_item_kind_t *kind)
{
    if (f->len != 1) return false;
    switch (f->ptr[0]) {
    case AM_ITEM_NOW:
    case AM_ITEM_PROMPT:
    case AM_ITEM_REPLY:
    case AM_ITEM_RECENT:
    case AM_ITEM_FOLDER:
        *kind = (am_item_kind_t)f->ptr[0];
        return true;
    default:
        return false;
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
    case 'B':
    case 'F':
        if (n != 2 || !parse_slot(&f[1], &out->slot)) return false;
        out->type = f[0].ptr[0] == 'B' ? AM_MSG_DETAIL_BEGIN : AM_MSG_DETAIL_END;
        return true;
    case 'T':
        if (n != 4 || !parse_slot(&f[1], &out->slot) || !parse_kind(&f[2], &out->kind)) {
            return false;
        }
        copy_text(out->detail, sizeof(out->detail), &f[3]);
        out->type = AM_MSG_DETAIL_ITEM;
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

size_t am_format_detail_request(char *out, size_t cap, int slot)
{
    if (!out || cap < 5 || slot >= AM_SLOT_COUNT) return 0;
    out[0] = 'Q';
    out[1] = '\t';
    out[2] = slot < 0 ? '-' : (char)('0' + slot);
    out[3] = '\n';
    out[4] = '\0';
    return 4;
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
