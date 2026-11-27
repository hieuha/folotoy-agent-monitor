// main/agent_ble.h — encrypted BLE link to the desktop relay.
//
// The device is a NimBLE peripheral exposing one service with a write
// characteristic (relay -> device) and a notify characteristic (device -> relay).
// Both directions carry the line protocol from agent_proto.h and are usable only
// on a link paired with LE Secure Connections and a passkey shown on the device.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// 128-bit UUIDs, as the relay sees them:
//   service  a4e10001-6b1f-4c5e-9d2a-7f3c5e8b9a01
//   RX       a4e10002-6b1f-4c5e-9d2a-7f3c5e8b9a01  (write, relay -> device)
//   TX       a4e10003-6b1f-4c5e-9d2a-7f3c5e8b9a01  (notify, device -> relay)

typedef enum {
    AGENT_BLE_CONNECTED = 0,
    AGENT_BLE_PASSKEY,       // value is the six-digit passkey to display
    AGENT_BLE_SECURE,        // link is encrypted and authenticated
    AGENT_BLE_DISCONNECTED,
    AGENT_BLE_LINE,          // line/len hold one received protocol line
} agent_ble_event_type_t;

typedef struct {
    agent_ble_event_type_t type;
    uint32_t passkey;
    const char *line;  // valid only during the callback
    size_t len;
} agent_ble_event_t;

// Runs on the NimBLE host task. Copy what is needed and return promptly;
// blocking briefly here applies back-pressure to the relay's writes.
typedef void (*agent_ble_cb_t)(const agent_ble_event_t *event);

// Initialise NVS-backed bonding and NimBLE, then start advertising. Call once.
esp_err_t agent_ble_start(agent_ble_cb_t cb);

// Advertised name, "AgentMon-XXXX". Valid after agent_ble_start().
const char *agent_ble_name(void);

// Notify the relay. Fails with ESP_ERR_INVALID_STATE unless the link is secure
// and the relay has subscribed. Safe to call from any task.
esp_err_t agent_ble_send(const char *data, size_t len);

// Delete every stored bond and drop the current connection.
void agent_ble_unpair(void);
