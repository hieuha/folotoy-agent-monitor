// main/agent_ble.c — NimBLE peripheral for the relay link. See agent_ble.h.
#include "agent_ble.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "agent_proto.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

// Provided by the NimBLE store component; it has no public header.
void ble_store_config_init(void);

static const char *TAG = "agent_ble";

// a4e1000x-6b1f-4c5e-9d2a-7f3c5e8b9a01, least significant byte first.
#define AGENT_UUID(n) \
    BLE_UUID128_INIT(0x01, 0x9a, 0x8b, 0x5e, 0x3c, 0x7f, 0x2a, 0x9d, \
                     0x5e, 0x4c, 0x1f, 0x6b, (n), 0x00, 0xe1, 0xa4)

static const ble_uuid128_t SERVICE_UUID = AGENT_UUID(0x01);
static const ble_uuid128_t RX_UUID = AGENT_UUID(0x02);
static const ble_uuid128_t TX_UUID = AGENT_UUID(0x03);

static agent_ble_cb_t s_cb;
static char s_name[16];
static uint8_t s_addr_type;
static uint16_t s_tx_handle;
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile bool s_subscribed;
static am_line_buf_t s_line;  // touched only on the host task

static int gap_event(struct ble_gap_event *event, void *arg);

static void emit(agent_ble_event_type_t type, uint32_t passkey)
{
    const agent_ble_event_t event = { .type = type, .passkey = passkey };
    s_cb(&event);
}

static void on_line(const char *line, size_t len, void *ctx)
{
    (void)ctx;
    const agent_ble_event_t event = { .type = AGENT_BLE_LINE, .line = line, .len = len };
    s_cb(&event);
}

// Session data and decisions travel only on a link that is both encrypted and
// authenticated, i.e. paired with the passkey shown on this device's screen.
static bool link_secure(uint16_t conn)
{
    struct ble_gap_conn_desc desc;

    return conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(conn, &desc) == 0 &&
           desc.sec_state.encrypted && desc.sec_state.authenticated;
}

static int rx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uint8_t data[AM_LINE_MAX + 1];
    uint16_t len = 0;

    (void)attr;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    // The characteristic flags already demand this; check again so the rule
    // does not depend on stack configuration.
    if (!link_secure(conn)) return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    if (ble_hs_mbuf_to_flat(ctxt->om, data, sizeof(data), &len) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    am_line_feed(&s_line, data, len, on_line, NULL);
    return 0;
}

static int tx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn;
    (void)attr;
    (void)ctxt;
    (void)arg;
    return BLE_ATT_ERR_READ_NOT_PERMITTED;  // notify-only
}

static const struct ble_gatt_svc_def SERVICES[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &RX_UUID.u,
                .access_cb = rx_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC |
                         BLE_GATT_CHR_F_WRITE_AUTHEN,
            },
            {
                .uuid = &TX_UUID.u,
                .access_cb = tx_access,
                .val_handle = &s_tx_handle,
                .flags = BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 },
        },
    },
    { 0 },
};

static void advertise(void)
{
    struct ble_hs_adv_fields fields = { 0 };
    struct ble_hs_adv_fields rsp = { 0 };
    struct ble_gap_adv_params params = { 0 };
    int rc;

    // The 128-bit service UUID fills the advertisement, so the name travels in
    // the scan response.
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &SERVICE_UUID;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    rsp.name = (const uint8_t *)s_name;
    rsp.name_len = (uint8_t)strlen(s_name);
    rsp.name_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc == 0) rc = ble_gap_adv_rsp_set_fields(&rsp);
    if (rc == 0) {
        params.conn_mode = BLE_GAP_CONN_MODE_UND;
        params.disc_mode = BLE_GAP_DISC_MODE_GEN;
        rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    }
    if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGE(TAG, "advertising failed: %d", rc);
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            advertise();
            break;
        }
        s_conn = event->connect.conn_handle;
        s_subscribed = false;
        am_line_reset(&s_line);
        emit(AGENT_BLE_CONNECTED, 0);
        // Ask for encryption straight away: a bonded computer resumes silently,
        // a new one is taken into passkey pairing.
        (void)ble_gap_security_initiate(s_conn);
        break;

    case BLE_GAP_EVENT_DISCONNECT:
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        s_subscribed = false;
        am_line_reset(&s_line);
        emit(AGENT_BLE_DISCONNECTED, 0);
        advertise();
        break;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;

    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0 && link_secure(event->enc_change.conn_handle)) {
            // Ask for a short connection interval (15-30 ms) so a page of
            // several writes arrives quickly. The computer may decline.
            struct ble_gap_upd_params fast = {
                .itvl_min = 12,
                .itvl_max = 24,
                .latency = 0,
                .supervision_timeout = 400,
            };

            (void)ble_gap_update_params(event->enc_change.conn_handle, &fast);
            emit(AGENT_BLE_SECURE, 0);
        } else {
            // Typically one side has forgotten the bond. Drop the link so the
            // computer can pair again instead of idling unencrypted.
            ESP_LOGW(TAG, "link security failed: %d", event->enc_change.status);
            (void)ble_gap_terminate(event->enc_change.conn_handle,
                                    BLE_ERR_REM_USER_CONN_TERM);
        }
        break;

    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = { .action = BLE_SM_IOACT_DISP };

            io.passkey = esp_random() % 1000000U;
            emit(AGENT_BLE_PASSKEY, io.passkey);
            (void)ble_sm_inject_io(event->passkey.conn_handle, &io);
        }
        break;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        // The computer wants to pair again although we hold a bond for it.
        // Replacing the bond is safe: the new pairing still needs the passkey.
        struct ble_gap_conn_desc desc;

        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            (void)ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_tx_handle) {
            s_subscribed = event->subscribe.cur_notify != 0;
        }
        break;

    default:
        break;
    }
    return 0;
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);

    if (rc == 0) rc = ble_hs_id_infer_auto(0, &s_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "no usable BLE address: %d", rc);
        return;
    }
    advertise();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE host reset: %d", reason);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static esp_err_t prepare_nvs(void)
{
    esp_err_t err = nvs_flash_init();

    // The partition is unusable in these two cases, so there is nothing left to
    // preserve by refusing to format it.
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    return err;
}

esp_err_t agent_ble_start(agent_ble_cb_t cb)
{
    uint8_t mac[6] = { 0 };
    esp_err_t err;
    int rc;

    if (!cb) return ESP_ERR_INVALID_ARG;
    s_cb = cb;

    err = prepare_nvs();  // bonds are stored in NVS
    if (err != ESP_OK) return err;

    (void)esp_read_mac(mac, ESP_MAC_BT);
    snprintf(s_name, sizeof(s_name), "AgentMon-%02X%02X", mac[4], mac[5]);

    err = nimble_port_init();
    if (err != ESP_OK) return err;

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    // LE Secure Connections with MITM protection: this device shows a passkey
    // and the computer must type it. Bonding lets later connections skip that.
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    rc = ble_svc_gap_device_name_set(s_name);
    if (rc == 0) rc = ble_gatts_count_cfg(SERVICES);
    if (rc == 0) rc = ble_gatts_add_svcs(SERVICES);
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT setup failed: %d", rc);
        return ESP_FAIL;
    }
    ble_store_config_init();

    am_line_reset(&s_line);
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

const char *agent_ble_name(void)
{
    return s_name;
}

esp_err_t agent_ble_send(const char *data, size_t len)
{
    uint16_t conn = s_conn;
    struct os_mbuf *om;

    if (!data || len == 0) return ESP_ERR_INVALID_ARG;
    if (!s_subscribed || !link_secure(conn)) return ESP_ERR_INVALID_STATE;

    om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
    if (!om) return ESP_ERR_NO_MEM;
    return ble_gatts_notify_custom(conn, s_tx_handle, om) == 0 ? ESP_OK : ESP_FAIL;
}

void agent_ble_unpair(void)
{
    uint16_t conn = s_conn;

    (void)ble_store_clear();
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        (void)ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
}
