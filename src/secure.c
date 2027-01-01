#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "psa/crypto.h"
#include "secure.h"

static const char *const tag = "SECURE";

#define TAG_LEN (16)
#define MIC_LEN (4)
#define ADV_ALG PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, MIC_LEN)

static nvs_handle_t nvs;
// The Bluetooth task decrypts, while the UI task may forget the key
static SemaphoreHandle_t mutex;
static bool is_paired;
// Stays the same in deep sleep, as it's on the screen
static RTC_DATA_ATTR uint8_t setup_key[SECURE_KEY_LEN];
static psa_key_id_t msg_key, adv_key;
static uint64_t last_counter;

// A nonce must never be used twice, not even after a power loss. To spare the flash, it's
// only saved once in this many, and the rest of them is skipped after a reset
#define ADV_COUNTER_BLOCK (1024)
static RTC_DATA_ATTR uint32_t adv_counter, adv_counter_end;

static psa_key_id_t derive_key(const uint8_t *key, const char *label, size_t len, psa_algorithm_t alg, psa_key_usage_t usage) {
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
    psa_set_key_algorithm(&attr, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_key_id_t master = PSA_KEY_ID_NULL, id = PSA_KEY_ID_NULL;
    uint8_t mac[32];
    size_t mac_len;
    if(psa_import_key(&attr, key, SECURE_KEY_LEN, &master) == PSA_SUCCESS &&
       psa_mac_compute(master, PSA_ALG_HMAC(PSA_ALG_SHA_256), (const uint8_t *)label, strlen(label),
                       mac, sizeof(mac), &mac_len) == PSA_SUCCESS) {
        attr = psa_key_attributes_init();
        psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
        psa_set_key_algorithm(&attr, alg);
        psa_set_key_usage_flags(&attr, usage);
        psa_import_key(&attr, mac, len, &id);
    }
    psa_destroy_key(master);
    if(id == PSA_KEY_ID_NULL) ESP_LOGE(tag, "Failed to derive a key");
    return id;
}

static void use_key(const uint8_t *key) {
    psa_destroy_key(msg_key);
    psa_destroy_key(adv_key);
    msg_key = derive_key(key, "eink v2 msg", 32, PSA_ALG_GCM, PSA_KEY_USAGE_DECRYPT);
    adv_key = derive_key(key, "eink v2 bthome", 16, ADV_ALG, PSA_KEY_USAGE_ENCRYPT);
}

static void use_setup_key(bool is_new) {
    is_paired = false;
    last_counter = 0;
    if(is_new) esp_fill_random(setup_key, sizeof(setup_key));
    use_key(setup_key);
}

void secure_init(void) {
    static StaticSemaphore_t mutex_ctrl;
    mutex = xSemaphoreCreateMutexStatic(&mutex_ctrl);
    psa_crypto_init();
    if(nvs_open("secure", NVS_READWRITE, &nvs) != ESP_OK) ESP_LOGE(tag, "Failed to open the storage");

    uint8_t key[SECURE_KEY_LEN];
    size_t len = sizeof(key);
    is_paired = nvs_get_blob(nvs, "key", key, &len) == ESP_OK && len == sizeof(key);
    if(is_paired) {
        nvs_get_u64(nvs, "counter", &last_counter);
        use_key(key);
    } else {
        static const uint8_t none[SECURE_KEY_LEN];
        use_setup_key(memcmp(setup_key, none, sizeof(none)) == 0);
    }
}

bool secure_is_paired(void) {
    return is_paired;
}

void secure_forget(void) {
    xSemaphoreTake(mutex, portMAX_DELAY);
    nvs_erase_key(nvs, "key");
    nvs_erase_key(nvs, "counter");
    nvs_commit(nvs);
    use_setup_key(true);
    xSemaphoreGive(mutex);
}

void secure_get_setup_key(char out[2*SECURE_KEY_LEN + 1]) {
    for(int i = 0; i < SECURE_KEY_LEN; i++) sprintf(&out[2*i], "%02x", setup_key[i]);
}

static secure_result_t pair(const uint8_t *key) {
    // The counter starts again with the new key. Save it first, in case the power is lost
    if(nvs_set_u64(nvs, "counter", 0) != ESP_OK || nvs_set_blob(nvs, "key", key, SECURE_KEY_LEN) != ESP_OK ||
       nvs_commit(nvs) != ESP_OK) {
        ESP_LOGE(tag, "Failed to save the key");
        return SECURE_FAILED;
    }
    last_counter = 0;
    is_paired = true;
    memset(setup_key, 0, sizeof(setup_key));
    use_key(key);
    ESP_LOGI(tag, "Paired");
    return SECURE_PAIRED;
}

static secure_result_t open_locked(const transfer_t *t, char *plain) {
    uint64_t counter;
    memcpy(&counter, &t->start[6], sizeof(counter));
    size_t len;
    const psa_status_t status = psa_aead_decrypt(msg_key, PSA_ALG_GCM, &t->start[14], 12, t->start, sizeof(t->start),
                                                 t->data, t->length, (uint8_t *)plain, t->length, &len);
    if(status != PSA_SUCCESS) {
        ESP_LOGW(tag, "Failed to decrypt the message: %d", (int)status);
        return status == PSA_ERROR_INVALID_SIGNATURE || status == PSA_ERROR_INVALID_ARGUMENT ? SECURE_WRONG_KEY : SECURE_FAILED;
    }
    if(!is_paired) return len == SECURE_KEY_LEN ? pair((const uint8_t *)plain) : SECURE_WRONG_KEY;
    if(counter <= last_counter) return SECURE_OLD;

    // Before it's used, otherwise a power loss at the right time would let it be sent again
    if(nvs_set_u64(nvs, "counter", counter) != ESP_OK || nvs_commit(nvs) != ESP_OK) return SECURE_FAILED;
    last_counter = counter;
    plain[len] = '\0';
    return SECURE_MESSAGE;
}

secure_result_t secure_open(const transfer_t *t, char **out) {
    if(t->length <= TAG_LEN) return SECURE_WRONG_KEY;
    // The tag leaves space for the '\0'
    char *plain = malloc(t->length);
    if(plain == NULL) return SECURE_FAILED;

    xSemaphoreTake(mutex, portMAX_DELAY);
    const secure_result_t result = open_locked(t, plain);
    xSemaphoreGive(mutex);

    if(result == SECURE_MESSAGE) *out = plain;
    else free(plain);
    return result;
}

static bool next_adv_counter(uint32_t *counter) {
    if(adv_counter == adv_counter_end) {
        nvs_get_u32(nvs, "adv_counter", &adv_counter);
        adv_counter_end = adv_counter + ADV_COUNTER_BLOCK;
        if(nvs_set_u32(nvs, "adv_counter", adv_counter_end) != ESP_OK || nvs_commit(nvs) != ESP_OK) {
            adv_counter_end = adv_counter;
            return false;
        }
    }
    *counter = adv_counter++;
    return true;
}

bool secure_seal_adv(const uint8_t addr[6], uint8_t device_info, const uint8_t *objects, size_t len, uint8_t *out) {
    xSemaphoreTake(mutex, portMAX_DELAY);
    uint32_t counter;
    bool ok = next_adv_counter(&counter);
    if(ok) {
        uint8_t nonce[13] = { [6] = 0xD2, 0xFC, device_info };
        memcpy(nonce, addr, 6);
        memcpy(&nonce[9], &counter, sizeof(counter));
        // Ciphertext, counter, MIC. PSA puts the MIC right after the ciphertext
        size_t sealed_len;
        ok = psa_aead_encrypt(adv_key, ADV_ALG, nonce, sizeof(nonce), NULL, 0, objects, len,
                              out, len + MIC_LEN, &sealed_len) == PSA_SUCCESS;
        memcpy(&out[len + sizeof(counter)], &out[len], MIC_LEN);
        memcpy(&out[len], &counter, sizeof(counter));
    }
    xSemaphoreGive(mutex);
    if(!ok) ESP_LOGE(tag, "Failed to encrypt the advertisement");
    return ok;
}
