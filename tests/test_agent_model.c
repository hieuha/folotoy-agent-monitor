// Host tests for the agent monitor state machine (main/agent_model.c).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "agent_model.h"

static am_effects_t line(am_model_t *m, const char *text, uint32_t now)
{
    return am_model_on_line(m, text, strlen(text), now);
}

static am_effects_t click(am_model_t *m, am_key_t key, uint32_t now)
{
    am_model_on_key(m, key, AM_PRESS_DOWN, now);
    return am_model_on_key(m, key, AM_PRESS_CLICK, now);
}

// The effects of the key going down, which is when UP and DOWN act.
static am_effects_t tap(am_model_t *m, am_key_t key, uint32_t now)
{
    am_effects_t fx = am_model_on_key(m, key, AM_PRESS_DOWN, now);

    am_model_on_key(m, key, AM_PRESS_RELEASE, now + 60);
    am_model_on_key(m, key, AM_PRESS_CLICK, now + 300);
    return fx;
}

static am_effects_t hold(am_model_t *m, am_key_t key, uint32_t now)
{
    am_model_on_key(m, key, AM_PRESS_DOWN, now);
    return am_model_on_key(m, key, AM_PRESS_LONG, now);
}

// A model with an encrypted link and a relay that has already spoken.
static void secure_model(am_model_t *m, uint32_t now)
{
    am_model_init(m, now, true);
    am_model_on_link(m, AM_LINK_EV_CONNECTED, 0, now);
    am_model_on_link(m, AM_LINK_EV_SECURE, 0, now);
    line(m, "H", now);
}

static void test_link_and_pairing(void)
{
    am_model_t m;
    am_effects_t fx;

    am_model_init(&m, 0, true);
    assert(m.link == AM_LINK_OFFLINE && am_model_view(&m) == AM_VIEW_SESSIONS);

    // Nothing is accepted before the link is authenticated.
    am_model_on_link(&m, AM_LINK_EV_CONNECTED, 0, 10);
    fx = line(&m, "S\t0\tW\tproj\tx", 20);
    assert(!fx.redraw && am_model_session_count(&m) == 0);

    fx = am_model_on_link(&m, AM_LINK_EV_PASSKEY, 123456, 30);
    assert(fx.redraw && m.passkey == 123456 && am_model_view(&m) == AM_VIEW_PAIRING);

    am_model_on_link(&m, AM_LINK_EV_SECURE, 0, 40);
    assert(m.link == AM_LINK_SECURE && m.passkey == 0 && !m.relay_alive);
    assert(am_model_view(&m) == AM_VIEW_SESSIONS);

    fx = line(&m, "H", 50);
    assert(m.relay_alive && fx.redraw);
    fx = line(&m, "H", 60);
    assert(!fx.redraw);
}

static void test_sessions_and_alerts(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);

    fx = line(&m, "S\t1\tW\tproj\tBash: make", 2000);
    assert(fx.redraw && fx.beep == AM_BEEP_NONE);
    assert(am_model_session_count(&m) == 1);
    assert(m.sessions[1].state == AM_SESSION_WORKING && m.sessions[1].since_ms == 2000);

    // A detail update in the same state keeps the timer and stays quiet.
    fx = line(&m, "S\t1\tW\tproj\tEdit: main.c", 3000);
    assert(fx.redraw && fx.beep == AM_BEEP_NONE && m.sessions[1].since_ms == 2000);
    assert(strcmp(m.sessions[1].detail, "Edit: main.c") == 0);

    // Working -> idle is the "done" chime and restarts the timer.
    fx = line(&m, "S\t1\tI\tproj\tdone", 4000);
    assert(fx.beep == AM_BEEP_DONE && m.sessions[1].since_ms == 4000);

    // A session that first appears idle did not just finish anything.
    fx = line(&m, "S\t2\tI\tother\t", 4100);
    assert(fx.beep == AM_BEEP_NONE);

    fx = line(&m, "S\t2\tA\tother\tneeds input", 4200);
    assert(fx.beep == AM_BEEP_ATTENTION);
    fx = line(&m, "S\t2\tA\tother\tneeds input", 4300);
    assert(fx.beep == AM_BEEP_NONE);

    fx = line(&m, "S\t1\tE\t\t", 5000);
    assert(fx.redraw && am_model_session_count(&m) == 1 && !m.sessions[1].used);

    fx = line(&m, "X", 6000);
    assert(fx.redraw && am_model_session_count(&m) == 0);

    // Muted: same transitions, no sound.
    m.sound_on = false;
    line(&m, "S\t0\tW\tp\t", 7000);
    fx = line(&m, "S\t0\tA\tp\t", 7100);
    assert(fx.beep == AM_BEEP_NONE && fx.redraw);
}

static void test_prompt_decisions(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1100);

    fx = line(&m, "P\tid1\t0\tBash\trm -rf build", 2000);
    assert(fx.redraw && fx.beep == AM_BEEP_PROMPT && fx.tx_len == 0);
    assert(am_model_view(&m) == AM_VIEW_PROMPT && m.prompt_count == 1);

    // The attention update that accompanies a prompt does not add a second alert.
    fx = line(&m, "S\t0\tA\tproj\tpermission", 2010);
    assert(fx.beep == AM_BEEP_NONE);

    // A resend of the same request is not queued twice.
    line(&m, "P\tid1\t0\tBash\trm -rf build", 2020);
    assert(m.prompt_count == 1);

    // Inside the guard window no key answers the request.
    fx = hold(&m, AM_KEY_OK, 2000 + AM_PROMPT_GUARD_MS - 1);
    assert(fx.tx_len == 0 && m.prompt_count == 1);

    // A click on OK is not enough to allow.
    fx = click(&m, AM_KEY_OK, 3000);
    assert(fx.tx_len == 0 && m.prompt_count == 1);

    fx = hold(&m, AM_KEY_OK, 3100);
    assert(fx.redraw && strcmp(fx.tx, "D\tid1\tA\n") == 0 && fx.tx_len == 8);
    assert(m.prompt_count == 0 && am_model_view(&m) == AM_VIEW_SESSIONS);

    line(&m, "P\tid2\t0\tWrite\tfile", 4000);
    fx = click(&m, AM_KEY_DOWN, 5000);
    assert(strcmp(fx.tx, "D\tid2\tN\n") == 0);

    line(&m, "P\tid3\t0\tWrite\tfile", 6000);
    fx = click(&m, AM_KEY_UP, 7000);
    assert(strcmp(fx.tx, "D\tid3\tS\n") == 0 && m.prompt_count == 0);

    // Long presses on the other keys do nothing.
    line(&m, "P\tid4\t0\tWrite\tfile", 8000);
    fx = hold(&m, AM_KEY_DOWN, 9000);
    assert(fx.tx_len == 0);
    fx = hold(&m, AM_KEY_UP, 9100);
    assert(fx.tx_len == 0 && m.prompt_count == 1);
}

static void test_prompt_queue(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);
    line(&m, "P\ta\t0\tBash\t1", 2000);
    line(&m, "P\tb\t1\tBash\t2", 2100);
    line(&m, "P\tc\t2\tBash\t3", 2200);
    line(&m, "P\td\t3\tBash\t4", 2300);
    assert(m.prompt_count == AM_PROMPT_QUEUE_MAX);

    // A fifth request is handed straight back to the computer.
    fx = line(&m, "P\te\t4\tBash\t5", 2400);
    assert(strcmp(fx.tx, "D\te\tS\n") == 0 && m.prompt_count == AM_PROMPT_QUEUE_MAX);

    // Answering the front one starts a fresh guard window for the next.
    fx = hold(&m, AM_KEY_OK, 5000);
    assert(strcmp(fx.tx, "D\ta\tA\n") == 0 && strcmp(m.prompts[0].id, "b") == 0);
    fx = hold(&m, AM_KEY_OK, 5100);
    assert(fx.tx_len == 0 && m.prompt_count == 3);
    fx = hold(&m, AM_KEY_OK, 5000 + AM_PROMPT_GUARD_MS);
    assert(strcmp(fx.tx, "D\tb\tA\n") == 0);

    // Cancelling a queued request leaves the front one's guard untouched.
    line(&m, "C\td", 9000);
    assert(m.prompt_count == 1 && strcmp(m.prompts[0].id, "c") == 0);
    fx = click(&m, AM_KEY_DOWN, 9010);
    assert(strcmp(fx.tx, "D\tc\tN\n") == 0);

    // Cancelling the front request guards the one that replaces it.
    line(&m, "P\tf\t0\tBash\t", 10000);
    line(&m, "P\tg\t1\tBash\t", 10010);
    line(&m, "C\tf", 12000);
    fx = click(&m, AM_KEY_DOWN, 12100);
    assert(fx.tx_len == 0 && m.prompt_count == 1);

    // A session that ends takes its requests with it.
    line(&m, "S\t1\tE\t\t", 13000);
    assert(m.prompt_count == 0);

    line(&m, "C\tnope", 14000);  // unknown id is harmless
}

static void test_prompts_dropped_when_undeliverable(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);
    line(&m, "P\ta\t0\tBash\t1", 2000);
    am_model_on_link(&m, AM_LINK_EV_DISCONNECTED, 0, 3000);
    assert(m.prompt_count == 0 && m.link == AM_LINK_OFFLINE && !m.relay_alive);

    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1500);
    line(&m, "P\ta\t0\tBash\t1", 2000);
    fx = am_model_on_tick(&m, 2000 + AM_RELAY_TIMEOUT_MS);
    assert(!fx.redraw && m.relay_alive);
    fx = am_model_on_tick(&m, 2001 + AM_RELAY_TIMEOUT_MS);
    assert(fx.redraw && !m.relay_alive && m.prompt_count == 0);
    assert(am_model_session_count(&m) == 1);  // last known sessions stay visible

    fx = line(&m, "H", 30000);
    assert(fx.redraw && m.relay_alive);

    // Still correct when the millisecond clock wraps.
    secure_model(&m, 0xFFFFF000U);
    fx = am_model_on_tick(&m, 0x00000100U);
    assert(m.relay_alive && !fx.redraw);
}

static void test_menu(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);
    fx = click(&m, AM_KEY_OK, 1100);
    assert(!fx.redraw && !m.menu_open);

    fx = hold(&m, AM_KEY_OK, 1200);
    assert(fx.redraw && am_model_view(&m) == AM_VIEW_MENU && m.menu_item == AM_MENU_SOUND);

    fx = click(&m, AM_KEY_OK, 1300);
    assert(fx.save_settings && !m.sound_on && m.menu_open);

    click(&m, AM_KEY_UP, 1400);
    assert(m.menu_item == AM_MENU_BACK);
    click(&m, AM_KEY_DOWN, 1500);
    click(&m, AM_KEY_DOWN, 1600);
    assert(m.menu_item == AM_MENU_UNPAIR);

    // Unpairing needs the long press.
    fx = click(&m, AM_KEY_OK, 1700);
    assert(!fx.unpair && m.menu_open);
    fx = hold(&m, AM_KEY_OK, 1800);
    assert(fx.unpair && !m.menu_open);

    hold(&m, AM_KEY_OK, 1900);
    click(&m, AM_KEY_UP, 2000);
    fx = click(&m, AM_KEY_OK, 2100);
    assert(m.menu_item == AM_MENU_BACK && !m.menu_open && fx.redraw);

    // A permission request takes over from an open menu.
    hold(&m, AM_KEY_OK, 2200);
    line(&m, "P\ta\t0\tBash\t1", 2300);
    assert(!m.menu_open && am_model_view(&m) == AM_VIEW_PROMPT);
}

static void test_dimming(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);
    fx = am_model_on_tick(&m, 1000 + AM_DIM_AFTER_MS);
    assert(!m.dimmed && !fx.backlight);
    fx = am_model_on_tick(&m, 1001 + AM_DIM_AFTER_MS);
    assert(m.dimmed && fx.backlight);

    // The press that wakes the screen does not also open the menu.
    fx = am_model_on_key(&m, AM_KEY_OK, AM_PRESS_DOWN, 40000);
    assert(fx.backlight && !m.dimmed);
    fx = am_model_on_key(&m, AM_KEY_OK, AM_PRESS_LONG, 40500);
    assert(!m.menu_open);
    fx = hold(&m, AM_KEY_OK, 41000);
    assert(m.menu_open);

    // Dimming closes the menu.
    fx = am_model_on_tick(&m, 41001 + AM_DIM_AFTER_MS);
    assert(m.dimmed && !m.menu_open);

    // An alert wakes the screen, and the next press acts normally.
    fx = line(&m, "P\ta\t0\tBash\t1", 80000);
    assert(fx.backlight && !m.dimmed);
    fx = click(&m, AM_KEY_DOWN, 81000);
    assert(strcmp(fx.tx, "D\ta\tN\n") == 0);

    // A pending request keeps the screen lit however long it waits.
    line(&m, "P\tb\t0\tBash\t1", 82000);
    for (uint32_t t = 83000; t < 83000 + 3 * AM_DIM_AFTER_MS; t += 5000) {
        line(&m, "H", t);
        fx = am_model_on_tick(&m, t);
        assert(!m.dimmed);
    }

    // A click that arrives while dimmed without its press is still only a wake.
    secure_model(&m, 1000);
    am_model_on_tick(&m, 1001 + AM_DIM_AFTER_MS);
    fx = am_model_on_key(&m, AM_KEY_OK, AM_PRESS_LONG, 50000);
    assert(fx.backlight && !m.dimmed && !m.menu_open);
}

static void test_selection(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);
    // With nothing to select, the keys do nothing.
    fx = tap(&m, AM_KEY_DOWN, 1100);
    assert(!fx.redraw && m.selected == 0);

    line(&m, "S\t1\tW\ta\t", 1200);
    assert(m.selected == 1);  // the highlight lands on the only session
    line(&m, "S\t3\tW\tb\t", 1300);
    line(&m, "S\t4\tI\tc\t", 1400);
    assert(m.selected == 1);

    // DOWN and UP skip empty slots and wrap around.
    fx = tap(&m, AM_KEY_DOWN, 1500);
    assert(fx.redraw && m.selected == 3);
    click(&m, AM_KEY_DOWN, 1600);
    assert(m.selected == 4);
    click(&m, AM_KEY_DOWN, 1700);
    assert(m.selected == 1);
    click(&m, AM_KEY_UP, 1800);
    assert(m.selected == 4);

    // When the highlighted session ends, the highlight moves to one that exists.
    line(&m, "S\t4\tE\t\t", 1900);
    assert(m.selected == 1);
}

static void test_detail_page(void)
{
    am_model_t m;
    am_effects_t fx;

    secure_model(&m, 1000);
    line(&m, "S\t2\tW\tproj\tBash: make", 1100);

    fx = click(&m, AM_KEY_OK, 1200);
    assert(fx.redraw && fx.scroll_reset && strcmp(fx.tx, "Q\t2\n") == 0 && fx.tx_len == 4);
    assert(am_model_view(&m) == AM_VIEW_DETAIL && !m.detail_loaded && m.detail.count == 0);

    // A page is shown only once it has arrived whole.
    fx = line(&m, "B\t2", 1300);
    assert(!fx.redraw);
    fx = line(&m, "T\t2\tN\tBash: make", 1310);
    assert(!fx.redraw && m.detail.count == 0);
    line(&m, "T\t2\tP\tbuild the firmware", 1320);
    fx = line(&m, "F\t2", 1330);
    assert(fx.redraw && m.detail_loaded && m.detail.count == 2);
    assert(m.detail.items[0].kind == AM_ITEM_NOW);
    assert(strcmp(m.detail.items[1].text, "build the firmware") == 0);

    // A refresh replaces the page; the old one stays up until the new one ends.
    line(&m, "B\t2", 1400);
    line(&m, "T\t2\tN\tEdit: main.c", 1410);
    assert(m.detail.count == 2);
    line(&m, "F\t2", 1420);
    assert(m.detail.count == 1 && strcmp(m.detail.items[0].text, "Edit: main.c") == 0);

    // Pages for another session, and items beyond the limit, are ignored.
    line(&m, "B\t3", 1500);
    line(&m, "T\t3\tN\tother", 1510);
    fx = line(&m, "F\t3", 1520);
    assert(!fx.redraw && strcmp(m.detail.items[0].text, "Edit: main.c") == 0);
    line(&m, "B\t2", 1600);
    for (int i = 0; i < AM_DETAIL_ITEMS_MAX + 3; i++) line(&m, "T\t2\tH\tx", 1610);
    line(&m, "F\t2", 1620);
    assert(m.detail.count == AM_DETAIL_ITEMS_MAX);

    // UP and DOWN scroll as soon as they go down; OK closes and tells the relay.
    fx = am_model_on_key(&m, AM_KEY_DOWN, AM_PRESS_DOWN, 1700);
    assert(fx.scroll == 1 && fx.tx_len == 0);
    am_model_on_key(&m, AM_KEY_DOWN, AM_PRESS_RELEASE, 1760);
    fx = am_model_on_key(&m, AM_KEY_DOWN, AM_PRESS_CLICK, 1900);
    assert(fx.scroll == 0);  // the click that follows does not scroll again
    fx = tap(&m, AM_KEY_UP, 1800);
    assert(fx.scroll == -1);

    // A held key repeats after a delay, at a steady pace, until released.
    fx = am_model_on_key(&m, AM_KEY_DOWN, AM_PRESS_DOWN, 3000);
    assert(fx.scroll == 1);
    fx = am_model_on_tick(&m, 3000 + AM_REPEAT_DELAY_MS - 1);
    assert(fx.scroll == 0);
    fx = am_model_on_tick(&m, 3000 + AM_REPEAT_DELAY_MS);
    assert(fx.scroll == 1);
    fx = am_model_on_tick(&m, 3000 + AM_REPEAT_DELAY_MS + AM_REPEAT_INTERVAL_MS - 1);
    assert(fx.scroll == 0);
    fx = am_model_on_tick(&m, 3000 + AM_REPEAT_DELAY_MS + AM_REPEAT_INTERVAL_MS);
    assert(fx.scroll == 1);
    am_model_on_key(&m, AM_KEY_DOWN, AM_PRESS_LONG, 3500);
    am_model_on_key(&m, AM_KEY_DOWN, AM_PRESS_RELEASE, 3600);
    fx = am_model_on_tick(&m, 4000);
    assert(fx.scroll == 0 && m.detail_open);

    // A release that never arrives cannot scroll for ever.
    am_model_on_key(&m, AM_KEY_UP, AM_PRESS_DOWN, 5000);
    for (uint32_t t = 5000; t < 5000 + AM_REPEAT_LIMIT_MS; t += 5000) line(&m, "H", t);
    line(&m, "H", 5000 + AM_REPEAT_LIMIT_MS);
    fx = am_model_on_tick(&m, 5001 + AM_REPEAT_LIMIT_MS);
    assert(fx.scroll == 0 && !m.key_held);
    am_model_on_key(&m, AM_KEY_UP, AM_PRESS_RELEASE, 5002 + AM_REPEAT_LIMIT_MS);

    // Holding OK never scrolls.
    fx = hold(&m, AM_KEY_OK, 21000);
    assert(am_model_view(&m) == AM_VIEW_DETAIL);  // a long press does not open the menu here
    fx = am_model_on_tick(&m, 21600);
    assert(fx.scroll == 0);
    fx = click(&m, AM_KEY_OK, 22000);
    assert(fx.redraw && strcmp(fx.tx, "Q\t-\n") == 0 && am_model_view(&m) == AM_VIEW_SESSIONS);

    // Late items for a page that is no longer open are dropped.
    line(&m, "B\t2", 22100);
    line(&m, "T\t2\tN\tlate", 22110);
    fx = line(&m, "F\t2", 22120);
    assert(!fx.redraw && !m.detail_open);
}

static void test_detail_page_closes_itself(void)
{
    am_model_t m;
    am_effects_t fx;

    // A permission request covers the page and the page is still there afterwards.
    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1100);
    click(&m, AM_KEY_OK, 1200);
    line(&m, "P\tid1\t0\tBash\trm", 1300);
    assert(am_model_view(&m) == AM_VIEW_PROMPT);
    click(&m, AM_KEY_DOWN, 2500);
    assert(am_model_view(&m) == AM_VIEW_DETAIL);

    // The session ending closes its page and tells the relay.
    fx = line(&m, "S\t0\tE\t\t", 2600);
    assert(!m.detail_open && strcmp(fx.tx, "Q\t-\n") == 0);

    // Losing the link closes it without trying to send anything.
    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1100);
    click(&m, AM_KEY_OK, 1200);
    fx = am_model_on_link(&m, AM_LINK_EV_DISCONNECTED, 0, 1300);
    assert(!m.detail_open && fx.tx_len == 0);

    // So does a relay that goes silent, and a snapshot reset.
    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1100);
    click(&m, AM_KEY_OK, 1200);
    fx = am_model_on_tick(&m, 1101 + AM_RELAY_TIMEOUT_MS);
    assert(!m.detail_open && fx.tx_len == 0);

    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1100);
    click(&m, AM_KEY_OK, 1200);
    fx = line(&m, "X", 1300);
    assert(!m.detail_open && fx.tx_len == 0);

    // Dimming closes it and tells the relay to stop sending.
    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1100);
    click(&m, AM_KEY_OK, 1200);
    // It is for reading, so it outlasts the ordinary dimming delay...
    for (uint32_t t = 5000; t <= 1200 + AM_DIM_AFTER_MS; t += 5000) line(&m, "H", t);
    fx = am_model_on_tick(&m, 1201 + AM_DIM_AFTER_MS);
    assert(!m.dimmed && m.detail_open);
    // ...but not for ever.
    for (uint32_t t = 35000; t <= 1200 + AM_DETAIL_DIM_AFTER_MS; t += 5000) line(&m, "H", t);
    fx = am_model_on_tick(&m, 1201 + AM_DETAIL_DIM_AFTER_MS);
    assert(m.dimmed && !m.detail_open && strcmp(fx.tx, "Q\t-\n") == 0);

    // A page cannot be opened when there is no relay to send it.
    secure_model(&m, 1000);
    line(&m, "S\t0\tW\tproj\t", 1100);
    am_model_on_tick(&m, 1101 + AM_RELAY_TIMEOUT_MS);
    fx = click(&m, AM_KEY_OK, 20000);
    assert(!m.detail_open && fx.tx_len == 0);
}

static void test_format_elapsed(void)
{
    char out[8];

    am_format_elapsed(out, sizeof(out), 0);
    assert(strcmp(out, "0s") == 0);
    am_format_elapsed(out, sizeof(out), 59999);
    assert(strcmp(out, "59s") == 0);
    am_format_elapsed(out, sizeof(out), 60000);
    assert(strcmp(out, "1m") == 0);
    am_format_elapsed(out, sizeof(out), 3599999);
    assert(strcmp(out, "59m") == 0);
    am_format_elapsed(out, sizeof(out), 3600000);
    assert(strcmp(out, "1h") == 0);
    am_format_elapsed(out, sizeof(out), 86400000);
    assert(strcmp(out, "1d") == 0);
    am_format_elapsed(out, sizeof(out), 0xFFFFFFFFU);
    assert(strcmp(out, "49d") == 0);
}

int main(void)
{
    test_link_and_pairing();
    test_sessions_and_alerts();
    test_prompt_decisions();
    test_prompt_queue();
    test_prompts_dropped_when_undeliverable();
    test_menu();
    test_dimming();
    test_selection();
    test_detail_page();
    test_detail_page_closes_itself();
    test_format_elapsed();
    printf("test_agent_model: PASS\n");
    return 0;
}
