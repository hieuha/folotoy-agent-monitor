// main/agent_sound.c — alert tones. Audio writes block, so they run in their
// own task and never in the application or button paths.
#include "agent_sound.h"

#include <stdint.h>

#include "bsp_audio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define SAMPLE_RATE 16000
#define CHUNK_SAMPLES 256
#define AMPLITUDE 5000
#define VOLUME_PERCENT 70

typedef struct {
    uint16_t hz;  // 0 = silence
    uint16_t ms;
} note_t;

// Each pattern ends with a zero-length note.
static const note_t DONE[] = { { 880, 70 }, { 0, 30 }, { 1175, 110 }, { 0, 0 } };
static const note_t ATTENTION[] = { { 1320, 140 }, { 0, 0 } };
static const note_t PROMPT[] = {
    { 1760, 90 }, { 0, 60 }, { 1760, 90 }, { 0, 60 }, { 1760, 90 }, { 0, 0 },
};

static const char *TAG = "agent_sound";
static QueueHandle_t s_queue;

static void play_note(const note_t *note, int16_t *buf)
{
    int total = SAMPLE_RATE * note->ms / 1000;
    int period = note->hz ? SAMPLE_RATE / note->hz : 0;
    int phase = 0;

    while (total > 0) {
        int n = total < CHUNK_SAMPLES ? total : CHUNK_SAMPLES;

        for (int i = 0; i < n; i++) {
            if (period == 0) {
                buf[i] = 0;
            } else {
                buf[i] = (phase < period / 2) ? AMPLITUDE : -AMPLITUDE;
                if (++phase >= period) phase = 0;
            }
        }
        if (bsp_audio_write(buf, (size_t)n * sizeof(int16_t)) != ESP_OK) return;
        total -= n;
    }
}

static void sound_task(void *arg)
{
    static int16_t buf[CHUNK_SAMPLES];
    static const note_t TAIL = { 0, 40 };  // flush the last tone out of the codec
    am_beep_t beep;

    (void)arg;
    for (;;) {
        if (xQueueReceive(s_queue, &beep, portMAX_DELAY) != pdTRUE) continue;

        const note_t *pattern = beep == AM_BEEP_PROMPT      ? PROMPT
                                : beep == AM_BEEP_ATTENTION ? ATTENTION
                                : beep == AM_BEEP_DONE      ? DONE
                                                            : NULL;
        if (!pattern) continue;
        if (bsp_audio_set_format(SAMPLE_RATE, 16, 1) != ESP_OK) {
            ESP_LOGW(TAG, "audio format rejected; alert skipped");
            continue;
        }
        bsp_audio_set_volume(VOLUME_PERCENT);
        for (const note_t *note = pattern; note->ms != 0; note++) play_note(note, buf);
        play_note(&TAIL, buf);
    }
}

esp_err_t agent_sound_start(void)
{
    esp_err_t err = bsp_audio_init();

    if (err != ESP_OK) return err;
    s_queue = xQueueCreate(2, sizeof(am_beep_t));
    if (!s_queue) return ESP_ERR_NO_MEM;
    if (xTaskCreate(sound_task, "agent_sound", 3072, NULL, 4, NULL) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void agent_sound_play(am_beep_t beep)
{
    if (s_queue && beep != AM_BEEP_NONE) (void)xQueueSend(s_queue, &beep, 0);
}
