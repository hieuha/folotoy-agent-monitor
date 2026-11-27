// main/agent_ui.c — dark "operations console" UI: a session list, a permission
// request page, a pairing page and a small menu. All objects are created once;
// rendering only updates text, colours and visibility, so there is nothing to
// tear down while tasks are running.
//
// The panel is 240 x 320 with 30 px rounded corners, so the top and bottom rows
// are inset to stay clear of them.
#include "agent_ui.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"

#define COL_BG 0x0B0F14
#define COL_PANEL 0x161C24
#define COL_TEXT 0xE6EDF3
#define COL_MUTED 0x7D8590
#define COL_WORKING 0xF0B429
#define COL_ATTENTION 0xFF5D5D
#define COL_IDLE 0x3FB950
#define COL_LINK 0x58A6FF

#define SCREEN_W 240
#define SCREEN_H 320
#define ROW_H 36
#define ROW_PITCH 40
#define ROWS_Y 62

typedef struct {
    lv_obj_t *box;
    lv_obj_t *bar;
    lv_obj_t *name;
    lv_obj_t *detail;
    lv_obj_t *elapsed;
} row_t;

static const char *s_device_name = "";

static lv_obj_t *s_title;
static lv_obj_t *s_battery;
static lv_obj_t *s_status;

static lv_obj_t *s_page_sessions;
static row_t s_rows[AM_SLOT_COUNT];
static lv_obj_t *s_empty;

static lv_obj_t *s_page_prompt;
static lv_obj_t *s_prompt_session;
static lv_obj_t *s_prompt_tool;
static lv_obj_t *s_prompt_detail;

static lv_obj_t *s_page_pairing;
static lv_obj_t *s_passkey;

static lv_obj_t *s_page_menu;
static lv_obj_t *s_menu_rows[AM_MENU_COUNT];

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x,
                            int y, int width)
{
    lv_obj_t *label = lv_label_create(parent);

    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_pos(label, x, y);
    if (width > 0) {
        lv_obj_set_width(label, width);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    }
    lv_label_set_text(label, "");
    return label;
}

// Setting a label's text restarts its scrolling animation, and the screen is
// redrawn every second, so only touch a label whose text really changed.
static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

// A plain, non-scrolling container with no theme decoration.
static lv_obj_t *make_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color)
{
    lv_obj_t *box = lv_obj_create(parent);

    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_set_style_bg_color(box, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

static lv_obj_t *make_page(lv_obj_t *screen)
{
    return make_box(screen, 0, 56, SCREEN_W, SCREEN_H - 56, COL_BG);
}

static void set_visible(lv_obj_t *obj, bool visible)
{
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void build_sessions(lv_obj_t *screen)
{
    s_page_sessions = make_page(screen);

    for (int i = 0; i < AM_SLOT_COUNT; i++) {
        row_t *row = &s_rows[i];

        row->box = make_box(s_page_sessions, 10, ROWS_Y - 56 + i * ROW_PITCH, 220, ROW_H,
                            COL_PANEL);
        lv_obj_set_style_radius(row->box, 6, 0);
        lv_obj_set_style_clip_corner(row->box, true, 0);
        row->bar = make_box(row->box, 0, 0, 5, ROW_H, COL_IDLE);
        row->name = make_label(row->box, &lv_font_montserrat_14, COL_TEXT, 13, 2, 160);
        row->detail = make_label(row->box, &lv_font_montserrat_12, COL_MUTED, 13, 19, 200);
        // A detail wider than the row scrolls round so all of it can be read.
        lv_label_set_long_mode(row->detail, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        row->elapsed = make_label(row->box, &lv_font_montserrat_12, COL_MUTED, 0, 4, 0);
        lv_obj_align(row->elapsed, LV_ALIGN_TOP_RIGHT, -8, 4);
    }

    s_empty = make_label(s_page_sessions, &lv_font_montserrat_14, COL_MUTED, 20, 90, 200);
    lv_label_set_long_mode(s_empty, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(s_empty, LV_TEXT_ALIGN_CENTER, 0);
}

static void build_prompt(lv_obj_t *screen)
{
    lv_obj_t *hint;

    s_page_prompt = make_page(screen);
    s_prompt_session = make_label(s_page_prompt, &lv_font_montserrat_12, COL_MUTED, 16, 2, 208);
    s_prompt_tool = make_label(s_page_prompt, &lv_font_montserrat_20, COL_TEXT, 16, 18, 208);

    s_prompt_detail = make_label(s_page_prompt, &lv_font_montserrat_14, COL_TEXT, 16, 48, 208);
    lv_label_set_long_mode(s_prompt_detail, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(s_prompt_detail, 150);

    hint = make_label(s_page_prompt, &lv_font_montserrat_14, COL_IDLE, 0, 204, SCREEN_W);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(hint, "HOLD OK = ALLOW");
    hint = make_label(s_page_prompt, &lv_font_montserrat_12, COL_MUTED, 0, 226, SCREEN_W);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(hint, "DOWN = deny     UP = on computer");
}

static void build_pairing(lv_obj_t *screen)
{
    lv_obj_t *text;

    s_page_pairing = make_page(screen);
    text = make_label(s_page_pairing, &lv_font_montserrat_14, COL_MUTED, 20, 40, 200);
    lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(text, "Enter this code\non your computer");

    s_passkey = make_label(s_page_pairing, &lv_font_montserrat_20, COL_TEXT, 0, 110, SCREEN_W);
    lv_obj_set_style_text_align(s_passkey, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_passkey, 3, 0);
}

static void build_menu(lv_obj_t *screen)
{
    lv_obj_t *hint;

    s_page_menu = make_page(screen);
    for (int i = 0; i < AM_MENU_COUNT; i++) {
        s_menu_rows[i] = make_label(s_page_menu, &lv_font_montserrat_14, COL_TEXT, 16,
                                    20 + i * 40, 208);
        lv_obj_set_style_pad_all(s_menu_rows[i], 8, 0);
        lv_obj_set_style_radius(s_menu_rows[i], 6, 0);
        lv_obj_set_style_bg_color(s_menu_rows[i], lv_color_hex(COL_PANEL), 0);
    }
    hint = make_label(s_page_menu, &lv_font_montserrat_12, COL_MUTED, 0, 180, SCREEN_W);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(hint, "UP / DOWN = move     OK = select");
}

void agent_ui_create(const char *device_name)
{
    lv_obj_t *screen = lv_obj_create(NULL);

    s_device_name = device_name ? device_name : "";
    lv_obj_remove_style_all(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    // Header: title on the left, battery on the right, link status beneath.
    s_title = make_label(screen, &lv_font_montserrat_14, COL_TEXT, 34, 14, 120);
    s_battery = make_label(screen, &lv_font_montserrat_14, COL_MUTED, 0, 14, 0);
    lv_obj_align(s_battery, LV_ALIGN_TOP_RIGHT, -34, 14);
    s_status = make_label(screen, &lv_font_montserrat_12, COL_MUTED, 16, 36, 208);

    build_sessions(screen);
    build_prompt(screen);
    build_pairing(screen);
    build_menu(screen);
    lv_screen_load(screen);
}

static uint32_t state_color(am_session_state_t state)
{
    switch (state) {
    case AM_SESSION_WORKING: return COL_WORKING;
    case AM_SESSION_ATTENTION: return COL_ATTENTION;
    default: return COL_IDLE;
    }
}

static void render_header(const am_model_t *m, am_view_t view, int battery_percent)
{
    static const char *const TITLES[] = { "AGENTS", "PERMISSION", "PAIRING", "MENU" };
    uint32_t status_color = COL_MUTED;
    char text[40];

    set_text(s_title, TITLES[view]);
    lv_obj_set_style_text_color(
        s_title, lv_color_hex(view == AM_VIEW_PROMPT ? COL_ATTENTION : COL_TEXT), 0);

    if (battery_percent >= 0) {
        snprintf(text, sizeof(text), "%d%%", battery_percent);
        set_text(s_battery, text);
    } else {
        set_text(s_battery, "");
    }

    if (view == AM_VIEW_PROMPT) {
        snprintf(text, sizeof(text), "%u waiting", (unsigned)m->prompt_count);
        status_color = COL_ATTENTION;
    } else if (m->link == AM_LINK_OFFLINE) {
        snprintf(text, sizeof(text), "no link - %s", s_device_name);
    } else if (m->link == AM_LINK_CONNECTING) {
        snprintf(text, sizeof(text), "securing link...");
    } else if (m->link == AM_LINK_PAIRING) {
        snprintf(text, sizeof(text), "%s", s_device_name);
    } else if (!m->relay_alive) {
        snprintf(text, sizeof(text), "linked - relay silent");
        status_color = COL_WORKING;
    } else {
        snprintf(text, sizeof(text), "linked");
        status_color = COL_LINK;
    }
    set_text(s_status, text);
    lv_obj_set_style_text_color(s_status, lv_color_hex(status_color), 0);
}

static void render_sessions(const am_model_t *m, uint32_t now_ms)
{
    // Without a live relay the list is only the last known state; grey it out.
    bool live = m->link == AM_LINK_SECURE && m->relay_alive;
    int shown = 0;

    for (int i = 0; i < AM_SLOT_COUNT; i++) {
        const am_session_t *s = &m->sessions[i];
        row_t *row = &s_rows[i];
        char elapsed[8];

        set_visible(row->box, s->used);
        if (!s->used) continue;

        // Pack used slots upwards so the list has no gaps.
        lv_obj_set_y(row->box, ROWS_Y - 56 + shown * ROW_PITCH);
        shown++;

        lv_obj_set_style_bg_color(row->bar,
                                  lv_color_hex(live ? state_color(s->state) : COL_MUTED), 0);
        lv_obj_set_style_text_color(row->name, lv_color_hex(live ? COL_TEXT : COL_MUTED), 0);
        set_text(row->name, s->name[0] ? s->name : "session");
        set_text(row->detail, s->detail);
        am_format_elapsed(elapsed, sizeof(elapsed), now_ms - s->since_ms);
        set_text(row->elapsed, elapsed);
        lv_obj_align(row->elapsed, LV_ALIGN_TOP_RIGHT, -8, 4);
    }

    set_visible(s_empty, shown == 0);
    if (shown == 0) {
        set_text(s_empty, live ? "No active agents"
                                        : "Waiting for the relay\non your computer");
    }
}

static void render_prompt(const am_model_t *m)
{
    const am_prompt_t *p = &m->prompts[0];
    const am_session_t *s = &m->sessions[p->slot];

    set_text(s_prompt_session, s->used && s->name[0] ? s->name : "agent");
    set_text(s_prompt_tool, p->tool[0] ? p->tool : "Tool");
    set_text(s_prompt_detail, p->detail);
}

static void render_menu(const am_model_t *m)
{
    static const char *const LABELS[AM_MENU_COUNT] = {
        [AM_MENU_SOUND] = NULL,
        [AM_MENU_UNPAIR] = "Unpair (hold OK)",
        [AM_MENU_BACK] = "Back",
    };

    for (int i = 0; i < AM_MENU_COUNT; i++) {
        bool selected = (int)m->menu_item == i;

        set_text(s_menu_rows[i], i == AM_MENU_SOUND
                                              ? (m->sound_on ? "Sound: on" : "Sound: off")
                                              : LABELS[i]);
        lv_obj_set_style_bg_opa(s_menu_rows[i], selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(s_menu_rows[i],
                                    lv_color_hex(selected ? COL_TEXT : COL_MUTED), 0);
    }
}

void agent_ui_render(const am_model_t *model, uint32_t now_ms, int battery_percent)
{
    am_view_t view = am_model_view(model);

    render_header(model, view, battery_percent);
    set_visible(s_page_sessions, view == AM_VIEW_SESSIONS);
    set_visible(s_page_prompt, view == AM_VIEW_PROMPT);
    set_visible(s_page_pairing, view == AM_VIEW_PAIRING);
    set_visible(s_page_menu, view == AM_VIEW_MENU);

    switch (view) {
    case AM_VIEW_SESSIONS:
        render_sessions(model, now_ms);
        break;
    case AM_VIEW_PROMPT:
        render_prompt(model);
        break;
    case AM_VIEW_PAIRING: {
        char text[12];

        snprintf(text, sizeof(text), "%03u %03u", (unsigned)(model->passkey / 1000U),
                 (unsigned)(model->passkey % 1000U));
        set_text(s_passkey, text);
        break;
    }
    case AM_VIEW_MENU:
        render_menu(model);
        break;
    }
}
