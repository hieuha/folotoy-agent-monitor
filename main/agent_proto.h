// main/agent_proto.h — wire protocol between the desktop relay and the device.
//
// Pure C with no ESP-IDF or LVGL dependency so it can be host-tested.
//
// Every message is one line of UTF-8 text terminated by '\n', with fields
// separated by '\t'. The relay sanitises its text so neither byte can appear
// inside a field, and sends only characters the device fonts can draw. All
// length limits are in bytes.
//
//   relay -> device
//     H                                   heartbeat
//     X                                   forget every session and prompt
//     S <slot> <state> <name> <detail>    session upsert; state is W, A, I or E
//     P <id> <slot> <tool> <detail>       permission request awaiting a decision
//     C <id>                              permission request no longer needs one
//     B <slot>                            start of a session's detail page
//     T <slot> <kind> <text>              one item of that page
//     F <slot>                            end of the page; show it
//
//   device -> relay
//     D <id> <A|N|S>                      allow, deny, or skip (decide on the computer)
//     Q <slot>                            send the detail page of this session
//     Q -                                 the detail page was closed
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AM_LINE_MAX 240           // longest accepted line, excluding '\n'
#define AM_SLOT_COUNT 6           // sessions shown at once
#define AM_NAME_MAX 20            // session or tool name, including NUL
#define AM_DETAIL_MAX 96          // session detail, including NUL; scrolls when wide
#define AM_PROMPT_ID_MAX 10       // permission request id, including NUL
#define AM_PROMPT_DETAIL_MAX 184  // permission request detail, including NUL
#define AM_TX_MAX 24              // longest device -> relay line, including '\n' and NUL

typedef enum {
    AM_MSG_INVALID = 0,
    AM_MSG_HEARTBEAT,
    AM_MSG_RESET,
    AM_MSG_SESSION,
    AM_MSG_PROMPT,
    AM_MSG_CANCEL,
    AM_MSG_DETAIL_BEGIN,
    AM_MSG_DETAIL_ITEM,
    AM_MSG_DETAIL_END,
} am_msg_type_t;

// What a detail item describes; also its wire code.
typedef enum {
    AM_ITEM_NOW = 'N',     // what the agent is doing right now
    AM_ITEM_PROMPT = 'P',  // the user's latest prompt
    AM_ITEM_REPLY = 'R',   // the agent's last reply
    AM_ITEM_RECENT = 'H',  // an earlier tool call
    AM_ITEM_FOLDER = 'D',  // the working directory
} am_item_kind_t;

typedef enum {
    AM_SESSION_WORKING = 0,  // the agent is running
    AM_SESSION_ATTENTION,    // the agent is blocked waiting for the user
    AM_SESSION_IDLE,         // the agent finished its turn
    AM_SESSION_ENDED,        // the session closed; wire-only, never stored
} am_session_state_t;

typedef enum {
    AM_DECISION_ALLOW = 0,
    AM_DECISION_DENY,
    AM_DECISION_SKIP,
} am_decision_t;

typedef struct {
    am_msg_type_t type;
    uint8_t slot;                       // SESSION, PROMPT, DETAIL_*
    am_session_state_t state;           // SESSION
    am_item_kind_t kind;                // DETAIL_ITEM
    char id[AM_PROMPT_ID_MAX];          // PROMPT, CANCEL
    char name[AM_NAME_MAX];             // SESSION name or PROMPT tool
    char detail[AM_PROMPT_DETAIL_MAX];  // SESSION or PROMPT detail, DETAIL_ITEM text
} am_msg_t;

// Parse one line (without its terminator). Returns false and sets
// out->type = AM_MSG_INVALID for anything malformed. Over-long text fields are
// truncated at a character boundary; control bytes and malformed UTF-8 become '?'.
bool am_parse_line(const char *line, size_t len, am_msg_t *out);

// Write "D\t<id>\t<A|N|S>\n" into out. Returns the length written, or 0 when the
// id is empty or the buffer is too small.
size_t am_format_decision(char *out, size_t cap, const char *id, am_decision_t decision);

// Write "Q\t<slot>\n", or "Q\t-\n" when slot is negative (page closed). Returns
// the length written, or 0 when the slot is out of range or the buffer too small.
size_t am_format_detail_request(char *out, size_t cap, int slot);

// Reassembles lines from an arbitrary byte stream (BLE writes may split or join
// lines). A line longer than AM_LINE_MAX is discarded up to its terminator.
typedef struct {
    char buf[AM_LINE_MAX + 1];
    size_t len;
    bool overflow;
} am_line_buf_t;

typedef void (*am_line_cb_t)(const char *line, size_t len, void *ctx);

void am_line_reset(am_line_buf_t *lb);
void am_line_feed(am_line_buf_t *lb, const uint8_t *data, size_t n, am_line_cb_t cb, void *ctx);
