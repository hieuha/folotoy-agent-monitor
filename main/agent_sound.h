// main/agent_sound.h — short alert tones played from a worker task.
#pragma once

#include "agent_model.h"
#include "esp_err.h"

// Initialise the codec and start the playback task. On failure the device
// simply stays silent; agent_sound_play() remains safe to call.
esp_err_t agent_sound_start(void);

// Queue an alert. Never blocks; a tone requested while the queue is full is
// dropped.
void agent_sound_play(am_beep_t beep);
