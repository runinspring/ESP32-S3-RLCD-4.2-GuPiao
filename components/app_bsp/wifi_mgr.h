#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <esp_err.h>
#include <esp_wifi_types.h>

/// <summary>WiFi 连接失败原因</summary>
typedef enum {
    WIFI_FAIL_NONE = 0,    // 成功
    WIFI_FAIL_TIMEOUT,     // 连接超时
    WIFI_FAIL_NO_AP,       // 找不到该 WiFi
    WIFI_FAIL_PASSWORD,    // 密码错误
    WIFI_FAIL_REJECTED,    // 被热点拒绝（加密方式不兼容等）
    WIFI_FAIL_UNKNOWN,     // 未知错误
} wifi_fail_t;

/// <summary>初始化 WiFi（STA + 事件处理），不主动连接</summary>
esp_err_t WifiMgr_Init(void);

/// <summary>STA 是否已连接</summary>
bool WifiMgr_StaConnected(void);

/// <summary>已连接时返回 IP 字符串，否则返回 NULL</summary>
const char *WifiMgr_GetIp(void);

/// <summary>最近一次连接成功的 SSID，从未连接过返回空串</summary>
const char *WifiMgr_GetSsid(void);

/// <summary>已连接时返回 AP 的 RSSI（dBm），未连接返回 -127</summary>
int WifiMgr_GetRssi(void);

/// <summary>启动配网热点（APSTA 模式）</summary>
esp_err_t WifiMgr_StartAp(void);

/// <summary>关闭配网热点，回到纯 STA 模式</summary>
esp_err_t WifiMgr_StopAp(void);

/// <summary>热点是否处于开启状态</summary>
bool WifiMgr_ApOn(void);

/// <summary>配网热点名称（RLCD-Setup-XXXX）</summary>
const char *WifiMgr_GetApSsid(void);

/// <summary>配网热点密码</summary>
const char *WifiMgr_GetApPassword(void);

/// <summary>扫描周围 WiFi，out 需由调用者按 max_count 分配</summary>
esp_err_t WifiMgr_Scan(wifi_ap_record_t *out, uint16_t max_count, uint16_t *count);

/// <summary>阻塞式连接指定 WiFi，内部最多重试 2 次</summary>
esp_err_t WifiMgr_Connect(const char *ssid, const char *password, int timeout_ms,
                          wifi_fail_t *fail);

/// <summary>断开 STA 连接且不再自动重连</summary>
void WifiMgr_Disconnect(void);

/// <summary>开关断线自动重连（配网期间可临时关闭），重新开启时会立即补一次重连</summary>
void WifiMgr_SetAutoReconnect(bool enable);

/// <summary>失败原因转中文提示</summary>
const char *WifiMgr_ReasonText(wifi_fail_t fail);
