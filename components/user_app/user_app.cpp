#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <esp_log.h>
#include <esp_sntp.h>
#include <nvs_flash.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "user_app.h"
#include "user_config.h"
#include "i2c_bsp.h"
#include "i2c_equipment.h"
#include "rtc_bsp.h"
#include "sdcard_bsp.h"
#include "adc_bsp.h"
#include "button_bsp.h"
#include "lvgl_bsp.h"
#include "ui_bsp.h"
#include "wifi_mgr.h"
#include "wifi_store.h"
#include "stock_mgr.h"
#include "provision.h"

#define TAG "UserApp"

/* 时间有效性下限：2020-09-13，早于该时间视为未校时 */
#define TIME_VALID_BASE 1600000000

/* RTC 年份寄存器只有低 3 位可写，完整年份存 NVS */
#define NVS_NS_RTC   "rtc_cfg"
#define NVS_KEY_YEAR "year"

/// <summary>读取 NVS 中保存的年份，无效时返回 0</summary>
static uint16_t rtc_year_load(void)
{
    nvs_handle_t h;
    uint16_t y = 0;
    if (nvs_open(NVS_NS_RTC, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u16(h, NVS_KEY_YEAR, &y);
        nvs_close(h);
    }
    return y;
}

/// <summary>把完整年份保存到 NVS</summary>
static void rtc_year_save(uint16_t y)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_RTC, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u16(h, NVS_KEY_YEAR, y);
        nvs_commit(h);
        nvs_close(h);
    }
}

static I2cMasterBus *s_i2c    = NULL;
static Shtc3Port *s_shtc3     = NULL;
static Pcf85063Port *s_rtc    = NULL;
static CustomSDPort *s_sd     = NULL;
static bool s_sd_ready        = false;
static uint8_t s_battery      = 0;
static int s_wifi_bars        = 0;

static bool s_temp_valid      = false;
static float s_temp           = 0.0f;
static float s_humi           = 0.0f;

static bool s_setup_shown     = false;
static bool s_success_done    = false;
static TickType_t s_success_tick = 0;

/// <summary>校时任务：SNTP 成功后写回 RTC</summary>
static void time_sync_task(void *arg)
{
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "pool.ntp.org");
    esp_sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
    esp_sntp_init();

    /* 必须等 SNTP 真正同步完成：开机时 RTC 已给出时间，
       不能用系统时间是否有效来判断，否则会立刻跳过等待、把 RTC 时间当成校时结果 */
    bool synced = false;
    for (int i = 0; i < 60; i++) { /* 最多等待 15 秒 */
        if (esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
            synced = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }

    if (synced) {
        time_t now = time(NULL);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        if (s_rtc != NULL) {
            s_rtc->Write(&tm_now);
            rtc_year_save((uint16_t)(tm_now.tm_year + 1900));
        }
        ESP_LOGI(TAG, "sntp synced: %04d-%02d-%02d %02d:%02d:%02d", tm_now.tm_year + 1900,
                 tm_now.tm_mon + 1, tm_now.tm_mday, tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
    } else {
        ESP_LOGW(TAG, "sntp timeout, rtc keeps running");
    }

    esp_sntp_stop();
    vTaskDelete(NULL);
}

/// <summary>开机自动重连已保存的 WiFi（后台任务，失败后退避重试，直到连上）</summary>
static void wifi_auto_connect_task(void *arg)
{
    if (WifiStore_Count() == 0) {
        ESP_LOGI(TAG, "no saved wifi, skip auto connect");
        vTaskDelete(NULL);
        return;
    }

    for (;;) {
        /* 已由配网流程连上 */
        if (WifiMgr_StaConnected()) {
            vTaskDelete(NULL);
            return;
        }
        if (Provision_IsRunning()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        int  count     = WifiStore_Count();
        bool connected = false;

        for (int i = 0; i < count; i++) {
            if (Provision_IsRunning() || WifiMgr_StaConnected()) {
                break;  // 用户已进入配网页 / 已连上，停止自动重连
            }
            const wifi_record_t *rec = WifiStore_Get(i);
            if (rec == NULL || rec->ssid[0] == '\0') {
                continue;
            }

            wifi_fail_t fail = WIFI_FAIL_NONE;
            if (WifiMgr_Connect(rec->ssid, rec->password, 10000, &fail) == ESP_OK) {
                connected = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(300));
        }

        if (connected) {
            ESP_LOGI(TAG, "auto connected \"%s\"", WifiMgr_GetSsid());
            xTaskCreate(time_sync_task, "time_sync", 4096, NULL, 4, NULL);
            vTaskDelete(NULL);
            return;
        }

        if (!Provision_IsRunning()) {
            /* 路由器可能还没启动，退避后重试，保证开机早于路由器时也能自动连上 */
            ESP_LOGW(TAG, "auto connect failed, retry in 30s");
            vTaskDelay(pdMS_TO_TICKS(30000));
        }
    }
}

/// <summary>刷新主界面时钟</summary>
static void update_clock_ui(void)
{
    time_t now = time(NULL);
    bool valid = (now > TIME_VALID_BASE);

    struct tm tm_now;
    localtime_r(&now, &tm_now);

    UI_MainSetTime(valid, tm_now.tm_hour, tm_now.tm_min);
    UI_MainSetDate(valid, tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday, tm_now.tm_wday);
}

/// <summary>按 RSSI 换算 0~4 格信号</summary>
static int wifi_bars_from_rssi(int rssi)
{
    if (rssi >= -55) {
        return 4;
    }
    if (rssi >= -65) {
        return 3;
    }
    if (rssi >= -75) {
        return 2;
    }
    return (rssi > -127) ? 1 : 0;
}

/// <summary>刷新主界面状态栏</summary>
static void update_status_ui(void)
{
    bool connected = WifiMgr_StaConnected();
    UI_MainSetWifi(connected, connected ? s_wifi_bars : 0);
    UI_MainSetBattery(s_battery);
}

/// <summary>刷新主界面右侧股票区</summary>
static void update_stock_ui(void)
{
    int count = StockMgr_ViewCount();
    UI_MainSetStockCount(count);
    for (int i = 0; i < count; i++) {
        stock_view_t view;
        if (StockMgr_GetView(i, &view)) {
            UI_MainSetStockRow(i, view.name, view.code, view.price, view.amt, view.chg, view.up);
        }
    }
}

/// <summary>刷新左下角两只指数的折线与涨跌</summary>
static void update_index_ui(void)
{
    int count = StockMgr_IndexCount();
    for (int i = 0; i < count; i++) {
        index_view_t view;
        if (StockMgr_GetIndex(i, &view)) {
            UI_MainSetIndex(i, view.name, view.price, view.chg, view.ys, view.count,
                            view.base_valid, view.base_y);
        }
    }
}

/// <summary>刷新设置页（设备信息 + 状态框 + 二维码）</summary>
static void refresh_setup_page(void)
{
    prov_info_t info;
    Provision_GetInfo(&info);

    char line1[64];
    char line2[64];
    char line3[64];

    if (info.ap_mode) {
        snprintf(line1, sizeof(line1), "热点 %s", info.ap_ssid);
        snprintf(line2, sizeof(line2), "密码 %s", info.ap_password);
        snprintf(line3, sizeof(line3), "地址 %s", info.qr_text);
        UI_SetupSetMode("热点模式");
    } else {
        snprintf(line1, sizeof(line1), "已连 %s", WifiMgr_GetSsid());
        snprintf(line2, sizeof(line2), "地址 %s", info.qr_text);
        snprintf(line3, sizeof(line3), "手机需在同一 WiFi");
        UI_SetupSetMode("局域网模式");
    }
    UI_SetupSetInfo(line1, line2, line3);
    UI_SetupSetQr(info.qr_text);

    char main_text[80];
    char sub_text[80];
    switch (info.state) {
    case PROV_STATE_CONNECTING:
        snprintf(main_text, sizeof(main_text), "正在连接 %s", info.ssid);
        snprintf(sub_text, sizeof(sub_text), "最长等待 15 秒");
        break;
    case PROV_STATE_SUCCESS:
        snprintf(main_text, sizeof(main_text), "√ 连接成功");
        snprintf(sub_text, sizeof(sub_text), "%s  IP %s", info.ssid, info.ip);
        break;
    case PROV_STATE_FAILED:
        snprintf(main_text, sizeof(main_text), "× %s", info.message);
        snprintf(sub_text, sizeof(sub_text), "请在手机上重新输入");
        break;
    case PROV_STATE_READY:
    default:
        snprintf(main_text, sizeof(main_text), "等待手机配置");
        if (info.ap_mode) {
            snprintf(sub_text, sizeof(sub_text), "请连接上方热点后扫码");
        } else {
            snprintf(sub_text, sizeof(sub_text), "手机扫码即可打开配置页");
        }
        break;
    }
    UI_SetupSetStatus(main_text, sub_text);
}

/// <summary>处理成功后的 1.5 秒停留并回到主界面</summary>
static void check_provision_success(void)
{
    if (!s_setup_shown) {
        return;
    }

    prov_info_t info;
    Provision_GetInfo(&info);

    if (info.state == PROV_STATE_SUCCESS && !s_success_done) {
        s_success_done = true;
        s_success_tick = xTaskGetTickCount();
        xTaskCreate(time_sync_task, "time_sync", 4096, NULL, 4, NULL);
    }

    if (s_success_done && (xTaskGetTickCount() - s_success_tick) >= pdMS_TO_TICKS(1500)) {
        Provision_Stop();
        UI_MainShow();
        s_setup_shown  = false;
        s_success_done = false;
        ESP_LOGI(TAG, "back to main screen");
    }
}

/// <summary>KEY 单击：主界面 / 设置页互切</summary>
static void handle_key_click(void)
{
    if (!s_setup_shown) {
        if (Provision_Start() == ESP_OK) {
            s_setup_shown  = true;
            s_success_done = false;
            UI_SetupShow();
            refresh_setup_page();
            ESP_LOGI(TAG, "enter setup page");
        }
        return;
    }

    prov_info_t info;
    Provision_GetInfo(&info);
    if (info.state == PROV_STATE_CONNECTING) {
        ESP_LOGW(TAG, "connecting, key ignored");
        return;
    }

    Provision_Stop();
    UI_MainShow();
    s_setup_shown = false;
    ESP_LOGI(TAG, "back to main page");
}

/// <summary>业务主循环：按键 / 采集 / 界面刷新</summary>
static void user_task(void *arg)
{
    TickType_t last_sensor  = 0;
    TickType_t last_battery = 0;
    TickType_t last_rssi    = 0;

    for (;;) {
        /* 按键事件 */
        if (xEventGroupGetBits(GP18ButtonGroups) & set_bit_button(0)) {
            xEventGroupClearBits(GP18ButtonGroups, set_bit_button(0));
            if (Lvgl_lock(500)) {
                handle_key_click();
                Lvgl_unlock();
            }
        }

        /* 温湿度每 10 秒采集一次 */
        if ((xTaskGetTickCount() - last_sensor) >= pdMS_TO_TICKS(10000)) {
            last_sensor = xTaskGetTickCount();
            float t = 0.0f;
            float h = 0.0f;
            bool ok = (s_shtc3 != NULL) && (s_shtc3->Shtc3_ReadTempHumi(&t, &h) == 0);
            s_temp_valid = ok;
            if (ok) {
                s_temp = t;
                s_humi = h;
            } else {
                ESP_LOGW(TAG, "shtc3 read failed");
            }
        }

        /* 电量每 60 秒采样一次 */
        if ((xTaskGetTickCount() - last_battery) >= pdMS_TO_TICKS(60000)) {
            last_battery = xTaskGetTickCount();
            s_battery     = Adc_GetBatteryLevel();
            ESP_LOGI(TAG, "battery: %.2f V, %u%%", Adc_GetBatteryVoltage(), (unsigned)s_battery);
        }

        /* WiFi 信号强度每 5 秒更新一次 */
        if ((xTaskGetTickCount() - last_rssi) >= pdMS_TO_TICKS(5000)) {
            last_rssi   = xTaskGetTickCount();
            s_wifi_bars = wifi_bars_from_rssi(WifiMgr_GetRssi());
        }

        /* 界面刷新 */
        if (Lvgl_lock(500)) {
            update_clock_ui();
            update_status_ui();
            update_stock_ui();
            update_index_ui();
            UI_MainSetTempHumi(s_temp_valid, s_temp, s_humi);
            if (s_setup_shown) {
                refresh_setup_page();
                check_provision_success();
            }
            Lvgl_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

extern "C" void UserApp_AppInit(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    setenv("TZ", "CST-8", 1);
    tzset();

    /* I2C：SHTC3 + PCF85063 */
    s_i2c   = new I2cMasterBus(ESP32_I2C_SCL_PIN, ESP32_I2C_SDA_PIN, 0);
    s_shtc3 = new Shtc3Port(*s_i2c);
    s_rtc   = new Pcf85063Port(*s_i2c);

    if (s_rtc->Begin()) {
        struct tm tm_rtc;
        if (s_rtc->Read(&tm_rtc)) {
            /* 用 NVS 里保存的完整年份校正 RTC 只能表示 3 位的年份 */
            uint16_t y = rtc_year_load();
            if (y >= 2020 && y <= 2099) {
                tm_rtc.tm_year = (int)y - 1900;
            }
            struct timeval tv;
            tv.tv_sec  = mktime(&tm_rtc);
            tv.tv_usec = 0;
            settimeofday(&tv, NULL);
            ESP_LOGI(TAG, "rtc time: %04d-%02d-%02d %02d:%02d:%02d", tm_rtc.tm_year + 1900,
                     tm_rtc.tm_mon + 1, tm_rtc.tm_mday, tm_rtc.tm_hour, tm_rtc.tm_min,
                     tm_rtc.tm_sec);
        } else {
            ESP_LOGW(TAG, "rtc time invalid, wait for sntp");
        }
    }

    /* SD 卡（无卡也能正常启动） */
    s_sd      = new CustomSDPort(SD_MOUNT_POINT, SD_CLK_PIN, SD_CMD_PIN, SD_D0_PIN, 1);
    s_sd_ready = (s_sd->SDPort_GetStatus() != 0);
    ESP_LOGI(TAG, "sd card %s", s_sd_ready ? "ready" : "not found");

    Adc_PortInit();
    Custom_ButtonInit();

    WifiStore_Init();
    WifiMgr_Init();
    StockMgr_Init();
}

extern "C" void UserApp_UiInit(void)
{
    UI_MainCreate();
    UI_SetupCreate();

    UI_MainSetWifi(false, 0);
    s_battery = Adc_GetBatteryLevel();
    ESP_LOGI(TAG, "battery: %.2f V, %u%%", Adc_GetBatteryVoltage(), (unsigned)s_battery);
    UI_MainSetBattery(s_battery);
    UI_MainSetTempHumi(false, 0, 0);
    UI_MainShow();
}

extern "C" void UserApp_TaskInit(void)
{
    xTaskCreate(user_task, "user_task", 6144, NULL, 5, NULL);
    xTaskCreate(wifi_auto_connect_task, "wifi_auto", 4096, NULL, 4, NULL);
    StockMgr_TaskInit();
}
