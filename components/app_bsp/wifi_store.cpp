#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <nvs.h>
#include <nvs_flash.h>
#include "wifi_store.h"

#define TAG           "WifiStore"
#define NVS_NAMESPACE "wifi_cfg"
#define NVS_KEY_STORE "store"
#define SD_CFG_DIR    "/sdcard/config"
#define SD_CFG_FILE   "/sdcard/config/wifi.bin"
#define STORE_MAGIC   0x57494653 /* "WIFS" */

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    wifi_record_t rec[WIFI_STORE_MAX];
} wifi_store_blob_t;

static wifi_store_blob_t s_store;
static SemaphoreHandle_t s_mutex = NULL;

/// <summary>取互斥锁</summary>
static void store_lock(void)
{
    if (s_mutex) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
}

/// <summary>放互斥锁</summary>
static void store_unlock(void)
{
    if (s_mutex) {
        xSemaphoreGive(s_mutex);
    }
}

/// <summary>计算当前最大序号</summary>
static uint32_t store_max_seq(void)
{
    uint32_t max_seq = 0;
    for (int i = 0; i < s_store.count && i < WIFI_STORE_MAX; i++) {
        if (s_store.rec[i].seq > max_seq) {
            max_seq = s_store.rec[i].seq;
        }
    }
    return max_seq;
}

/// <summary>按序号从大到小排序</summary>
static void store_sort(void)
{
    for (int i = 0; i < s_store.count; i++) {
        for (int j = i + 1; j < s_store.count; j++) {
            if (s_store.rec[j].seq > s_store.rec[i].seq) {
                wifi_record_t tmp = s_store.rec[i];
                s_store.rec[i]    = s_store.rec[j];
                s_store.rec[j]    = tmp;
            }
        }
    }
}

/// <summary>把记录写入 NVS</summary>
static esp_err_t store_save_nvs(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }
    s_store.magic   = STORE_MAGIC;
    s_store.version = 1;
    err             = nvs_set_blob(handle, NVS_KEY_STORE, &s_store, sizeof(s_store));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

/// <summary>把记录以二进制形式备份到 SD 卡（无卡时静默跳过）</summary>
static void store_save_sd(void)
{
    mkdir(SD_CFG_DIR, 0777);

    FILE *f = fopen(SD_CFG_FILE, "wb");
    if (f == NULL) {
        return;
    }
    fwrite(&s_store, 1, sizeof(s_store), f);
    fclose(f);
    ESP_LOGI(TAG, "backup written to %s", SD_CFG_FILE);
}

/// <summary>从 SD 卡恢复记录，成功返回记录条数</summary>
static int store_load_sd(void)
{
    FILE *f = fopen(SD_CFG_FILE, "rb");
    if (f == NULL) {
        return 0;
    }

    wifi_store_blob_t blob;
    memset(&blob, 0, sizeof(blob));
    size_t read_len = fread(&blob, 1, sizeof(blob), f);
    fclose(f);

    if (read_len != sizeof(blob) || blob.magic != STORE_MAGIC || blob.count > WIFI_STORE_MAX) {
        ESP_LOGW(TAG, "backup file invalid");
        return 0;
    }

    s_store       = blob;
    s_store.count = blob.count;
    store_sort();
    if (s_store.count > 0) {
        ESP_LOGI(TAG, "restored %u records from SD", (unsigned)s_store.count);
    }
    return (int)s_store.count;
}

esp_err_t WifiStore_Init(void)
{
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
    }
    memset(&s_store, 0, sizeof(s_store));

    nvs_handle_t handle;
    bool loaded = false;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        size_t len = sizeof(s_store);
        if (nvs_get_blob(handle, NVS_KEY_STORE, &s_store, &len) == ESP_OK &&
            len == sizeof(s_store) && s_store.magic == STORE_MAGIC &&
            s_store.count <= WIFI_STORE_MAX) {
            loaded = true;
        }
        nvs_close(handle);
    }

    if (!loaded) {
        memset(&s_store, 0, sizeof(s_store));
        if (store_load_sd() > 0) {
            store_save_nvs();
        }
    } else {
        store_sort();
        ESP_LOGI(TAG, "loaded %u records from NVS", (unsigned)s_store.count);
    }
    return ESP_OK;
}

int WifiStore_Count(void)
{
    store_lock();
    int count = (int)s_store.count;
    store_unlock();
    return count;
}

const wifi_record_t *WifiStore_Get(int index)
{
    if (index < 0 || index >= (int)s_store.count || index >= WIFI_STORE_MAX) {
        return NULL;
    }
    return &s_store.rec[index];
}

const wifi_record_t *WifiStore_Find(const char *ssid)
{
    if (ssid == NULL) {
        return NULL;
    }
    for (int i = 0; i < s_store.count && i < WIFI_STORE_MAX; i++) {
        if (strcmp(s_store.rec[i].ssid, ssid) == 0) {
            return &s_store.rec[i];
        }
    }
    return NULL;
}

esp_err_t WifiStore_Save(const char *ssid, const char *password)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    store_lock();
    uint32_t seq = store_max_seq() + 1;

    int index = -1;
    for (int i = 0; i < s_store.count && i < WIFI_STORE_MAX; i++) {
        if (strcmp(s_store.rec[i].ssid, ssid) == 0) {
            index = i;
            break;
        }
    }

    if (index < 0) {
        if (s_store.count < WIFI_STORE_MAX) {
            index = s_store.count;
            s_store.count++;
        } else {
            index = WIFI_STORE_MAX - 1;  // 淘汰最久未使用的一条
        }
        memset(&s_store.rec[index], 0, sizeof(wifi_record_t));
        strncpy(s_store.rec[index].ssid, ssid, sizeof(s_store.rec[index].ssid) - 1);
    }

    if (password != NULL) {
        memset(s_store.rec[index].password, 0, sizeof(s_store.rec[index].password));
        strncpy(s_store.rec[index].password, password, sizeof(s_store.rec[index].password) - 1);
    }
    s_store.rec[index].seq = seq;
    store_sort();

    esp_err_t err = store_save_nvs();
    store_save_sd();
    store_unlock();

    ESP_LOGI(TAG, "saved \"%s\", total %u records", ssid, (unsigned)s_store.count);
    return err;
}

esp_err_t WifiStore_Remove(const char *ssid)
{
    if (ssid == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    store_lock();
    bool found = false;
    for (int i = 0; i < s_store.count && i < WIFI_STORE_MAX; i++) {
        if (strcmp(s_store.rec[i].ssid, ssid) == 0) {
            for (int j = i; j < (int)s_store.count - 1; j++) {
                s_store.rec[j] = s_store.rec[j + 1];
            }
            s_store.count--;
            memset(&s_store.rec[s_store.count], 0, sizeof(wifi_record_t));
            found = true;
            break;
        }
    }
    if (found) {
        store_save_nvs();
        store_save_sd();
    }
    store_unlock();
    return found ? ESP_OK : ESP_ERR_NOT_FOUND;
}

void WifiStore_Clear(void)
{
    store_lock();
    memset(&s_store, 0, sizeof(s_store));
    store_save_nvs();
    store_save_sd();
    store_unlock();
    ESP_LOGI(TAG, "all records cleared");
}
