#include "esp_log.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/util/util.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "services/dis/ble_svc_dis.h"
#include "services/bas/ble_svc_bas.h"
#include "app_error.h"
#include "ble.h"
#include "transfer.h"
#include "esp_attr.h"

// Standard characteristic user description descriptor UUID
#define BLE_UUID_DESC_CUSTOM_CHAR_NAME (0x2901)
// https://bthome.io/format
#define BLE_UUID_BTHOME (0xFCD2)

/* Static variables */
static const char *tag = "BLE";
static uint8_t own_addr_type;
static QueueHandle_t rx_queue;
static uint32_t adv_interval_ms;
static volatile bool is_connected;
// Unix time, or 0 if it's unknown. Reported after waking up from deep sleep too
static RTC_DATA_ATTR uint32_t last_refresh;
static volatile uint8_t advertised_error;
// Only accessed from the NimBLE host task
static transfer_t transfer;

/* Static function declaration */
// TODO: Maybe rename these to GATT and place them in a new file?
static int ble_gap_event(struct ble_gap_event *e, void *arg);
static int gatt_svr_chr_access_custom(uint16_t conn_handle, uint16_t attr_handle,
                                      struct ble_gatt_access_ctxt *ctxt, void *arg);
static int gatt_svr_dsc_access_custom(uint16_t conn_handle, uint16_t attr_handle,
                                      struct ble_gatt_access_ctxt *ctxt, void *arg);

void ble_store_config_init(void);

// Custom UUIDs obtained from: https://www.uuidgenerator.net/
// Service UUID128: 6ff79d5c-e899-4531-90d8-5cc8adcf65a2
static const ble_uuid128_t gatt_svr_svc_custom_uuid = 
    BLE_UUID128_INIT(0xa2,0x65,0xcf,0xad,0xc8,0x5c,0xd8,0x90,
                     0x31,0x45,0x99,0xe8,0x5c,0x9d,0xf7,0x6f);
// Characteristic UUID128: 6ff79d5d-e899-4531-90d8-5cc8adcf65a2
static const ble_uuid128_t gatt_svr_chr_custom_uuid = 
    BLE_UUID128_INIT(0xa2,0x65,0xcf,0xad,0xc8,0x5c,0xd8,0x90,
                     0x31,0x45,0x99,0xe8,0x5d,0x9d,0xf7,0x6f);

static const struct ble_gatt_svc_def gatt_svr_svcs[] = {
    // Device Information Service (supported by ble_svc_dis.c)
    // Battery service (supported by ble_svc_bas.c)
    // Custom service for HA to send data to display
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &gatt_svr_svc_custom_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &gatt_svr_chr_custom_uuid.u,
                .access_cb = gatt_svr_chr_access_custom,
                // Writing without encryption makes the central pair first
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC,
                .descriptors = (struct ble_gatt_dsc_def[]) {
                    {
                        .uuid = BLE_UUID16_DECLARE(BLE_UUID_DESC_CUSTOM_CHAR_NAME),
                        .access_cb = gatt_svr_dsc_access_custom,
                        .att_flags = BLE_ATT_F_READ,
                    },
                    // No more descriptors in this characteristic
                    {0}
                },
            },
            // No more characteristics in this service
            {0}
        }
    },
    // No more services
    {0}
};

static int gatt_svr_dsc_access_custom(uint16_t conn_handle, uint16_t attr_handle, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    static const char *custom_descriptor = "HA Interface";
    if(ble_uuid_cmp(ctxt->dsc->uuid, BLE_UUID16_DECLARE(BLE_UUID_DESC_CUSTOM_CHAR_NAME)) == 0) {
        return os_mbuf_append(ctxt->om, custom_descriptor, strlen(custom_descriptor));
    }
    return BLE_ATT_ERR_UNLIKELY;
}

// Receives a frame of a message, see transfer.h for the format. If the last write is
// acknowledged, the central knows from the reply whether the whole message has been
// accepted.
static int gatt_svr_chr_access_custom(uint16_t conn_handle, uint16_t attr_handle, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    if(ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    static uint8_t frame[BLE_ATT_ATTR_MAX_LEN];
    uint16_t len;
    if(ble_hs_mbuf_to_flat(ctxt->om, frame, sizeof(frame), &len) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    char *msg = NULL;
    switch(transfer_feed(&transfer, frame, len, &msg)) {
        case TRANSFER_IN_PROGRESS:
            return 0;
        case TRANSFER_DONE:
            app_error_report(ERROR_TRANSFER, false);
            if(!xQueueSend(rx_queue, &msg, 0)) {
                ESP_LOGE(tag, "Failed to queue message");
                free(msg);
                return BLE_ATT_ERR_INSUFFICIENT_RES;
            }
            ESP_LOGI(tag, "Message received");
            return 0;
        default:
            ESP_LOGE(tag, "Invalid frame, transfer aborted");
            app_error_report(ERROR_TRANSFER, true);
            return BLE_ATT_ERR_UNLIKELY;
    }
}

/// @brief Sets what's advertised. It also takes effect while advertising
static bool set_adv_data(void) {
    const char *name = ble_svc_gap_device_name();

    // HA shows this as a BTHome sensor, but more importantly the ever changing 
    // packet ID ensures that HA's Bluetooth callback fires after each wake-up
    // (unchanged advertisements are filtered out).
    static RTC_DATA_ATTR uint8_t packet_id;
    advertised_error = app_error_get();
    // The object IDs have to be in ascending order
    const uint8_t bthome[] = {
        BLE_UUID_BTHOME & 0xFF, BLE_UUID_BTHOME >> 8,
        0x44,               // BTHome v2, not encrypted, irregular updates
        0x00, packet_id++,
        0x01, ble_svc_bas_battery_level_get(),
        0x09, advertised_error, // A count, as BTHome has no type for this
        0x50, last_refresh, last_refresh >> 8, last_refresh >> 16, last_refresh >> 24,
    };
    // Leave the last refresh out while it's unknown
    const uint8_t bthome_len = last_refresh ? sizeof(bthome) : sizeof(bthome) - 5;

    // Set the advertisement data (31 bytes max)
    int rc = ble_gap_adv_set_fields(&(struct ble_hs_adv_fields){
        // Discoverability in forthcoming advertisement and BLE-only (no
        // Bluetooth Basic Rate (BR) or Enhanced Data Rate (EDR))
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .svc_data_uuid16 = bthome,
        .svc_data_uuid16_len = bthome_len,
        .name = (uint8_t*)name,
        .name_len = strlen(name),
        .name_is_complete = true,
    });
    if(rc != 0) {
        ESP_LOGE(tag, "error setting advertisement data; rc=%d", rc);
    }
    return rc == 0;
}

/// @brief Enables advertising
static void ble_advertise(void) {
    if(!set_adv_data()) return;

    // Set the scan response data (doesn't fit inside the advertisement data)
    int rc = ble_gap_adv_rsp_set_fields(&(struct ble_hs_adv_fields){
        .uuids128 = &gatt_svr_svc_custom_uuid,
        .num_uuids128 = 1,
        .uuids128_is_complete = true,
    });
    if(rc != 0) {
        ESP_LOGE(tag, "error setting scan response data; rc=%d", rc);
        return;
    }

    // Begin advertising
    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &(struct ble_gap_adv_params){
        // Accept connections from any device (undirected)
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        // Use general discovery mode.
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = BLE_GAP_ADV_ITVL_MS(adv_interval_ms),
        .itvl_max = BLE_GAP_ADV_ITVL_MS(adv_interval_ms + adv_interval_ms/4),
    }, ble_gap_event, NULL);
    if(rc != 0) {
        ESP_LOGE(tag, "error enabling advertisement; rc=%d", rc);
    }
}

// The connection interval is up to the central. TODO: Asking for 15ms instead of the 30ms
// of macOS makes it faster, but then about 1 in 10 connections stalled for seconds
/// @brief The NimBLE host executes this callback when a GAP event occurs. The
/// application associates a GAP event callback with each connection that forms.
/// @param e The type of event being signalled.
/// @param arg Application-specified argument; unused by ble.
/// @return 0 if the application successfully handled the event; nonzero on 
/// failure. The semantics of the return code is specific to the particular GAP
/// event being signalled.
static int ble_gap_event(struct ble_gap_event *e, void *arg) {
    switch(e->type) {
        // New connection established, or connection attempt failed
        case BLE_GAP_EVENT_CONNECT:
            ESP_LOGI(tag, "connection %s; status=%d",
                     e->connect.status == 0 ? "OK" : "failed",
                     e->connect.status);
            if(e->connect.status == 0) {
                is_connected = true;
            // If the connection failed, restart the advertisement
            } else {
                ble_advertise();
            }
            return 0;
        
        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(tag, "disconnect; reason=%d", e->disconnect.reason);
            if(transfer.data != NULL) {
                ESP_LOGE(tag, "Disconnected before the whole message has arrived");
                app_error_report(ERROR_TRANSFER, true);
            }
            transfer_reset(&transfer);
            is_connected = false;
            ble_advertise();
            return 0;

        case BLE_GAP_EVENT_ENC_CHANGE:
            ESP_LOGI(tag, "encryption change; status=%d", e->enc_change.status);
            return 0;

        case BLE_GAP_EVENT_REPEAT_PAIRING: {
            // The central has lost its keys. Drop ours too and pair again.
            struct ble_gap_conn_desc desc;
            if(ble_gap_conn_find(e->repeat_pairing.conn_handle, &desc) != 0) {
                return BLE_GAP_REPEAT_PAIRING_IGNORE;
            }
            ble_store_util_delete_peer(&desc.peer_id_addr);
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }

        default:
            // TODO: Can we stringify the event?
            ESP_LOGD(tag, "Unhandled event: type=%d", e->type);
            return 0;
    }
}

// Used for debugging to track what BLE services/characteristics are reg'd
static void gatt_svr_register(struct ble_gatt_register_ctxt *ctxt, void *arg) {
    char buf[BLE_UUID_STR_LEN];

    switch (ctxt->op) {
        case BLE_GATT_REGISTER_OP_SVC:
            ESP_LOGI(tag, "registered service %s with handle=%d\n",
                     ble_uuid_to_str(ctxt->svc.svc_def->uuid, buf),
                     ctxt->svc.handle);
            break;

        case BLE_GATT_REGISTER_OP_CHR:
            ESP_LOGI(tag, "registering characteristic %s with "
                        "def_handle=%d val_handle=%d\n",
                        ble_uuid_to_str(ctxt->chr.chr_def->uuid, buf),
                        ctxt->chr.def_handle,
                        ctxt->chr.val_handle);
            break;

        case BLE_GATT_REGISTER_OP_DSC:
            ESP_LOGI(tag, "registering descriptor %s with handle=%d\n",
                        ble_uuid_to_str(ctxt->dsc.dsc_def->uuid, buf),
                        ctxt->dsc.handle);
            break;

        default:
            assert(0);
            break;
    }
}

// Executed on stack sync
static void ble_on_sync(void) {
    // TODO: Should I use random address?
    // Set a repeatable identity public address (not a random address)
    int rc = ble_hs_util_ensure_addr(false);
    assert(rc == 0);

    // Figure out address to use while advertising (no privacy for now)
    rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if(rc != 0) {
        ESP_LOGE(tag, "error determining address type; rc=%d", rc);
        return;
    }

    uint8_t addr_val[6] = {0};
    rc = ble_hs_id_copy_addr(own_addr_type, addr_val, NULL);
    ESP_LOGI(tag, "Device address: %02x:%02x:%02x:%02x:%02x:%02x", 
             addr_val[5], addr_val[4], addr_val[3], addr_val[2], addr_val[1], addr_val[0]);

    // Start advertising
    ble_advertise();
}

static void ble_host_task(void *param) {
    ESP_LOGI(tag, "BLE host task started");
    // This function only returns when nimble_port_stop() is executed.
    nimble_port_run();
    // ... if NimBLE is stopped, we need to deinit in FreeRTOS!
    nimble_port_freertos_deinit();
}

void ble_set_battery_level(uint8_t percent) {
    if(percent == ble_svc_bas_battery_level_get()) return;
    const int rc = ble_svc_bas_battery_level_set(percent);
    if(rc != 0) {
        ESP_LOGE(tag, "Error setting battery level; rc=%d", rc);
    }
    // Before the sync, ble_on_sync() is going to do this
    if(ble_hs_synced()) set_adv_data();
}

void ble_set_last_refresh(uint32_t unix_time) {
    last_refresh = unix_time;
    if(ble_hs_synced()) set_adv_data();
}

void ble_update_error(void) {
    if(app_error_get() != advertised_error && ble_hs_synced()) set_adv_data();
}

bool ble_is_connected(void) {
    return is_connected;
}

void ble_deinit(void) {
    if(nimble_port_stop() == 0) {
        nimble_port_deinit();
    }
}

void ble_init(QueueHandle_t queue, uint32_t interval_ms, uint8_t battery_percent) {
    rx_queue = queue;
    adv_interval_ms = interval_ms;

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ret = nimble_port_init();
    if (ret != ESP_OK) {
        ESP_LOGE(tag, "Failed to init NimBLE %d", ret);
        return;
    }

    ble_hs_cfg.reset_cb = NULL;
    ble_hs_cfg.sync_cb = ble_on_sync;
    ble_hs_cfg.gatts_register_cb = gatt_svr_register;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    // Encrypt the link and remember the keys. As there's no input on the device,
    // it's "Just Works" pairing: it doesn't authenticate the central.
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist   = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    // In Turkic mythology, Tengri is the sky god who watches over the world 
    int rc = ble_svc_gap_device_name_set("Tengri");
    if(rc != 0) {
        ESP_LOGE(tag, "Error setting device name; rc=%d", rc);
    }

    // Generic display
    rc = ble_svc_gap_device_appearance_set(0x0140);
    if(rc != 0) {
        ESP_LOGE(tag, "Error setting appearance; rc=%d", rc);
    }

    ble_svc_dis_init();
    rc = ble_svc_dis_model_number_set("HA Display");
    if(rc != 0) {
        ESP_LOGE(tag, "Error setting model number; rc=%d", rc);
    }

    rc = ble_svc_dis_manufacturer_name_set("David Anderle");
    if(rc != 0) {
        ESP_LOGE(tag, "Error setting manufacturer name; rc=%d", rc);
    }

    // TODO: Add version number to compilation flags
    rc = ble_svc_dis_software_revision_set("1.0.0");
    if(rc != 0) {
        ESP_LOGE(tag, "Error setting software revision; rc=%d", rc);
    }

    ble_svc_bas_init();
    ble_set_battery_level(battery_percent);

    rc = ble_gatts_count_cfg(gatt_svr_svcs);
    assert(rc == 0);
    rc = ble_gatts_add_svcs(gatt_svr_svcs);
    assert(rc == 0);

    // XXX Need to have template for store
    ble_store_config_init();
    // Link the task to FreeRTOS
    nimble_port_freertos_init(ble_host_task);
}