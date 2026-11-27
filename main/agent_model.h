// main/agent_model.h — application state for the agent monitor.
//
// Pure C with no ESP-IDF or LVGL dependency so it can be host-tested. The model
// is owned by a single task: every function takes the current time and returns
// the side effects the caller must carry out (redraw, sound, BLE reply...).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "agent_proto.h"

#define AM_PROMPT_QUEUE_MAX 4
#define AM_DETAIL_ITEMS_MAX 8  // items on a session's detail page

// The relay sends a heartbeat every 5 s; treat it as gone after three misses.
#define AM_RELAY_TIMEOUT_MS 15000U
// Dim the backlight after this long without a key press or an alert.
#define AM_DIM_AFTER_MS 30000U
// A detail page is for reading, so it stays lit (and open) longer.
#define AM_DETAIL_DIM_AFTER_MS 120000U
// Ignore keys briefly after a permission request appears, so a press aimed at
// the previous screen cannot answer it.
#define AM_PROMPT_GUARD_MS 700U
// Holding UP or DOWN on a detail page keeps scrolling: after this delay, one
// step per interval, for at most the limit (in case a release goes missing).
#define AM_REPEAT_DELAY_MS 350U
#define AM_REPEAT_INTERVAL_MS 110U
#define AM_REPEAT_LIMIT_MS 15000U

typedef enum {
    AM_LINK_OFFLINE = 0,  // advertising, nobody connected
    AM_LINK_CONNECTING,   // connected but not yet encrypted
    AM_LINK_PAIRING,      // showing a passkey for the computer to enter
    AM_LINK_SECURE,       // encrypted and authenticated
} am_link_t;

typedef enum {
    AM_LINK_EV_CONNECTED = 0,
    AM_LINK_EV_PASSKEY,
    AM_LINK_EV_SECURE,
    AM_LINK_EV_DISCONNECTED,
} am_link_event_t;

typedef enum {
    AM_VIEW_SESSIONS = 0,
    AM_VIEW_PROMPT,
    AM_VIEW_PAIRING,
    AM_VIEW_MENU,
    AM_VIEW_DETAIL,
} am_view_t;

typedef enum { AM_KEY_UP = 0, AM_KEY_DOWN, AM_KEY_OK } am_key_t;

typedef enum {
    AM_PRESS_DOWN = 0,  // contact made: wakes the screen, and moves or scrolls at once
    AM_PRESS_CLICK,     // a short press, known only some 0.3 s after release
    AM_PRESS_LONG,
    AM_PRESS_RELEASE,
} am_press_t;

typedef enum {
    AM_MENU_SOUND = 0,
    AM_MENU_UNPAIR,
    AM_MENU_BACK,
    AM_MENU_COUNT,
} am_menu_item_t;

typedef enum {
    AM_BEEP_NONE = 0,
    AM_BEEP_DONE,       // an agent finished its turn
    AM_BEEP_ATTENTION,  // an agent is waiting for the user
    AM_BEEP_PROMPT,     // a permission request needs a decision
} am_beep_t;

typedef struct {
    bool used;
    am_session_state_t state;
    uint32_t since_ms;  // when the session entered its current state
    char name[AM_NAME_MAX];
    char detail[AM_DETAIL_MAX];
} am_session_t;

typedef struct {
    uint8_t slot;
    char id[AM_PROMPT_ID_MAX];
    char tool[AM_NAME_MAX];
    char detail[AM_PROMPT_DETAIL_MAX];
} am_prompt_t;

typedef struct {
    am_item_kind_t kind;
    char text[AM_PROMPT_DETAIL_MAX];
} am_detail_item_t;

typedef struct {
    size_t count;
    am_detail_item_t items[AM_DETAIL_ITEMS_MAX];
} am_detail_t;

typedef struct {
    am_session_t sessions[AM_SLOT_COUNT];
    am_prompt_t prompts[AM_PROMPT_QUEUE_MAX];  // FIFO, index 0 is on screen
    size_t prompt_count;
    uint32_t prompt_since_ms;  // when prompts[0] reached the front

    am_link_t link;
    uint32_t passkey;
    bool relay_alive;
    uint32_t last_rx_ms;

    bool menu_open;
    am_menu_item_t menu_item;
    bool sound_on;

    uint8_t selected;       // slot highlighted in the session list
    bool detail_open;
    uint8_t detail_slot;
    bool detail_loaded;     // false until the relay has delivered a page
    am_detail_t detail;     // the page on screen
    am_detail_t incoming;   // the page being received; shown once complete

    bool key_held;          // UP or DOWN is down and may repeat
    am_key_t held_key;
    uint32_t held_since_ms;
    uint32_t repeat_ms;     // when the held key last scrolled

    bool dimmed;
    bool swallow_key;  // the press that woke the screen must not also act
    uint32_t last_activity_ms;
} am_model_t;

typedef struct {
    bool redraw;
    bool backlight;      // model->dimmed changed
    bool unpair;         // delete the bond and drop the link
    bool save_settings;  // model->sound_on changed
    int scroll;          // detail page: -1 = towards the top, +1 = towards the end
    bool scroll_reset;   // detail page: jump back to the top
    am_beep_t beep;
    size_t tx_len;       // > 0: send tx to the relay
    char tx[AM_TX_MAX];
} am_effects_t;

void am_model_init(am_model_t *m, uint32_t now_ms, bool sound_on);

am_effects_t am_model_on_line(am_model_t *m, const char *line, size_t len, uint32_t now_ms);
am_effects_t am_model_on_key(am_model_t *m, am_key_t key, am_press_t press, uint32_t now_ms);
am_effects_t am_model_on_link(am_model_t *m, am_link_event_t ev, uint32_t passkey,
                              uint32_t now_ms);
am_effects_t am_model_on_tick(am_model_t *m, uint32_t now_ms);

am_view_t am_model_view(const am_model_t *m);
size_t am_model_session_count(const am_model_t *m);

// Compact elapsed time for a list row: "45s", "12m", "3h", "2d".
void am_format_elapsed(char *out, size_t cap, uint32_t elapsed_ms);
