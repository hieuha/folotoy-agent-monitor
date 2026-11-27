// main/agent_ui.h — LVGL screens for the agent monitor.
//
// Every function must be called with bsp_lvgl_lock() held.
#pragma once

#include <stdint.h>

#include "agent_model.h"

// Build the screen once and load it.
void agent_ui_create(const char *device_name);

// Redraw from the model. battery_percent is 0..100, or -1 when unavailable.
void agent_ui_render(const am_model_t *model, uint32_t now_ms, int battery_percent);
