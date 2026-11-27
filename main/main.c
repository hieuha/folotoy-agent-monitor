// main/main.c — agent monitor: shows the state of coding-agent sessions pushed
// by a relay on the user's computer and answers their permission requests.
//
// One application task owns the model. Button and BLE callbacks only enqueue
// events; the task applies them and carries out the effects the model returns.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "agent_ble.h"
#include "agent_model.h"
#include "agent_sound.h"
#include "agent_ui.h"
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "bsp_pins.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

#define EVENT_QUEUE_DEPTH 8
#define APP_STACK_SIZE 6144
#define TICK_MS 50               // also the pace of a held key's repeat
#define CLOCK_REDRAW_MS 1000    // elapsed timers in the session list
#define BATTERY_SAMPLE_MS 10000
#define BACKLIGHT_ON 100
#define BACKLIGHT_DIM 6
// How long the BLE host task may wait for queue space. Blocking there delays
// the write response, which paces the relay instead of dropping its lines, and
// keeps link changes from being lost behind a burst.
#define BLE_ENQUEUE_WAIT_MS 300

#define NVS_NAMESPACE "agentmon"
#define NVS_KEY_SOUND "sound"

typedef enum { APP_EVENT_KEY, APP_EVENT_LINK, APP_EVENT_LINE } app_event_type_t;

typedef struct {
    app_event_type_t type;
    union {
        struct {
            am_key_t key;
            am_press_t press;
        } key;
        struct {
            am_link_event_t event;
            uint32_t passkey;
        } link;
        struct {
            uint16_t len;
            char data[AM_LINE_MAX + 1];
        } line;
    };
} app_event_t;

static const char *TAG = "main";
static QueueHandle_t s_events;
static am_model_t s_model;       // owned by app_task
static bool s_battery_available;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// Runs on the shared esp_timer task: translate and enqueue, nothing else.
static void on_key(bsp_btn_t btn, bsp_btn_ev_t ev, void *user)
{
    app_event_t event = { .type = APP_EVENT_KEY };

    (void)user;
    switch (btn) {
    case BSP_BTN_UP: event.key.key = AM_KEY_UP; break;
    case BSP_BTN_DOWN: event.key.key = AM_KEY_DOWN; break;
    case BSP_BTN_OK: event.key.key = AM_KEY_OK; break;
    default: return;
    }
    switch (ev) {
    case BSP_BTN_PRESS: event.key.press = AM_PRESS_DOWN; break;
    case BSP_BTN_CLICK:
    case BSP_BTN_DOUBLE: event.key.press = AM_PRESS_CLICK; break;  // a fast second tap still counts
    case BSP_BTN_LONG: event.key.press = AM_PRESS_LONG; break;
    case BSP_BTN_RELEASE: event.key.press = AM_PRESS_RELEASE; break;
    default: return;
    }
    (void)xQueueSend(s_events, &event, 0);
}

// Runs on the NimBLE host task.
static void on_ble(const agent_ble_event_t *ble)
{
    // Static: too large for the host task's stack, and only that task uses it.
    static app_event_t event;

    switch (ble->type) {
    case AGENT_BLE_CONNECTED:
        event.type = APP_EVENT_LINK;
        event.link.event = AM_LINK_EV_CONNECTED;
        break;
    case AGENT_BLE_PASSKEY:
        event.type = APP_EVENT_LINK;
        event.link.event = AM_LINK_EV_PASSKEY;
        event.link.passkey = ble->passkey;
        break;
    case AGENT_BLE_SECURE:
        event.type = APP_EVENT_LINK;
        event.link.event = AM_LINK_EV_SECURE;
        break;
    case AGENT_BLE_DISCONNECTED:
        event.type = APP_EVENT_LINK;
        event.link.event = AM_LINK_EV_DISCONNECTED;
        break;
    case AGENT_BLE_LINE:
        if (ble->len > AM_LINE_MAX) return;
        event.type = APP_EVENT_LINE;
        event.line.len = (uint16_t)ble->len;
        memcpy(event.line.data, ble->line, ble->len);
        event.line.data[ble->len] = '\0';
        break;
    }
    if (xQueueSend(s_events, &event, pdMS_TO_TICKS(BLE_ENQUEUE_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "event queue full; dropped BLE event %d", (int)ble->type);
    }
}

static bool load_sound_setting(void)
{
    nvs_handle_t nvs;
    uint8_t value = 1;

    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        (void)nvs_get_u8(nvs, NVS_KEY_SOUND, &value);
        nvs_close(nvs);
    }
    return value != 0;
}

static void save_sound_setting(bool on)
{
    nvs_handle_t nvs;

    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_u8(nvs, NVS_KEY_SOUND, on ? 1 : 0) == ESP_OK) (void)nvs_commit(nvs);
    nvs_close(nvs);
}

// Returns true when the screen needs redrawing.
static bool apply_effects(const am_effects_t *fx)
{
    if (fx->tx_len > 0 && agent_ble_send(fx->tx, fx->tx_len) != ESP_OK) {
        // The relay times out and the computer asks instead; nothing is lost.
        ESP_LOGW(TAG, "decision could not be delivered");
    }
    if (fx->beep != AM_BEEP_NONE) agent_sound_play(fx->beep);
    if (fx->backlight) bsp_display_backlight(s_model.dimmed ? BACKLIGHT_DIM : BACKLIGHT_ON);
    if (fx->save_settings) save_sound_setting(s_model.sound_on);
    if (fx->unpair) agent_ble_unpair();
    if ((fx->scroll != 0 || fx->scroll_reset) && bsp_lvgl_lock(200)) {
        if (fx->scroll_reset) agent_ui_scroll_top();
        if (fx->scroll != 0) agent_ui_scroll(fx->scroll);
        bsp_lvgl_unlock();
    }
    return fx->redraw;
}

static int sample_battery(void)
{
    int percent = s_battery_available ? bsp_battery_soc() : -1;

    return (percent >= 0 && percent <= 100) ? percent : -1;
}

static void app_task(void *arg)
{
    // Static: the event carries a full protocol line.
    static app_event_t event;
    uint32_t last_render = 0;
    uint32_t last_battery = 0;
    int battery = sample_battery();
    bool redraw = true;

    (void)arg;
    for (;;) {
        bool received = xQueueReceive(s_events, &event, pdMS_TO_TICKS(TICK_MS)) == pdTRUE;
        uint32_t now = now_ms();
        am_effects_t fx;

        if (received) {
            switch (event.type) {
            case APP_EVENT_KEY:
                fx = am_model_on_key(&s_model, event.key.key, event.key.press, now);
                break;
            case APP_EVENT_LINK:
                fx = am_model_on_link(&s_model, event.link.event, event.link.passkey, now);
                break;
            case APP_EVENT_LINE:
            default:
                fx = am_model_on_line(&s_model, event.line.data, event.line.len, now);
                break;
            }
            redraw |= apply_effects(&fx);
        }

        fx = am_model_on_tick(&s_model, now);
        redraw |= apply_effects(&fx);

        if (now - last_battery >= BATTERY_SAMPLE_MS) {
            int sampled = sample_battery();

            last_battery = now;
            if (sampled != battery) {
                battery = sampled;
                redraw = true;
            }
        }
        // Keep the elapsed timers moving, but not behind a dimmed backlight.
        if (!s_model.dimmed && now - last_render >= CLOCK_REDRAW_MS) redraw = true;

        if (redraw && bsp_lvgl_lock(200)) {
            agent_ui_render(&s_model, now, battery);
            bsp_lvgl_unlock();
            last_render = now;
            redraw = false;
        }
    }
}

void app_main(void)
{
    esp_err_t err;

    ESP_LOGI(TAG, "agent monitor starting");
    bsp_i2c_init();

    // The screen is the product; without it there is nothing useful to run.
    if (bsp_display_init() != ESP_OK || !bsp_lvgl_init()) {
        ESP_LOGE(TAG, "display or LVGL init failed (MOSI=%d SCLK=%d CS=%d DC=%d BL=%d)",
                 BSP_LCD_MOSI, BSP_LCD_SCLK, BSP_LCD_CS, BSP_LCD_DC, BSP_LCD_BL);
        return;
    }

    s_events = xQueueCreate(EVENT_QUEUE_DEPTH, sizeof(app_event_t));
    if (!s_events) {
        ESP_LOGE(TAG, "event queue allocation failed");
        return;
    }

    // BLE initialises NVS, so it must come before the stored settings are read.
    err = agent_ble_start(on_ble);
    if (err != ESP_OK) ESP_LOGE(TAG, "BLE start failed: %s", esp_err_to_name(err));

    am_model_init(&s_model, now_ms(), load_sound_setting());

    // The remaining peripherals degrade individually: no sound, no battery
    // figure, or no keys, while the monitor itself keeps working.
    err = agent_sound_start();
    if (err != ESP_OK) ESP_LOGW(TAG, "audio unavailable: %s", esp_err_to_name(err));
    s_battery_available = bsp_battery_init() == ESP_OK;
    if (!s_battery_available) ESP_LOGW(TAG, "battery gauge unavailable");
    err = bsp_button_init(on_key, NULL);
    if (err != ESP_OK) ESP_LOGE(TAG, "buttons unavailable: %s", esp_err_to_name(err));

    if (bsp_lvgl_lock(1000)) {
        agent_ui_create(agent_ble_name());
        bsp_lvgl_unlock();
    }
    bsp_display_backlight(BACKLIGHT_ON);

    if (xTaskCreate(app_task, "agent_app", APP_STACK_SIZE, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "application task creation failed");
        return;
    }
    ESP_LOGI(TAG, "ready as %s", agent_ble_name());
}
