#include <stdio.h>
#include <string.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <esp_wifi_default.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "wifi_mgr.h"

#define TAG "WifiMgr"

/* 配网热点固定密码 */
#define PROV_AP_PASSWORD "12345678"

/* 断线重连：首次等待、退避上限、单次连接超时 */
#define RECONNECT_MIN_MS    2000
#define RECONNECT_MAX_MS    30000
#define RECONNECT_TIMEOUT_MS 10000

#define BIT_STA_CONNECTED BIT0
#define BIT_STA_FAILED    BIT1

static EventGroupHandle_t s_event = NULL;
static SemaphoreHandle_t s_lock   = NULL;
static esp_netif_t *s_netif_sta = NULL;
static esp_netif_t *s_netif_ap  = NULL;
static volatile uint8_t s_last_reason = 0;
static char s_ip[16]    = {0};
static char s_ssid[33]  = {0};
static bool s_ap_on     = false;
static char s_ap_ssid[33] = {0};

/* 断线自动重连状态 */
static bool s_auto_reconnect   = true;   /* 是否允许自动重连（配网期间临时关闭） */
static volatile bool s_connecting = false; /* 是否有连接流程正在进行 */
static char s_target_ssid[33]  = {0};    /* 最近一次连接成功的网络，用于断线重连 */
static char s_target_pass[65]  = {0};
static SemaphoreHandle_t s_reconnect_sem = NULL;
static TaskHandle_t s_reconnect_task = NULL;

static void wifi_reconnect_task(void *arg);

/// <summary>WiFi / IP 事件回调</summary>
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = (wifi_event_sta_disconnected_t *)data;
        s_last_reason                    = e->reason;
        s_ip[0]                          = '\0';
        xEventGroupSetBits(s_event, BIT_STA_FAILED);

        /* 非连接流程中的意外断线（如路由器重启）交给后台任务重连 */
        if (s_auto_reconnect && !s_connecting && s_target_ssid[0] != '\0' &&
            s_reconnect_sem != NULL) {
            ESP_LOGW(TAG, "sta disconnected, reason=%u, will reconnect", e->reason);
            xSemaphoreGive(s_reconnect_sem);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(s_event, BIT_STA_CONNECTED);
    }
}

/// <summary>断开原因码归类</summary>
static wifi_fail_t wifi_map_reason(uint8_t reason)
{
    switch (reason) {
    case 201:  // NO_AP_FOUND
    case 205:  // NO_AP_FOUND_W_COMPATIBLE_SECURITY
    case 206:  // NO_AP_FOUND_IN_AUTHMODE_THRESHOLD
    case 207:  // NO_AP_FOUND_IN_RSSI_THRESHOLD
        return WIFI_FAIL_NO_AP;
    case 202:  // AUTH_FAIL
    case 14:   // MIC_FAILURE
    case 15:   // 4WAY_HANDSHAKE_TIMEOUT
    case 204:  // HANDSHAKE_TIMEOUT
        return WIFI_FAIL_PASSWORD;
    case 203:  // ASSOC_FAIL
    case 2:    // AUTH_EXPIRE
        return WIFI_FAIL_REJECTED;
    default:
        return WIFI_FAIL_UNKNOWN;
    }
}

esp_err_t WifiMgr_Init(void)
{
    if (s_event == NULL) {
        s_event = xEventGroupCreate();
    }
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (s_reconnect_sem == NULL) {
        s_reconnect_sem = xSemaphoreCreateBinary();
    }

    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "RLCD-Setup-%02X%02X", mac[4], mac[5]);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    if (s_netif_sta == NULL) {
        s_netif_sta = esp_netif_create_default_wifi_sta();
    }

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        wifi_event_handler, NULL, NULL));

    /* WiFi 配置由本模块管理，不依赖 NVS 持久化 */
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    if (s_reconnect_sem != NULL && s_reconnect_task == NULL) {
        xTaskCreate(wifi_reconnect_task, "wifi_recon", 4096, NULL, 3, &s_reconnect_task);
    }

    ESP_LOGI(TAG, "init done, AP SSID = %s", s_ap_ssid);
    return ESP_OK;
}

bool WifiMgr_StaConnected(void)
{
    return s_ip[0] != '\0';
}

const char *WifiMgr_GetIp(void)
{
    return WifiMgr_StaConnected() ? s_ip : NULL;
}

const char *WifiMgr_GetSsid(void)
{
    return s_ssid;
}

int WifiMgr_GetRssi(void)
{
    if (!WifiMgr_StaConnected()) {
        return -127;
    }
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return -127;
    }
    return ap.rssi;
}

esp_err_t WifiMgr_StartAp(void)
{
    if (s_ap_on) {
        return ESP_OK;
    }
    if (s_netif_ap == NULL) {
        s_netif_ap = esp_netif_create_default_wifi_ap();
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

    wifi_config_t ap_cfg = {};
    strncpy((char *)ap_cfg.ap.ssid, s_ap_ssid, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid_len       = strlen(s_ap_ssid);
    ap_cfg.ap.channel        = 1;
    ap_cfg.ap.max_connection = 4;
    ap_cfg.ap.authmode       = WIFI_AUTH_WPA2_PSK;
    strncpy((char *)ap_cfg.ap.password, PROV_AP_PASSWORD, sizeof(ap_cfg.ap.password));

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    s_ap_on = true;
    ESP_LOGI(TAG, "softap started: %s", s_ap_ssid);
    return ESP_OK;
}

esp_err_t WifiMgr_StopAp(void)
{
    if (!s_ap_on) {
        return ESP_OK;
    }
    s_ap_on = false;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_LOGI(TAG, "softap stopped");
    return ESP_OK;
}

bool WifiMgr_ApOn(void)
{
    return s_ap_on;
}

const char *WifiMgr_GetApSsid(void)
{
    return s_ap_ssid;
}

const char *WifiMgr_GetApPassword(void)
{
    return PROV_AP_PASSWORD;
}

esp_err_t WifiMgr_Scan(wifi_ap_record_t *out, uint16_t max_count, uint16_t *count)
{
    if (out == NULL || count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *count = 0;

    wifi_scan_config_t scan_cfg = {};
    scan_cfg.show_hidden       = false;
    scan_cfg.scan_type         = WIFI_SCAN_TYPE_ACTIVE;

    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan start failed: %s", esp_err_to_name(err));
        return err;
    }

    uint16_t num = max_count;
    err          = esp_wifi_scan_get_ap_records(&num, out);
    if (err == ESP_OK) {
        *count = num;
    }
    ESP_LOGI(TAG, "scan done, %u AP found", (unsigned)num);
    return err;
}

esp_err_t WifiMgr_Connect(const char *ssid, const char *password, int timeout_ms,
                          wifi_fail_t *fail)
{
    if (fail) {
        *fail = WIFI_FAIL_NONE;
    }
    if (ssid == NULL || ssid[0] == '\0') {
        if (fail) {
            *fail = WIFI_FAIL_UNKNOWN;
        }
        return ESP_ERR_INVALID_ARG;
    }

    /* 同一时刻只允许一个连接流程 */
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    s_connecting = true;

    wifi_config_t sta_cfg = {};
    strncpy((char *)sta_cfg.sta.ssid, ssid, sizeof(sta_cfg.sta.ssid) - 1);
    if (password != NULL) {
        strncpy((char *)sta_cfg.sta.password, password, sizeof(sta_cfg.sta.password) - 1);
    }
    sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    sta_cfg.sta.pmf_cfg.capable    = true;
    sta_cfg.sta.pmf_cfg.required   = false;

    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set sta config failed: %s", esp_err_to_name(err));
        if (fail) {
            *fail = WIFI_FAIL_UNKNOWN;
        }
        s_connecting = false;
        if (s_lock) {
            xSemaphoreGive(s_lock);
        }
        return err;
    }

    wifi_fail_t result   = WIFI_FAIL_TIMEOUT;
    int64_t deadline     = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    const int max_attempt = 2;

    for (int attempt = 0; attempt < max_attempt; attempt++) {
        xEventGroupClearBits(s_event, BIT_STA_CONNECTED | BIT_STA_FAILED);
        s_last_reason = 0;
        s_ip[0]       = '\0';

        err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "connect call failed: %s", esp_err_to_name(err));
        }

        bool done = false;
        while (!done) {
            int64_t remain = deadline - esp_timer_get_time();
            if (remain <= 0) {
                result = WIFI_FAIL_TIMEOUT;
                break;
            }
            EventBits_t bits = xEventGroupWaitBits(s_event, BIT_STA_CONNECTED | BIT_STA_FAILED,
                                                   pdFALSE, pdFALSE,
                                                   pdMS_TO_TICKS(remain / 1000));
            if (bits & BIT_STA_CONNECTED) {
                if (fail) {
                    *fail = WIFI_FAIL_NONE;
                }
                strncpy(s_ssid, ssid, sizeof(s_ssid) - 1);
                /* 记录成功连接的网络，断线后据此自动重连 */
                strncpy(s_target_ssid, ssid, sizeof(s_target_ssid) - 1);
                s_target_pass[0] = '\0';
                if (password != NULL) {
                    strncpy(s_target_pass, password, sizeof(s_target_pass) - 1);
                }
                s_connecting = false;
                ESP_LOGI(TAG, "connected \"%s\", ip = %s", ssid, s_ip);
                if (s_lock) {
                    xSemaphoreGive(s_lock);
                }
                return ESP_OK;
            }
            if (bits & BIT_STA_FAILED) {
                result = wifi_map_reason(s_last_reason);
                done   = true;
            }
        }

        ESP_LOGW(TAG, "attempt %d failed, reason=%u -> %d", attempt + 1, s_last_reason, result);
        if (result == WIFI_FAIL_PASSWORD || result == WIFI_FAIL_REJECTED) {
            break;
        }
        if (esp_timer_get_time() >= deadline) {
            break;
        }
    }

    esp_wifi_disconnect();
    s_connecting = false;
    if (fail) {
        *fail = result;
    }
    if (s_lock) {
        xSemaphoreGive(s_lock);
    }
    return ESP_FAIL;
}

void WifiMgr_Disconnect(void)
{
    /* 主动断开时关闭自动重连，避免又被后台任务连回去 */
    s_auto_reconnect = false;
    esp_wifi_disconnect();
    s_ip[0] = '\0';
}

void WifiMgr_SetAutoReconnect(bool enable)
{
    s_auto_reconnect = enable;
    if (enable && s_target_ssid[0] != '\0' && !WifiMgr_StaConnected() &&
        s_reconnect_sem != NULL) {
        xSemaphoreGive(s_reconnect_sem);
    }
}

/// <summary>断线重连任务：按指数退避反复尝试恢复最近一次连接成功的网络</summary>
static void wifi_reconnect_task(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_reconnect_sem, portMAX_DELAY);

        uint32_t delay_ms = RECONNECT_MIN_MS;
        while (s_auto_reconnect && s_target_ssid[0] != '\0' && !WifiMgr_StaConnected()) {
            vTaskDelay(pdMS_TO_TICKS(delay_ms));
            if (!s_auto_reconnect || s_target_ssid[0] == '\0' || WifiMgr_StaConnected()) {
                break;
            }

            ESP_LOGI(TAG, "reconnecting \"%s\"", s_target_ssid);
            wifi_fail_t fail = WIFI_FAIL_NONE;
            if (WifiMgr_Connect(s_target_ssid, s_target_pass, RECONNECT_TIMEOUT_MS, &fail) ==
                ESP_OK) {
                ESP_LOGI(TAG, "reconnect ok, ip = %s", s_ip);
                break;
            }

            ESP_LOGW(TAG, "reconnect failed: %s, next try in %u ms", WifiMgr_ReasonText(fail),
                     (unsigned)delay_ms);
            delay_ms = (delay_ms < RECONNECT_MAX_MS / 2) ? delay_ms * 2 : RECONNECT_MAX_MS;
        }
    }
}

const char *WifiMgr_ReasonText(wifi_fail_t fail)
{
    switch (fail) {
    case WIFI_FAIL_NONE:
        return "连接成功";
    case WIFI_FAIL_TIMEOUT:
        return "连接超时";
    case WIFI_FAIL_NO_AP:
        return "找不到该 WiFi";
    case WIFI_FAIL_PASSWORD:
        return "WiFi 密码错误";
    case WIFI_FAIL_REJECTED:
        return "热点拒绝连接";
    default:
        return "连接失败";
    }
}
