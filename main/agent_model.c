// main/agent_model.c — agent monitor state machine. See agent_model.h.
#include "agent_model.h"

#include <stdio.h>
#include <string.h>

// Louder alerts replace quieter ones raised by the same event.
static void raise_beep(const am_model_t *m, am_effects_t *fx, am_beep_t beep)
{
    if (m->sound_on && beep > fx->beep) fx->beep = beep;
}

static void wake(am_model_t *m, am_effects_t *fx, uint32_t now_ms)
{
    m->last_activity_ms = now_ms;
    if (m->dimmed) {
        m->dimmed = false;
        fx->backlight = true;
        fx->redraw = true;
    }
}

static void clear_prompts(am_model_t *m)
{
    m->prompt_count = 0;
}

static void remove_prompt(am_model_t *m, size_t index, uint32_t now_ms)
{
    if (index >= m->prompt_count) return;
    memmove(&m->prompts[index], &m->prompts[index + 1],
            (m->prompt_count - index - 1) * sizeof(m->prompts[0]));
    m->prompt_count--;
    // Whatever is now at the front has only just appeared to the user.
    if (index == 0) m->prompt_since_ms = now_ms;
}

static void close_detail(am_model_t *m, am_effects_t *fx, bool tell_relay)
{
    if (!m->detail_open) return;
    m->detail_open = false;
    // Without this the relay would keep sending a page nobody is reading.
    if (tell_relay && fx->tx_len == 0) {
        fx->tx_len = am_format_detail_request(fx->tx, sizeof(fx->tx), -1);
    }
    fx->redraw = true;
}

// Keep the highlight on a session that exists.
static void normalise_selection(am_model_t *m)
{
    if (m->sessions[m->selected].used) return;
    for (uint8_t i = 0; i < AM_SLOT_COUNT; i++) {
        if (m->sessions[i].used) {
            m->selected = i;
            return;
        }
    }
    m->selected = 0;
}

static void move_selection(am_model_t *m, int step)
{
    for (int i = 1; i <= AM_SLOT_COUNT; i++) {
        uint8_t slot = (uint8_t)((m->selected + AM_SLOT_COUNT + step * i) % AM_SLOT_COUNT);
        if (m->sessions[slot].used) {
            m->selected = slot;
            return;
        }
    }
}

static void send_decision(am_effects_t *fx, const char *id, am_decision_t decision)
{
    fx->tx_len = am_format_decision(fx->tx, sizeof(fx->tx), id, decision);
}

void am_model_init(am_model_t *m, uint32_t now_ms, bool sound_on)
{
    memset(m, 0, sizeof(*m));
    m->sound_on = sound_on;
    m->last_activity_ms = now_ms;
}

am_view_t am_model_view(const am_model_t *m)
{
    if (m->link == AM_LINK_PAIRING) return AM_VIEW_PAIRING;
    if (m->prompt_count > 0 && m->link == AM_LINK_SECURE) return AM_VIEW_PROMPT;
    if (m->detail_open) return AM_VIEW_DETAIL;
    if (m->menu_open) return AM_VIEW_MENU;
    return AM_VIEW_SESSIONS;
}

size_t am_model_session_count(const am_model_t *m)
{
    size_t count = 0;

    for (size_t i = 0; i < AM_SLOT_COUNT; i++) {
        if (m->sessions[i].used) count++;
    }
    return count;
}

static void apply_session(am_model_t *m, const am_msg_t *msg, am_effects_t *fx, uint32_t now_ms)
{
    am_session_t *s = &m->sessions[msg->slot];

    if (msg->state == AM_SESSION_ENDED) {
        s->used = false;
        if (m->detail_slot == msg->slot) close_detail(m, fx, true);
        normalise_selection(m);
        // A closed session can no longer use a decision.
        for (size_t i = m->prompt_count; i-- > 0;) {
            if (m->prompts[i].slot == msg->slot) remove_prompt(m, i, now_ms);
        }
        return;
    }

    bool was_used = s->used;
    am_session_state_t previous = s->state;

    if (!was_used || previous != msg->state) s->since_ms = now_ms;
    s->used = true;
    s->state = msg->state;
    memcpy(s->name, msg->name, sizeof(s->name));
    memcpy(s->detail, msg->detail, sizeof(s->detail));
    normalise_selection(m);

    if (was_used && previous == msg->state) return;
    if (msg->state == AM_SESSION_ATTENTION) {
        // A pending permission request already made its own, louder alert.
        if (m->prompt_count == 0) raise_beep(m, fx, AM_BEEP_ATTENTION);
        wake(m, fx, now_ms);
    } else if (msg->state == AM_SESSION_IDLE && was_used && previous == AM_SESSION_WORKING) {
        raise_beep(m, fx, AM_BEEP_DONE);
        wake(m, fx, now_ms);
    }
}

static void apply_prompt(am_model_t *m, const am_msg_t *msg, am_effects_t *fx, uint32_t now_ms)
{
    for (size_t i = 0; i < m->prompt_count; i++) {
        if (strcmp(m->prompts[i].id, msg->id) == 0) return;  // relay resent it
    }
    if (m->prompt_count == AM_PROMPT_QUEUE_MAX) {
        // No room: hand it straight back so the computer asks instead.
        send_decision(fx, msg->id, AM_DECISION_SKIP);
        return;
    }

    am_prompt_t *p = &m->prompts[m->prompt_count];
    p->slot = msg->slot;
    memcpy(p->id, msg->id, sizeof(p->id));
    memcpy(p->tool, msg->name, sizeof(p->tool));
    memcpy(p->detail, msg->detail, sizeof(p->detail));
    if (m->prompt_count == 0) m->prompt_since_ms = now_ms;
    m->prompt_count++;

    m->menu_open = false;
    raise_beep(m, fx, AM_BEEP_PROMPT);
    wake(m, fx, now_ms);
}

am_effects_t am_model_on_line(am_model_t *m, const char *line, size_t len, uint32_t now_ms)
{
    am_effects_t fx = { 0 };
    am_msg_t msg;

    // Session data must never be accepted from an unauthenticated peer.
    if (m->link != AM_LINK_SECURE) return fx;

    // Any traffic proves the relay is alive, even a line we cannot parse.
    m->last_rx_ms = now_ms;
    if (!m->relay_alive) {
        m->relay_alive = true;
        fx.redraw = true;
    }
    if (!am_parse_line(line, len, &msg)) return fx;

    switch (msg.type) {
    case AM_MSG_HEARTBEAT:
        return fx;
    case AM_MSG_RESET:
        memset(m->sessions, 0, sizeof(m->sessions));
        clear_prompts(m);
        // The relay starts over and no longer knows which page was open.
        close_detail(m, &fx, false);
        break;
    case AM_MSG_DETAIL_BEGIN:
        if (m->detail_open && msg.slot == m->detail_slot) m->incoming.count = 0;
        return fx;
    case AM_MSG_DETAIL_ITEM:
        if (m->detail_open && msg.slot == m->detail_slot &&
            m->incoming.count < AM_DETAIL_ITEMS_MAX) {
            am_detail_item_t *item = &m->incoming.items[m->incoming.count++];

            item->kind = msg.kind;
            memcpy(item->text, msg.detail, sizeof(item->text));
        }
        return fx;
    case AM_MSG_DETAIL_END:
        // Swap in the whole page at once so a half-received one is never shown.
        if (!m->detail_open || msg.slot != m->detail_slot) return fx;
        m->detail = m->incoming;
        m->detail_loaded = true;
        break;
    case AM_MSG_SESSION:
        apply_session(m, &msg, &fx, now_ms);
        break;
    case AM_MSG_PROMPT:
        apply_prompt(m, &msg, &fx, now_ms);
        break;
    case AM_MSG_CANCEL:
        for (size_t i = 0; i < m->prompt_count; i++) {
            if (strcmp(m->prompts[i].id, msg.id) == 0) {
                remove_prompt(m, i, now_ms);
                break;
            }
        }
        break;
    case AM_MSG_INVALID:
        return fx;
    }
    fx.redraw = true;
    return fx;
}

static void prompt_key(am_model_t *m, am_key_t key, am_press_t press, am_effects_t *fx,
                       uint32_t now_ms)
{
    am_decision_t decision;

    if (now_ms - m->prompt_since_ms < AM_PROMPT_GUARD_MS) return;

    // Allowing takes a deliberate long press; the harmless answers take a click.
    if (key == AM_KEY_OK && press == AM_PRESS_LONG) {
        decision = AM_DECISION_ALLOW;
    } else if (key == AM_KEY_DOWN && press == AM_PRESS_CLICK) {
        decision = AM_DECISION_DENY;
    } else if (key == AM_KEY_UP && press == AM_PRESS_CLICK) {
        decision = AM_DECISION_SKIP;
    } else {
        return;
    }
    send_decision(fx, m->prompts[0].id, decision);
    remove_prompt(m, 0, now_ms);
    fx->redraw = true;
}

// UP and DOWN act the moment the key goes down. A click is only reported some
// 0.3 s after release, which makes moving and scrolling feel sluggish; neither
// key has a long-press meaning here, so there is nothing to wait for.
static void navigate(am_model_t *m, am_key_t key, am_effects_t *fx)
{
    int step = key == AM_KEY_UP ? -1 : 1;

    switch (am_model_view(m)) {
    case AM_VIEW_DETAIL:
        fx->scroll = step;
        break;
    case AM_VIEW_SESSIONS: {
        uint8_t before = m->selected;

        move_selection(m, step);
        if (m->selected != before) fx->redraw = true;
        break;
    }
    case AM_VIEW_MENU:
        m->menu_item = (am_menu_item_t)((m->menu_item + AM_MENU_COUNT + step) % AM_MENU_COUNT);
        fx->redraw = true;
        break;
    case AM_VIEW_PROMPT:   // answering stays on the deliberate click
    case AM_VIEW_PAIRING:
        break;
    }
}

static void detail_key(am_model_t *m, am_key_t key, am_press_t press, am_effects_t *fx)
{
    if (key == AM_KEY_OK && press == AM_PRESS_CLICK) close_detail(m, fx, true);
}

static void sessions_key(am_model_t *m, am_key_t key, am_press_t press, am_effects_t *fx)
{
    if (key != AM_KEY_OK) return;
    if (press == AM_PRESS_LONG) {
        m->menu_open = true;
        m->menu_item = AM_MENU_SOUND;
    } else if (press == AM_PRESS_CLICK) {
        // A page can only come from a relay that is there to send it.
        if (!m->sessions[m->selected].used || m->link != AM_LINK_SECURE || !m->relay_alive) {
            return;
        }
        m->detail_open = true;
        m->detail_slot = m->selected;
        m->detail_loaded = false;
        m->detail.count = 0;
        m->incoming.count = 0;
        fx->scroll_reset = true;
        fx->tx_len = am_format_detail_request(fx->tx, sizeof(fx->tx), m->selected);
    } else {
        return;
    }
    fx->redraw = true;
}

static void menu_key(am_model_t *m, am_key_t key, am_press_t press, am_effects_t *fx)
{
    if (key != AM_KEY_OK) return;
    if (press == AM_PRESS_CLICK && m->menu_item == AM_MENU_SOUND) {
        m->sound_on = !m->sound_on;
        fx->save_settings = true;
    } else if (press == AM_PRESS_CLICK && m->menu_item == AM_MENU_BACK) {
        m->menu_open = false;
    } else if (press == AM_PRESS_LONG && m->menu_item == AM_MENU_UNPAIR) {
        // Destructive, so it needs the long press.
        fx->unpair = true;
        m->menu_open = false;
    } else {
        return;
    }
    fx->redraw = true;
}

am_effects_t am_model_on_key(am_model_t *m, am_key_t key, am_press_t press, uint32_t now_ms)
{
    am_effects_t fx = { 0 };

    if (press == AM_PRESS_RELEASE) {
        m->key_held = false;
        return fx;
    }
    if (press == AM_PRESS_DOWN) {
        // The click or long press that follows this contact belongs to waking
        // the screen, not to whatever happens to be on it.
        m->swallow_key = m->dimmed;
        m->key_held = false;
        wake(m, &fx, now_ms);
        if (!m->swallow_key && key != AM_KEY_OK) {
            m->key_held = true;
            m->held_key = key;
            m->held_since_ms = now_ms;
            m->repeat_ms = now_ms;
            navigate(m, key, &fx);
        }
        return fx;
    }
    if (m->swallow_key || m->dimmed) {
        m->swallow_key = false;
        wake(m, &fx, now_ms);
        return fx;
    }
    m->last_activity_ms = now_ms;

    switch (am_model_view(m)) {
    case AM_VIEW_PROMPT:
        prompt_key(m, key, press, &fx, now_ms);
        break;
    case AM_VIEW_MENU:
        menu_key(m, key, press, &fx);
        break;
    case AM_VIEW_SESSIONS:
        sessions_key(m, key, press, &fx);
        break;
    case AM_VIEW_DETAIL:
        detail_key(m, key, press, &fx);
        break;
    case AM_VIEW_PAIRING:
        break;
    }
    return fx;
}

am_effects_t am_model_on_link(am_model_t *m, am_link_event_t ev, uint32_t passkey,
                              uint32_t now_ms)
{
    am_effects_t fx = { .redraw = true };

    switch (ev) {
    case AM_LINK_EV_CONNECTED:
        m->link = AM_LINK_CONNECTING;
        break;
    case AM_LINK_EV_PASSKEY:
        m->link = AM_LINK_PAIRING;
        m->passkey = passkey;
        m->menu_open = false;
        wake(m, &fx, now_ms);
        break;
    case AM_LINK_EV_SECURE:
        m->link = AM_LINK_SECURE;
        m->passkey = 0;
        m->relay_alive = false;  // until the relay actually speaks
        m->last_rx_ms = now_ms;
        wake(m, &fx, now_ms);
        break;
    case AM_LINK_EV_DISCONNECTED:
        m->link = AM_LINK_OFFLINE;
        m->passkey = 0;
        m->relay_alive = false;
        // Nothing can deliver a decision now; the computer asks instead.
        clear_prompts(m);
        close_detail(m, &fx, false);
        break;
    }
    return fx;
}

am_effects_t am_model_on_tick(am_model_t *m, uint32_t now_ms)
{
    am_effects_t fx = { 0 };

    if (m->link == AM_LINK_SECURE && m->relay_alive &&
        now_ms - m->last_rx_ms > AM_RELAY_TIMEOUT_MS) {
        m->relay_alive = false;
        clear_prompts(m);
        close_detail(m, &fx, false);
        fx.redraw = true;
    }

    am_view_t view = am_model_view(m);

    // A held UP or DOWN keeps a detail page scrolling.
    if (m->key_held && now_ms - m->held_since_ms > AM_REPEAT_LIMIT_MS) m->key_held = false;
    if (m->key_held && view == AM_VIEW_DETAIL &&
        now_ms - m->held_since_ms >= AM_REPEAT_DELAY_MS &&
        now_ms - m->repeat_ms >= AM_REPEAT_INTERVAL_MS) {
        m->repeat_ms = now_ms;
        m->last_activity_ms = now_ms;
        fx.scroll = m->held_key == AM_KEY_UP ? -1 : 1;
    }

    // Stay lit while something on screen is waiting for the user.
    if (view == AM_VIEW_PROMPT || view == AM_VIEW_PAIRING) {
        m->last_activity_ms = now_ms;
    } else if (!m->dimmed && now_ms - m->last_activity_ms >
                                 (view == AM_VIEW_DETAIL ? AM_DETAIL_DIM_AFTER_MS
                                                         : AM_DIM_AFTER_MS)) {
        m->dimmed = true;
        m->menu_open = false;
        close_detail(m, &fx, true);
        fx.backlight = true;
        fx.redraw = true;
    }
    return fx;
}

void am_format_elapsed(char *out, size_t cap, uint32_t elapsed_ms)
{
    uint32_t seconds = elapsed_ms / 1000U;

    if (seconds < 60U) {
        snprintf(out, cap, "%us", (unsigned)seconds);
    } else if (seconds < 3600U) {
        snprintf(out, cap, "%um", (unsigned)(seconds / 60U));
    } else if (seconds < 86400U) {
        snprintf(out, cap, "%uh", (unsigned)(seconds / 3600U));
    } else {
        snprintf(out, cap, "%ud", (unsigned)(seconds / 86400U));
    }
}
